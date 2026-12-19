# WLED for the BruCON 0x10 badge

Fork of [WLED 0.16.1](https://github.com/wled/WLED) (upstream tag `0.16.1`, commit `29b389d`) ported to the
BruCON 0x10 conference badge (ESP32-S2-MINI-2-N4, 4 MB flash, 32×19 custom LED matrix driven over I2S0
with a hand-rolled DMA descriptor loop — see `wled00/brucon_badge.h/.cpp`).

Ported from the badge firmware in [jorisplusplus/badgepython](https://github.com/jorisplusplus/badgepython),
branch `feature/brucon24` (local clone: `~/gitProjects/badgepython`).

## Status

- `pio run -e brucon_badge` compiles; stock `lolin_s2_mini` build also passes.
- **Not yet verified on hardware.** Driver init timing (I2S0.out_link.start order, DMA loop) was flagged
  for review against the original firmware and has not been flashed/tested.
- The port targets the LED matrix; badge buttons are wired via `BTNPIN` build flags only.

## Build / flash

The badge's firmware (incl. this WLED port, `ARDUINO_USB_CDC_ON_BOOT=1`) owns the only USB serial port,
so flashing via esptool needs **download mode** first:

1. Unplug the badge.
2. Press **B two times** until the screen turns off.
3. While **holding the white button on the back**, plug the USB cable back in.

The chip then appears as a separate USB-JTAG/serial device (VID `303A` PID `1001`).

```sh
pio run -e brucon_badge                    # build
pio run -e brucon_badge -t upload          # flash (badge in download mode)
```

Or use the web flasher: https://franclaw.github.io/wled-brucon0x10-badge/flash.html

Firmware artifact: every push to `master` builds via GitHub Actions, uploads
`WLED-BruCON-badge-firmware` (firmware.bin/.elf), and updates the Pages flasher with that exact build.

## Changes vs upstream

- `wled00/brucon_badge.{h,cpp}` — badge pixel driver (`TYPE_BRUCON_BADGE`), gamma→PWM table, I2S0 DMA
- `platformio.ini` — `[env:brucon_badge]` (esp32-s2-saola-1 board, DIO, 608 px, pins per badge)
- `wled00/{const.h,wled.h,cfg.cpp,bus_manager.h,bus_manager.cpp}` — LED type registration / integration
