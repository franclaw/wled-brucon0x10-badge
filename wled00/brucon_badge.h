#pragma once

#ifdef WLED_ENABLE_BRUCON_BADGE

#include <stddef.h>
#include <stdint.h>

#define BRUCON_BADGE_WIDTH      32
#define BRUCON_BADGE_HEIGHT     19
#define BRUCON_BADGE_LED_COUNT  (BRUCON_BADGE_WIDTH * BRUCON_BADGE_HEIGHT)

// Layout expected by the BruCON 0x10 badge renderer:
// RGB[3] = R, RGB[2] = G, RGB[1] = B, RGB[0] = unused.
typedef union {
  uint32_t value;
  uint8_t  RGB[4];
} BruconBadgeColor;

bool brucon_badge_init();
void brucon_badge_deinit();
BruconBadgeColor* brucon_badge_get_framebuffer();
size_t brucon_badge_memory_usage();

#endif
