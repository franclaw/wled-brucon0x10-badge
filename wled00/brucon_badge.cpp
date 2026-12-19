#include "brucon_badge.h"

#ifdef WLED_ENABLE_BRUCON_BADGE

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <soc/i2s_struct.h>
#include <soc/i2s_reg.h>
#include <soc/gpio_periph.h>
#include <soc/io_mux_reg.h>
#include <soc/gpio_sig_map.h>
#include <driver/periph_ctrl.h>
#include <driver/gpio.h>
#include <rom/lldesc.h>
#include <rom/gpio.h>

#define TAG "brucon_badge"

// The BruCON 0x10 badge uses three TC7258E/TC5020D row-enable drivers instead
// of a standard HUB75 panel. Only the first three data lanes and the 11 control
// signals below are routed from I2S0.
#define BRUCON_I2S_BITS         16
#define BRUCON_BITPLANE_CNT     6
#define BRUCON_BITPLANE_SZ      (BRUCON_BADGE_WIDTH * BRUCON_BADGE_HEIGHT)
#define BRUCON_HW_BRIGHTNESS    30
#define BRUCON_DMA_MAX          (4096 - 4)
#define BRUCON_DESC_PER_CHAIN   ((1 << BRUCON_BITPLANE_CNT) - 1)
#define BRUCON_FPS              20

// I2S data/control lanes in the order used by the original badge firmware.
static const int8_t gpio_bus[BRUCON_I2S_BITS] = {
  16, 15, 33, 17, 18, 21, 12, 13, 14, 11, 10,
  -1, -1, -1, -1, -1
};
static constexpr int gpio_clk = 36;

// Bit masks inside one 16-bit parallel I2S word.
#define BIT_R1      (1u << 0)
#define BIT_G1      (1u << 1)
#define BIT_B1      (1u << 2)
#define BIT_A       (1u << 3)
#define BIT_B       (1u << 4)
#define BIT_C       (1u << 5)
#define BIT_ROW0_EN (1u << 6)
#define BIT_ROW1_EN (1u << 7)
#define BIT_ROW2_EN (1u << 8)
#define BIT_LAT     (1u << 9)
#define BIT_OE      (1u << 10)

typedef struct {
  void *memory;
  size_t size;
} badge_buffer_desc_t;

typedef struct {
  volatile lldesc_t *dmadesc_a;
  volatile lldesc_t *dmadesc_b;
  int desccount_a;
  int desccount_b;
} badge_i2s_state_t;

static badge_buffer_desc_t badge_bufdesc[2][(1 << BRUCON_BITPLANE_CNT)];
static uint16_t *badge_bitplane[2][BRUCON_BITPLANE_CNT];
static badge_i2s_state_t *badge_i2s_state = nullptr;
static BruconBadgeColor *badge_framebuffer = nullptr;
static TaskHandle_t badge_task_handle = nullptr;
static volatile bool badge_driver_active = false;
static volatile bool badge_task_running = false;
static bool badge_i2s_enabled = false;
static bool badge_driver_initialized = false;
static int badge_init_refcount = 0;
static int badge_backbuf_id = 0;

// Lookup table from the original badge firmware: converts an 8-bit intensity
// to a calibrated PWM duty value (applies the panel gamma).
static const uint16_t lumConvTab[256] = {
    65535,    65508,    65479,    65451,    65422,    65394,    65365,    65337,
    65308,    65280,    65251,    65223,    65195,    65166,    65138,    65109,
    65081,    65052,    65024,    64995,    64967,    64938,    64909,    64878,
    64847,    64815,    64781,    64747,    64711,    64675,    64637,    64599,
    64559,    64518,    64476,    64433,    64389,    64344,    64297,    64249,
    64200,    64150,    64099,    64046,    63992,    63937,    63880,    63822,
    63763,    63702,    63640,    63577,    63512,    63446,    63379,    63310,
    63239,    63167,    63094,    63019,    62943,    62865,    62785,    62704,
    62621,    62537,    62451,    62364,    62275,    62184,    62092,    61998,
    61902,    61804,    61705,    61604,    61501,    61397,    61290,    61182,
    61072,    60961,    60847,    60732,    60614,    60495,    60374,    60251,
    60126,    59999,    59870,    59739,    59606,    59471,    59334,    59195,
    59053,    58910,    58765,    58618,    58468,    58316,    58163,    58007,
    57848,    57688,    57525,    57361,    57194,    57024,    56853,    56679,
    56503,    56324,    56143,    55960,    55774,    55586,    55396,    55203,
    55008,    54810,    54610,    54408,    54203,    53995,    53785,    53572,
    53357,    53140,    52919,    52696,    52471,    52243,    52012,    51778,
    51542,    51304,    51062,    50818,    50571,    50321,    50069,    49813,
    49555,    49295,    49031,    48764,    48495,    48223,    47948,    47670,
    47389,    47105,    46818,    46529,    46236,    45940,    45641,    45340,
    45035,    44727,    44416,    44102,    43785,    43465,    43142,    42815,
    42486,    42153,    41817,    41478,    41135,    40790,    40441,    40089,
    39733,    39375,    39013,    38647,    38279,    37907,    37531,    37153,
    36770,    36385,    35996,    35603,    35207,    34808,    34405,    33999,
    33589,    33175,    32758,    32338,    31913,    31486,    31054,    30619,
    30181,    29738,    29292,    28843,    28389,    27932,    27471,    27007,
    26539,    26066,    25590,    25111,    24627,    24140,    23649,    23153,
    22654,    22152,    21645,    21134,    20619,    20101,    19578,    19051,
    18521,    17986,    17447,    16905,    16358,    15807,    15252,    14693,
    14129,    13562,    12990,    12415,    11835,    11251,    10662,    10070,
    9473,      8872,     8266,     7657,     7043,     6424,     5802,     5175,
    4543,      3908,     3267,     2623,     1974,     1320,     662,      0
};

static inline uint8_t valToPwm(int val) {
  if (val < 0) val = 0;
  if (val > 255) val = 255;
  return (uint8_t)((65535 - lumConvTab[val]) >> 8);
}

static int calc_needed_dma_descs_for(const badge_buffer_desc_t *desc) {
  int ret = 0;
  for (int i = 0; desc[i].memory != nullptr; i++) {
    ret += (int)((desc[i].size + BRUCON_DMA_MAX - 1) / BRUCON_DMA_MAX);
  }
  return ret;
}

static void fill_dma_desc(volatile lldesc_t *dmadesc, const badge_buffer_desc_t *bufdesc) {
  int n = 0;
  for (int i = 0; bufdesc[i].memory != nullptr; i++) {
    size_t len = bufdesc[i].size;
    const uint8_t *data = (const uint8_t *)bufdesc[i].memory;
    while (len) {
      size_t dmalen = len;
      if (dmalen > BRUCON_DMA_MAX) dmalen = BRUCON_DMA_MAX;
      dmadesc[n].size = dmalen;
      dmadesc[n].length = dmalen;
      dmadesc[n].buf = data;
      dmadesc[n].eof = 0;
      dmadesc[n].sosf = 0;
      dmadesc[n].owner = 1;
      dmadesc[n].qe.stqe_next = (lldesc_t *)&dmadesc[n + 1];
      dmadesc[n].offset = 0;
      len -= dmalen;
      data += dmalen;
      n++;
    }
  }
  // Loop last back to first; i2sparallel_flipBuffer() redirects the valid chain.
  if (n > 0) dmadesc[n - 1].qe.stqe_next = (lldesc_t *)&dmadesc[0];
}

static void gpio_setup_out(int gpio, int sig) {
  if (gpio < 0) return;
  PIN_FUNC_SELECT(GPIO_PIN_MUX_REG[gpio], PIN_FUNC_GPIO);
  gpio_set_direction((gpio_num_t)gpio, GPIO_MODE_OUTPUT);
  gpio_matrix_out(gpio, sig, false, false);
}

static void gpio_detach(int gpio) {
  if (gpio < 0) return;
  gpio_matrix_out(gpio, SIG_GPIO_OUT_IDX, false, false);
  gpio_set_direction((gpio_num_t)gpio, GPIO_MODE_DISABLE);
}

static void i2s_dma_reset() {
  I2S0.lc_conf.in_rst = 1;
  I2S0.lc_conf.out_rst = 1;
  I2S0.lc_conf.in_rst = 0;
  I2S0.lc_conf.out_rst = 0;
}

static void i2s_fifo_reset() {
  I2S0.conf.rx_fifo_reset = 1;
  I2S0.conf.rx_fifo_reset = 0;
  I2S0.conf.tx_fifo_reset = 1;
  I2S0.conf.tx_fifo_reset = 0;
}

static bool i2s_parallel_init(badge_buffer_desc_t *bufa, badge_buffer_desc_t *bufb) {
  badge_i2s_state = (badge_i2s_state_t *)heap_caps_calloc(1, sizeof(badge_i2s_state_t), MALLOC_CAP_8BIT);
  if (!badge_i2s_state) return false;

  badge_i2s_state->desccount_a = calc_needed_dma_descs_for(bufa);
  badge_i2s_state->desccount_b = calc_needed_dma_descs_for(bufb);
  if (badge_i2s_state->desccount_a <= 0 || badge_i2s_state->desccount_b <= 0) return false;

  badge_i2s_state->dmadesc_a = (volatile lldesc_t *)heap_caps_calloc(
    badge_i2s_state->desccount_a, sizeof(lldesc_t), MALLOC_CAP_DMA);
  badge_i2s_state->dmadesc_b = (volatile lldesc_t *)heap_caps_calloc(
    badge_i2s_state->desccount_b, sizeof(lldesc_t), MALLOC_CAP_DMA);
  if (!badge_i2s_state->dmadesc_a || !badge_i2s_state->dmadesc_b) return false;

  fill_dma_desc(badge_i2s_state->dmadesc_a, bufa);
  fill_dma_desc(badge_i2s_state->dmadesc_b, bufb);

  // Route I2S0 data and control signals to the badge display pins.
  const int sig_data_base = I2S0O_DATA_OUT8_IDX;
  const int sig_clk = I2S0O_WS_OUT_IDX;
  for (int x = 0; x < BRUCON_I2S_BITS; x++) {
    gpio_setup_out(gpio_bus[x], sig_data_base + x);
  }
  gpio_setup_out(gpio_clk, sig_clk);
  gpio_matrix_out(gpio_clk, sig_clk, true, false);

  periph_module_enable(PERIPH_I2S0_MODULE);
  badge_i2s_enabled = true;

  // Initialize I2S0 in 16-bit parallel LCD/DMA mode.
  I2S0.conf.rx_reset = 1;
  I2S0.conf.rx_reset = 0;
  I2S0.conf.tx_reset = 1;
  I2S0.conf.tx_reset = 0;
  i2s_dma_reset();
  i2s_fifo_reset();

  I2S0.clkm_conf.val = 0;
  I2S0.clkm_conf.clkm_div_num = 2;
  I2S0.clkm_conf.clkm_div_b = 0;
  I2S0.clkm_conf.clkm_div_a = 63;
  I2S0.clkm_conf.clk_en = 1;
  I2S0.clkm_conf.clk_sel = 2;
  I2S0.sample_rate_conf.val = 0;
  I2S0.sample_rate_conf.tx_bck_div_num = 17;
  I2S0.sample_rate_conf.rx_bits_mod = BRUCON_I2S_BITS;
  I2S0.sample_rate_conf.tx_bits_mod = BRUCON_I2S_BITS;

  I2S0.int_ena.val = 0;
  I2S0.int_clr.val = ~0;

  I2S0.conf.val = 0;
  I2S0.conf.tx_right_first = 1;
  I2S0.conf.tx_msb_right = 1;
  I2S0.conf.tx_dma_equal = 1;

  I2S0.conf1.val = 0;
  I2S0.conf1.tx_pcm_bypass = 1;
  I2S0.conf1.tx_stop_en = 1;
  I2S0.timing.val = 0;
  I2S0.conf2.val = 0;
  I2S0.conf2.lcd_en = 1;

  I2S0.fifo_conf.val = 0;
  I2S0.fifo_conf.tx_fifo_mod_force_en = 1;
  I2S0.fifo_conf.tx_data_num = 32;
  I2S0.fifo_conf.tx_fifo_mod = 4;

  I2S0.conf_chan.tx_chan_mod = 0;

  I2S0.lc_conf.in_rst = 1;
  I2S0.lc_conf.out_rst = 1;
  I2S0.lc_conf.ahbm_rst = 1;
  I2S0.lc_conf.ahbm_fifo_rst = 1;
  I2S0.lc_conf.in_rst = 0;
  I2S0.lc_conf.out_rst = 0;
  I2S0.lc_conf.ahbm_rst = 0;
  I2S0.lc_conf.ahbm_fifo_rst = 0;
  I2S0.conf.tx_reset = 1;
  I2S0.conf.tx_fifo_reset = 1;
  I2S0.conf.rx_fifo_reset = 1;
  while (I2S0.conf.tx_reset == 1 || I2S0.conf.tx_fifo_reset == 1 || I2S0.conf.rx_fifo_reset == 1) {}

  I2S0.lc_conf.val = I2S_OUT_DATA_BURST_EN | I2S_OUTDSCR_BURST_EN;
  I2S0.fifo_conf.dscr_en = 1;
  I2S0.out_link.addr = (uint32_t)(&badge_i2s_state->dmadesc_a[0]);
  I2S0.out_link.start = 0;
  I2S0.out_link.start = 1;
  I2S0.conf.tx_start = 1;
  return true;
}

static void i2s_parallel_flipBuffer(int bufid) {
  if (!badge_i2s_state) return;
  volatile lldesc_t *active = (bufid == 0)
    ? &badge_i2s_state->dmadesc_a[0]
    : &badge_i2s_state->dmadesc_b[0];
  badge_i2s_state->dmadesc_a[badge_i2s_state->desccount_a - 1].qe.stqe_next = (lldesc_t *)active;
  badge_i2s_state->dmadesc_b[badge_i2s_state->desccount_b - 1].qe.stqe_next = (lldesc_t *)active;
}

static void render16() {
  for (int plane = 0; plane < BRUCON_BITPLANE_CNT; plane++) {
    const int mask = 1 << (8 - BRUCON_BITPLANE_CNT + plane);
    for (int y = 0; y < BRUCON_BADGE_HEIGHT; y++) {
      int lbits = 0;
      const int yprev = (y > 0) ? (y - 1) : (BRUCON_BADGE_HEIGHT - 1);
      if (yprev & 1) lbits |= BIT_A;
      if (yprev & 2) lbits |= BIT_B;
      if (yprev & 4) lbits |= BIT_C;
      if ((yprev & 0x18) != 0)      lbits |= BIT_ROW0_EN;
      if ((yprev & 0x08) != 0x08)   lbits |= BIT_ROW1_EN;
      if ((yprev & 0x10) != 0x10)   lbits |= BIT_ROW2_EN;

      uint16_t *p = badge_bitplane[badge_backbuf_id][plane] + y * BRUCON_BADGE_WIDTH;
      const int yreal = BRUCON_BADGE_HEIGHT - y - 1;
      for (int x = 0; x < BRUCON_BADGE_WIDTH; x++) {
        int v = lbits;
        // OE is a duty-cycle window within the row; fixed at max hardware brightness.
        if (x < 3 || x >= BRUCON_HW_BRIGHTNESS) v |= BIT_OE;
        if (x == BRUCON_BADGE_WIDTH - 1) v |= BIT_LAT;

        if (badge_framebuffer) {
          const BruconBadgeColor *c1 = &badge_framebuffer[yreal * BRUCON_BADGE_WIDTH + x];
          if (valToPwm(c1->RGB[3]) & mask) v |= BIT_R1;
          if (valToPwm(c1->RGB[2]) & mask) v |= BIT_G1;
          if (valToPwm(c1->RGB[1]) & mask) v |= BIT_B1;
        }
        *p++ = (uint16_t)v;
      }
    }
  }
  i2s_parallel_flipBuffer(badge_backbuf_id);
  badge_backbuf_id ^= 1;
}

static void displayTask(void *pvParameter) {
  (void)pvParameter;
  TickType_t xLastWakeTime = xTaskGetTickCount();
  const TickType_t framePeriod = pdMS_TO_TICKS(1000 / BRUCON_FPS);
  while (badge_driver_active) {
    render16();
    vTaskDelayUntil(&xLastWakeTime, framePeriod);
  }
  badge_task_running = false;
  vTaskDelete(nullptr);
}

static void brucon_badge_teardown();

bool brucon_badge_init() {
  if (badge_driver_initialized) {
    badge_init_refcount++;
    return true;
  }

  badge_framebuffer = (BruconBadgeColor *)heap_caps_calloc(
    BRUCON_BADGE_LED_COUNT, sizeof(BruconBadgeColor), MALLOC_CAP_8BIT);
  if (!badge_framebuffer) {
    ESP_LOGE(TAG, "Failed to allocate framebuffer");
    brucon_badge_teardown();
    return false;
  }

  for (int i = 0; i < BRUCON_BITPLANE_CNT; i++) {
    for (int j = 0; j < 2; j++) {
      badge_bitplane[j][i] = (uint16_t *)heap_caps_calloc(
        BRUCON_BITPLANE_SZ, sizeof(uint16_t), MALLOC_CAP_DMA);
      if (!badge_bitplane[j][i]) {
        ESP_LOGE(TAG, "Failed to allocate bitplane memory");
        brucon_badge_teardown();
        return false;
      }
    }
  }

  // Binary time division: evenly distribute 63 frames across the 6 bitplanes.
  memset(badge_bufdesc, 0, sizeof(badge_bufdesc));
  int times[BRUCON_BITPLANE_CNT] = {0};
  for (int i = 0; i < BRUCON_DESC_PER_CHAIN; i++) {
    int ch = 0;
    for (int j = 0; j < BRUCON_BITPLANE_CNT; j++) {
      if (times[j] <= times[ch]) ch = j;
    }
    for (int j = 0; j < 2; j++) {
      badge_bufdesc[j][i].memory = badge_bitplane[j][ch];
      badge_bufdesc[j][i].size = BRUCON_BITPLANE_SZ * sizeof(uint16_t);
    }
    times[ch] += (1 << (BRUCON_BITPLANE_CNT - ch));
  }
  badge_bufdesc[0][BRUCON_DESC_PER_CHAIN].memory = nullptr;
  badge_bufdesc[1][BRUCON_DESC_PER_CHAIN].memory = nullptr;

  if (!i2s_parallel_init(badge_bufdesc[0], badge_bufdesc[1])) {
    ESP_LOGE(TAG, "Failed to initialize I2S parallel DMA");
    brucon_badge_teardown();
    return false;
  }

  badge_driver_active = true;
  badge_task_running = true;
  if (xTaskCreatePinnedToCore(displayTask, "brucon_badge", 4096, nullptr, 1, &badge_task_handle, 0) != pdPASS) {
    ESP_LOGE(TAG, "Failed to create display task");
    badge_driver_active = false;
    badge_task_running = false;
    badge_task_handle = nullptr;
    brucon_badge_teardown();
    return false;
  }

  badge_driver_initialized = true;
  badge_init_refcount = 1;
  badge_backbuf_id = 0;
  ESP_LOGI(TAG, "BruCON badge display initialized (%dx%d)", BRUCON_BADGE_WIDTH, BRUCON_BADGE_HEIGHT);
  return true;
}

static void brucon_badge_teardown() {
  if (badge_task_handle != nullptr) {
    badge_driver_active = false;
    const TickType_t start = xTaskGetTickCount();
    while (badge_task_running && (xTaskGetTickCount() - start) < pdMS_TO_TICKS(1000)) {
      vTaskDelay(1);
    }
    if (badge_task_running) {
      // Should never happen, but make sure the task cannot touch freed buffers.
      vTaskDelete(badge_task_handle);
      badge_task_running = false;
    }
    badge_task_handle = nullptr;
  }
  badge_driver_active = false;

  if (badge_i2s_enabled) {
    // Stop DMA first, then reset and disable I2S0.
    I2S0.conf.tx_start = 0;
    I2S0.out_link.stop = 1;
    I2S0.out_link.start = 0;
    I2S0.fifo_conf.dscr_en = 0;
    i2s_dma_reset();
    i2s_fifo_reset();
    I2S0.conf.tx_reset = 1;
    I2S0.conf.rx_reset = 1;
    I2S0.conf.tx_reset = 0;
    I2S0.conf.rx_reset = 0;
    periph_module_disable(PERIPH_I2S0_MODULE);
    badge_i2s_enabled = false;

    for (int x = 0; x < BRUCON_I2S_BITS; x++) {
      gpio_detach(gpio_bus[x]);
    }
    gpio_detach(gpio_clk);
  }

  if (badge_i2s_state != nullptr) {
    if (badge_i2s_state->dmadesc_a) heap_caps_free((void *)badge_i2s_state->dmadesc_a);
    if (badge_i2s_state->dmadesc_b) heap_caps_free((void *)badge_i2s_state->dmadesc_b);
    heap_caps_free(badge_i2s_state);
    badge_i2s_state = nullptr;
  }

  for (int i = 0; i < BRUCON_BITPLANE_CNT; i++) {
    for (int j = 0; j < 2; j++) {
      if (badge_bitplane[j][i]) {
        heap_caps_free(badge_bitplane[j][i]);
        badge_bitplane[j][i] = nullptr;
      }
    }
  }

  if (badge_framebuffer) {
    heap_caps_free(badge_framebuffer);
    badge_framebuffer = nullptr;
  }

  badge_backbuf_id = 0;
  badge_driver_initialized = false;
}

void brucon_badge_deinit() {
  if (badge_init_refcount <= 0) return;
  if (--badge_init_refcount > 0) return;
  brucon_badge_teardown();
}

BruconBadgeColor* brucon_badge_get_framebuffer() {
  return badge_framebuffer;
}

size_t brucon_badge_memory_usage() {
  size_t bitplanes = 2 * BRUCON_BITPLANE_CNT * BRUCON_BITPLANE_SZ * sizeof(uint16_t);
  size_t framebuffer = BRUCON_BADGE_LED_COUNT * sizeof(BruconBadgeColor);
  size_t descriptors = 2 * BRUCON_DESC_PER_CHAIN * sizeof(lldesc_t);
  size_t state = sizeof(badge_i2s_state_t);
  size_t bufdesc = sizeof(badge_bufdesc);
  size_t stack = 4096 + 512; // task stack + TCB/heap overhead
  return bitplanes + framebuffer + descriptors + state + bufdesc + stack;
}

#endif
