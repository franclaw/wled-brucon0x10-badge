# WLED for the BruCON 0x10 badge

Fork of [WLED 0.16.1](https://github.com/wled/WLED) (upstream tag `0.16.1`, commit `29b389d`) ported to the
BruCON 0x10 conference badge (ESP32-S2-MINI-2-N4, 4 MB flash, 32×19 custom LED matrix driven over I2S0
with a hand-rolled DMA descriptor loop — see `wled00/brucon_badge.h/.cpp`).

Ported from the badge firmware in [jorisplusplus/badgepython](https://github.com/jorisplusplus/badgepython),
branch `feature/brucon24` (local clone: `~/gitProjects/badgepython`).

## Status

- The `brucon_badge` build was flashed and verified on a BruCON 0x10. WLED reported
  its 32×19 matrix and active setup access point over USB serial.
- The board build limits LED duty cycle and Wi-Fi transmit power to give the supply
  headroom. The lower transmit power also limits Wi-Fi range.
- With power-on enabled and no boot preset configured, the badge cycles through the
  registered WLED effects every 10 seconds. A manually selected effect or preset
  takes over until the next boot. Selecting a boot preset overrides the carousel.
- Effect switches are immediate to avoid holding two full effects in RAM.
- The port targets the LED matrix; badge buttons are wired via `BTNPIN` build flags only.

## Build / flash

The badge's firmware (incl. this WLED port, `ARDUINO_USB_CDC_ON_BOOT=1`) owns the only USB serial port,
so flashing via esptool needs **download mode** first:

1. Unplug the badge.
2. Press **B two times** until the screen turns off.
3. While **holding the white button on the back**, plug the USB cable back in.

The ESP32-S2 ROM then appears as a separate USB CDC device (VID `303A` PID `0002`).

```sh
pio run -e brucon_badge                    # build
pio run -e brucon_badge -t upload          # flash (badge in download mode)
```

Or use the web flasher: https://franclaw.github.io/wled-brucon0x10-badge/flash.html

Firmware artifact: every push to `master` builds via GitHub Actions, uploads
`WLED-BruCON-badge-firmware` (firmware.bin/.elf), and updates the Pages flasher with the merged image from that build. The application-only
`firmware.bin` starts at `0x10000`. The merged image is written at `0x0` and includes
the bootloader, partition table, and OTA boot data.

During startup, the display shows one through four blue bars for display, configuration,
effects, and Wi-Fi initialization. Five green bars indicate that the web server has
started on Wi-Fi or the setup access point. The green bars clear after 1.5 seconds.

## Changes vs upstream

- `wled00/brucon_badge.{h,cpp}` — badge pixel driver (`TYPE_BRUCON_BADGE`), gamma→PWM table, I2S0 DMA
- `platformio.ini` — `[env:brucon_badge]` (esp32-s2-saola-1 board, DIO, 608 px, pins per badge)
- `wled00/{const.h,wled.h,cfg.cpp,bus_manager.h,bus_manager.cpp}` — LED type registration / integration
