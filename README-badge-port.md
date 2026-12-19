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

```sh
pio run -e brucon_badge                    # build
pio run -e brucon_badge -t upload          # flash (USB-CDC on boot, no button combo needed)
```

Firmware artifact: every push to `master` builds via GitHub Actions and uploads
`WLED-BruCON-badge-firmware` (firmware.bin/.elf) from the run page.

## Changes vs upstream

- `wled00/brucon_badge.{h,cpp}` — badge pixel driver (`TYPE_BRUCON_BADGE`), gamma→PWM table, I2S0 DMA
- `platformio.ini` — `[env:brucon_badge]` (esp32-s2-saola-1 board, DIO, 608 px, pins per badge)
- `wled00/{const.h,wled.h,cfg.cpp,bus_manager.h,bus_manager.cpp}` — LED type registration / integration
