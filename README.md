## What is CosmicLK?

**CosmicLK** is a custom MediaTek **Little Kernel (LK)** bootloader environment, forked from NovaLK, built around an anti-aliased 32-bit true-color graphics compositor, unified touch/haptics input stack, persistent flash settings, and a smartphone-style **CosmicOS** launcher running directly in bootloader space — wrapped in a deep-space cosmic theme of starfields, nebulae, a ringed planet and comets.

> **Credits:** Huge thanks to the original developer of **NovaLK** for creating this awesome base project. CosmicLK is developed by Puszek/elmendezz.

> **Port documentation:** see [docs/BORAG.md](docs/BORAG.md) (Spanish) for hardware variants, boot flow, CosmicOS, lock store, fastboot UI/OEM commands, touch diagnostics and build/CI details.

### Roadmap

- [x] Fix display framebuffer issues
- [ ] Add more Fastboot commands

### Key Highlights

- **High-Speed Dirty-Region Graphics Engine (`nova_gfx`)**: Temporary offscreen shadow compositing with scanline-level cache flushing (`video_flush_region`) on DSI video-mode panels for tear-free, low-latency UI updates and smooth slide transitions. The procedural wallpapers draw a deep-space nebula gradient, a twinkling starfield, a ringed planet and a crossing comet in every accent theme.
- **Cosmic Smartphone Launcher UI (`CosmicOS`)**: Five cosmic themes (Nebula Blue, Aurora Green, Solar Flare, Crimson Nebula, Quantum Violet), frosted-glass panels and floating dock, live RTC/telemetry hero widget, quick brightness and theme bar, and vibrant true-color gradient squircle app icons.
- **Unified Input & Non-Blocking Haptics (`nova_input`)**: Debounced touch tap/release and directional swipe detection across all screens, hardware key fallback (`VOL+`/`VOL-`/`POWER`), and non-blocking MT6357 PMIC vibration feedback.
- **Persistent Settings & Boot Security (`lock_store`, `lock_ui`)**: Dual-slot CRC32-protected storage in flash supporting SHA-256 PIN/Pattern boot lock alongside persistent theme, backlight brightness, haptics, auto-boot timer, diagnostics toggle, and game high scores.
- **Built-in CosmicOS Suite**:
  - **System & Diagnostics**: System Info, GPT Storage Explorer with live Partition Header Hex Dump, Preloader/LK RAM Boot Log Viewer, Hardware Diagnostics (Touch Canvas, Display RGB/Pattern Test, Live Keys & Haptics), Settings, and 4-stage CONSYS Wi-Fi bring-up console.
  - **Utilities & Games**: Hardware RTC Analog/Digital Clock & Stopwatch with laps, Calculator, Paint Studio (8 colors, eraser, 3 brush sizes), **Pac-Man**, **Snake** (with wall-wrap mode), and **2048**.
- **Upgraded Fastboot Interface & OEM Commands**: Live USB connection telemetry, real-time Fastboot Command Activity Console, touch reboot/power actions, and custom OEM commands (`fastboot oem cosmic-info` (alias `oem novalk-info`), `fastboot oem battery`, `fastboot oem backlight <10-100>`, `fastboot oem reboot-menu`).

## Supported Hardware

| Category | Supported Configuration |
|:---|:---|
| **Device** | Motorola Moto E22 (XT2239 / `borag`, MT6765) |
| **SoC / PMIC** | MediaTek MT6765 (Helio G37) / MT6357, MT6370 charger |
| **Display** | `ontim_icnl9911c_hdplus_dsi_vdo_dj` (ICNL9911C), `ontim_icnl9911c_hdplus_dsi_vdo_boe` (ICNL9911C, BOE) or `ontim_ft8006s_hdplus_dsi_vdo_jz` (FocalTech FT8006S-AN), 720x1600, 4 lanes, 90 Hz, auto-detected |
| **Display bias** | NT50358A on I2C6 (0x3E), ENP GPIO172, ENN GPIO173 |
| **Touchscreen** | Chipone ICNL9911C or FocalTech FT8006S-AN on SPI2 (4 MHz in LK, mode 0), reset GPIO174, IRQ GPIO0. ICNL9911C uses its attached/preloaded firmware and only downloads when silent/all-zero; FT8006S-AN has no flash, so its firmware is uploaded to chip RAM through the boot ROM |
| **Boot layout** | A/B recovery-as-boot (`first_stage_ramdisk`), single-entry DTBO (`id = 0`) |

The original Realme C21 (RMX3201 / `rmx2180`) port is preserved as a second build target (`make rmx2180`); its OPPO-specific behaviour is gated behind the `C21_OPLUS_FIXUPS` define.

## Building

On Ubuntu / WSL:

```sh
./scripts/setup_wsl_env.sh   # installs host deps + AOSP arm-linux-androideabi-4.9
./scripts/build_borag.sh     # builds borag (or: make borag TOOLCHAIN_PREFIX=~/gcc-toolchain/bin/arm-linux-androideabi-)
make rmx2180 TOOLCHAIN_PREFIX=~/gcc-toolchain/bin/arm-linux-androideabi-
```

Outputs land in `build-borag/` and `build-rmx2180/`. The project/CI artifact set is `lk.img`, `lk-bin.img`, `lk-dtb.img`, `lk-no-mtk-header.bin`, `lk-verified.img` and `lk-sign.img` (CI publishes all six). Signing keys live in `certs/`; `scripts/sign/SignTool.pl` signs in two layers (`SignTool_2048` → `lk-verified.img`, then `SignTool.sh` → `lk-sign.img`). Those 32-bit MTK tools must be executable — they are stored in git as 100755 and the build/CI scripts also `chmod +x` them (the historical `SignTool.pl` failure was the missing exec bit, not missing keys). Cryptographically valid signing does not prove the device preloader accepts `lk-sign.img`; the proven flashable artifact remains `lk.img`.

### FocalTech FT8006S bring-up

`borag` ships with three LCM drivers and two TDDI touch variants (ICNL9911C for
the DJ/BOE panels, FT8006S-AN for JZ). LK selects the SPI2 touch transport solely
from the detected LCM ID (`strstr(lcm, "ft8006s")`) and does not fall back to the
other transport; a wrong panel ID leaves touch non-functional. The ICNL9911C
uses the attached preloaded firmware and only downloads it when the chip is
silent or returns all zeros. The FT8006S-AN has no flash, so
`platform/common/touch/tpd_focaltech_spi.c` uploads the vendor image
(`tpd_focaltech_fw.h`) to chip RAM through the boot ROM and polls register
`0x01` for touch points.

For bring-up, enable on-screen diagnostics in `project/borag.mk`:

```
DEFINES += NOVALK_TOUCH_DIAG=1
```

or toggle Settings → Boot Touch Diag at runtime (off by default), then check
the touch diagnostic screen (stage, error code, raw ID, ECC, frame counters)
or UART logs prefixed `tpd:`.
