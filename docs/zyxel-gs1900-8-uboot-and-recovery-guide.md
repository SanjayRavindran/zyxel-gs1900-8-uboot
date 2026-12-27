# ZyXEL GS1900-8 A1 — Custom U-Boot v2026.10 (v3 Max-Perf) & Recovery Engineering Guide

Repository: **https://github.com/SanjayRavindran/zyxel-gs1900-8-uboot**

## 1. System Architecture & Verified Hardware Map

This GS1900-8 A1 had its `16 MiB` Macronix `MX25L12835F` SPI-NOR flash completely erased (`100% 0xFF`) with no OEM bootloader backup. A clean, modular cold-booting **U-Boot `v2026.10`** (`arch/mips/mach-rtl838x` + `board/zyxel/gs1900-8`) was built from scratch and verified end-to-end on hardware.

### Verified SoC, Clock, DDR2, WDT, SPI & Switch Registers

| Subsystem | Register / Address | Verified Value / Behavior |
|---|---|---|
| Switch Model ID | `0xbb0000d4` | `0x83806800` (`RTL8380M rev B (6275)`); note `0xbb0000d8` reads `0x00000000` on RTL8380M |
| Internal RW Ctrl | `0xbb000058` | `0x00000003` (required before switch/MMIO access) |
| Clocks (Linux) | `rtl83xx-clk` | CPU `500 MHz` (`325–500 MHz` cpufreq; `625 MHz` overclock exposed), MEM `300 MHz` (8-bit DDR2), LXB `200 MHz` |
| SoC Reset (v2.1+) | `0xb8003158` | Otto WDT `0x80000000` (`OTTO_WDT_CTRL_ENABLE`, mode 0 SoC reset); `0xbb00003c=1` stalls CPU on RTL8380M |
| SPI Controller (`SFCR`) | `0xb8001200` | Cold boot `0xffc00044` → **v3 sets `0x3fc00044` (`div=1`, `50 MHz` datasheet Table 47)** |
| DDR2 Timing (`NT5TU128M8GE-AC`) | `0xb8001004..0x1010` | `DCR=0x20320000`, `DTR0=0x44333830`, `DTR1=0x0505030f`, `DTR2=0x0630d000`, `ZQ=0` |
| DDR2 Calibrated DQ Tap | `0xb8001510..` | Fast-path **`0x101e0f00`** (full 31-tap read window), automatic 2D-sweep fallback |
| Internal PHYs | `RTL8218B` ports `8..15` | `SMI_POLL_CTRL (0xbb00a17c) = 0x0000ff00`, `SMI_GLB_CTRL (0xbb00a100) \|= 0x8000` |
| CPU DMA Ethernet | `0xbb00a300` (port `28`) | `eth0: ethernet@1b00a300` (`drivers/net/rtl838x_eth.c`, 32 RX / 16 TX rings) |
| Bootcount SRAM | `0xbf00ff80` / `0xbf00ff84` | Persistent across Otto WDT resets; `0xbf00ff84 = 0x41c001b0` magic |

### What Are the Two `RTL8231` Chips Used For?

1. **`RTL8231` #1 — Hardware Serial LED Controller:** Wired directly to `RTL8380M` pins 122/123 (`LED_CLK` / `LED_DAT`, `led_glb_ctrl=0x2f396a3f`, `led_mode_sel=0x0`, `led_p_en_ctrl=0x05ffffff`). Drives the 8 front-panel port Link/Speed/Activity LEDs autonomously in switch ASIC hardware with zero CPU overhead.
2. **`RTL8231` #2 — MDIO GPIO Expander (`gpio-1:00`):** Connected via bit-banged `mdio_gpio` (`gpiochip1`, 37 GPIOs `536–572`). Pin `gpio-539` serves the front-panel active-low **`reset` button**. The remaining **36 GPIOs** are unused/broken out to test pads on the non-PoE GS1900-8 (shared PCB family with GS1900-8HP/10HP where those pins drive PoE/SFP control).

### Hardware Capability Audit (OpenWrt `25.12.7`)

- **Unleashed:** Full `500 MHz` CPU + cpufreq (`325–500 MHz`), `300 MHz` DDR2 (datasheet max), `200 MHz` LXB, hardware wire-speed L2 switching, 802.1Q VLANs, 8× LAG (`lag.00..07`), 4× port mirroring (`mirror.0..3`), QoS, L3 IPv4 FIB offload, on-die thermal sensor (`35.0°C`, `hwmon0`/`thermal_zone0`), Otto hardware watchdog, all 8 internal `RTL8218B` 1G PHYs, `green:sys` LED, `RTL8231` reset button, `fw_printenv`/`fw_setenv`, LuCI (`uhttpd`), `apk`.
- **Optional / Unpopulated:**
  - **802.3az EEE:** Currently disabled on `lan1..lan8` (supported in hardware; enable with `ethtool --set-eee lanX eee on`).
  - **CPU Overclocking:** `rtl83xx-clk` exposes up to `625 MHz` (out-of-spec; leave at `500 MHz` for stability).
  - **Silicon Unpopulated on Non-SFP 8-Port PCB:** 2× `SGMII/1000Base-X` SerDes (`S0`/`S1`), `UART1`, and `I2C`/`mdio-aux`.
  - **Security:** Fresh OpenWrt `25.12.7` has no root password set yet — run `passwd` on `gs1900-8`.

## 2. SPI-NOR Flash Layout (`MX25L12835F`, 16 MiB)

| Partition | Offset | Size | Purpose |
|---|---|---|---|
| `mtd0` | `0x000000` | `256 KiB` (`0x40000`) | `u-boot` (`u-boot-gs1900-8-v3.1-rom.bin`, `253,755 B`, `8,389 B` headroom, 1-LED/port init) |
| `mtd1` | `0x040000` | `64 KiB` (`0x10000`) | `u-boot-env` (`CONFIG_ENV_SIZE=0x400`, **1 KiB** matching stock `/etc/fw_env.config`) |
| `mtd2` | `0x050000` | `64 KiB` (`0x10000`) | `u-boot-env2` (`mac_start` / `mac_end` factory MAC block) |
| `mtd3` | `0x060000` | `1 MiB` (`0x100000`) | `jffs` (reserved) |
| `mtd4` | `0x160000` | `1 MiB` (`0x100000`) | `jffs2` (reserved) |
| `mtd5` | `0x260000` | `13,952 KiB` (`0xda0000`) | `firmware` (`ih_magic=0x83800000`, `comp=1` GZIP in `25.12.7`) |
| `mtdblock8` | dynamic | `~7.3 MiB` | `rootfs_data` JFFS2 persistent `/overlay` |

## 3. U-Boot v3 Max-Performance Optimizations

See [BUILD.md](../BUILD.md), [0001-zyxel-gs1900-8-v2026.10.patch](../uboot/0001-zyxel-gs1900-8-v2026.10.patch), and [uboot/src/](../uboot/src/).

1. **50 MHz SPI-NOR (`drivers/spi/rtl838x_spi.c` + DTS + `CONFIG_SF_DEFAULT_SPEED=50000000`):**
   - Programs `SFCR[31:29] = 1` (`0x3fc00044`, datasheet Table 47 `50 MHz`).
   - Removed `udelay(1)` from hot `SFCSR_RDY` poll loop, hoisted `set_size()` outside `while` loops, and added aligned big-endian `u32` fast-path.
   - Fixed Kconfig trap: `CONFIG_SF_DEFAULT_SPEED` previously defaulted to `1 MHz`, throttling `gs1900boot` back down to `12.5 MHz` (`1,832 ms`). Setting `50000000` dropped read time to **`539 ms` (`7,020 KiB/s`)**.
2. **Exact Cache Flush & Timing Telemetry (`board/zyxel/gs1900-8/gs1900_boot.c`):**
   - Fixed `flush_cache()` from `30 MiB` (`GS1900_MAX_DECOMP_SIZE`) to exact `g_len` (`9.5 MiB`, ~`25 ms`).
   - Added millisecond read, CRC32, `gunzip`, and total timings on every boot.
3. **Fast-Poll PHY Init (`board/zyxel/gs1900-8/switch_init.c`, `board.c`):**
   - Replaced fixed `mdelay(300)` + `mdelay(50)` with `10 ms` initial wait + `2 ms` readiness polling (~`290 ms` saved).
   - Removed duplicate `gs1900_switch_preinit()` call in `board_late_init()`.
4. **Larger ETH DMA Rings (`drivers/net/rtl838x_eth.c`):**
   - Bumped `RTL_RXLEN` `8 → 32` and `RTL_TXLEN` `8 → 16`, cleared only the active queue's `DMA_IF_RX_RING_CNTR`, and trimmed start delays (`20→2 ms`, `50→5 ms`).
5. **Compiler & Boot Tuning (`configs/zyxel_gs1900_8_rom_defconfig`):**
   - Kept `-Os` for overall code (`253,755 B`; full `-O2` hit `274,371 B > mtd0`) + **`CONFIG_CC_OPTIMIZE_LIBS_FOR_SPEED=y`** (`-O2` for `zlib`/`gunzip`/`crc32`/`lzma`/`string`).
   - Set `CONFIG_BOOTDELAY=2`, `CONFIG_ENV_SPI_MAX_HZ=50000000`, `CONFIG_TFTP_WINDOWSIZE=1` (100% reliable `2.93 MiB/s`; `win=2` hit `4.6 MiB/s` interactively), `CONFIG_TFTP_TSIZE=y`, `CONFIG_CMD_TIME=y`, `CONFIG_CMD_MEMTEST=y`, `CONFIG_CMD_SF_TEST=y`.
6. **Hardware 1-LED/Port Init (`v3.1`, `board/zyxel/gs1900-8/switch_init.c`):**
   - Empirical chase & cable testing proved 2-LED/port mode gave stride 2 (`port 8→LED 7`, `port 7→LED 5`, `port 6→LED 3`).
   - Baking `LED_GLB_CTRL=0x2f396a09`, `LED_MODE_CTRL=0x3e007dea`, `LED_MODE_SEL=0x00000004`, `LED_P_EN_CTRL=0x0000ff00` into `gs1900_switch_preinit()` aligns all 8 ports 1:1 from cold boot while keeping bit 15 = `0` (`green:sys` on `GPIO0`).
   - Full OpenWrt runtime integration lives under [openwrt/gs1900-leds/](../openwrt/gs1900-leds/) (`gs1900-led` CLI, `procd` boot/reload service, LuCI **System → Port LEDs** view, `system.led_sys`, and `/etc/sysupgrade.conf` persistence).

## 4. Verified Live Benchmarks (v2.1 vs v3)

| Metric | v2.1 | v3 (`50 MHz` default) |
|---|---|---|
| `gs1900boot` SPI read (`3,875,577 B`) | `1,959 ms` (`1,932 KiB/s`) | **`539 ms` (`7,020 KiB/s`)** |
| Kernel CRC32 (`0x3b22f9`) | unmeasured (`-Os`) | **`74 ms`** |
| `gunzip` (`9,503,390 B` out) | unmeasured (`-Os`) | **`507 ms`** |
| Cache flush | `31,457,280 B` | **`9,503,390 B`** (~`25 ms`) |
| `gs1900boot` total (crc+gunzip+flush) | ~`1.1+ s` | **`606 ms`** |
| `mtest 0x82000000 0x83000000 0 1` | — | **`0.366 s`, 0 errors** |
| TFTP `win=1` (`5,317,718 B`) | `1.78 s` (`2.92 MiB/s`) | `1.73 s` (`2.93 MiB/s`, 4/4 OK) |
| TFTP `win=2` / `win=4` (interactive) | n/a | `4.6 MiB/s` (2/3 OK) / `5.6 MiB/s` (1/2 OK) |

## 5. Recovery Procedures

- **Live TFTP:** Run `sudo python3 scripts/tftp_recovery_server.py /path/to/images` ([script](../scripts/tftp_recovery_server.py)) serving `gs1900-8-recovery.bin`, `gs1900-8-sysupgrade.bin`, and `gs1900-8-uboot.bin`, then at `GS1900-8#` run `run tftp_boot`, `run tftp_restore`, or `tftpboot 0x81000000 gs1900-8-uboot.bin && gs1900uboot 0x81000000 ${filesize}`.
- **UART YMODEM:** `loady 0x82000000` → `gs1900uboot 0x82000000 ${filesize}` or `gs1900bootm 0x82000000`.
- **Bare-Metal CH341A:** Run `sudo python3 scripts/ch341a_spi_health_check.py --write-test` ([script](../scripts/ch341a_spi_health_check.py)) before `flashrom -p ch341a_spi -w gs1900-8_a1_full_16m_v3_recovery.bin` (`16,777,216 B`).
