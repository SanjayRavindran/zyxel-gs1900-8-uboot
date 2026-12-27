---
name: zyxel-gs1900-8-ops
description: Operate, recover, upgrade OpenWrt 25.12.7, and build/flash custom U-Boot 2026.10 v3 max-perf (50 MHz SPI, TFTP/YMODEM/CH341A, bootlimit=3) on the ZyXEL GS1900-8 A1 switch (192.168.1.92).
---

# ZyXEL GS1900-8 A1 Operations & U-Boot v3 Runbook

Operational reference for the **ZyXEL GS1900-8 A1** (`192.168.1.92`, Realtek `RTL8380M rev B 6275`, `128 MiB` 8-bit DDR2 `NT5TU128M8GE-AC`, `16 MiB` `MX25L12835F` SPI-NOR, 2× `RTL8231`, factory MAC `10:7b:ef:e4:03:ba`–`03:c2`), running custom cold-booting **U-Boot `v2026.10` (`v3` Max-Perf)** and **OpenWrt `25.12.7`** (`r33553-be3d18fc70`, `apk`).

- **GitHub Repo:** https://github.com/SanjayRavindran/zyxel-gs1900-8-uboot
- **Local Workspace:** `C:\Users\Sanjay\Documents\AI Projects\zyxel\` (`README.md`, `BUILD.md`, `docs/`, `uboot/`, `scripts/`, `skills/`, `backups/` + `SHA256SUMS`; local-only `datasheet.pdf` and `backups/*.bin` / `backups/archive_20261227/`).

## Safety Rules
- **NEVER touch `/home/zero/u-boot-jg926a`** or disrupt production HPE JG926A (`192.168.1.20`).
- **Atorch GR2P-WS guard:** Before toggling `home-assistant:gr2pws_switch` (`off`/`on`), ALWAYS call `gr2pws_status` and confirm `power_w < 12` (GS1900-8 draws ~`3.3–4.0 W`).
- **Never leave OpenWrt GS1900-8 on `192.168.1.1`** (conflicts with VyOS gateway `192.168.1.1`); keep static `192.168.1.92/24`.
- **Never commit `datasheet.pdf` or `*.bin` dumps** to public GitHub; never print secrets/passwords.
- OpenWrt `25.12.7` uses `apk` (not `opkg`) and BusyBox `ip` has no `-br` flag.

## Live Access & Hosts
- **Switch LAN:** `192.168.1.92/24` (gw/DNS `192.168.1.1`, hostname `gs1900-8`, `switch.1`).
- **UART Console:** `zero@192.168.1.107`, `/dev/ttyUSB0` at `115200 8N1`, root `screen` session **`gs1900-uart`** logging to **`/tmp/gs1900_uart.log`**.
- **Build Host:** `zero@192.168.1.15:/home/zero/u-boot-gs1900-8` (toolchain: `/home/zero/openwrt-g010sp/staging_dir/toolchain-mips_24kc_gcc-14.3.0_musl/bin/mips-openwrt-linux-musl-`).

## Verified Hardware Registers, Dual RTL8231 & MTD Layout
- **Model ID:** `0xbb0000d4 = 0x83806800` (`0xbb0000d8` reads `0x0` on RTL8380M).
- **Otto WDT SoC Reset:** `writel(0x80000000, 0xb8003158)` (`0xbb00003c=1` stalls on RTL8380M).
- **SPI (`SFCR` `0xb8001200`):** `0x3fc00044` (`div=1`, **50 MHz**, `CONFIG_SF_DEFAULT_SPEED=50000000` — **7,020 KiB/s** read, `539 ms` for `3.7 MiB` kernel).
- **DDR2 Calibrated Tap:** `0x101e0f00` (fast-path `F 101e0f00 O` with 2D-sweep fallback).
- **PHYs & Dual `RTL8231`:**
  - 8× internal `RTL8218B` ports `8..15` (`SMI_POLL_CTRL=0xff00`), CPU port `28` (`eth0: ethernet@1b00a300`).
  - `RTL8231` #1: Hardware Serial LED controller (`LED_CLK`/`LED_DAT` pins 122/123, `led_glb_ctrl=0x2f396a3f`, zero CPU load).
  - `RTL8231` #2: MDIO GPIO expander (`gpio-1:00`, `gpiochip1`, 37 GPIOs `536–572`); `gpio-539` = active-low `reset`, 36 spare pins.
- **Bootcount SRAM:** `0xbf00ff80` (counter), `0xbf00ff84` (`0x41c001b0` magic). `bootlimit=3` triggers `altbootcmd=run recovery`.
- **SPI-NOR MTD (`MX25L12835F`, 16 MiB):**
  - `mtd0` `0x000000` (`256 KiB`): `u-boot` (`v3`, `253,755 B`, `8,389 B` headroom, `CRC32=0x26894f62`)
  - `mtd1` `0x040000` (`64 KiB`): `u-boot-env` (**`CONFIG_ENV_SIZE=0x400`, 1 KiB**, stock `/etc/fw_env.config` compatible)
  - `mtd2` `0x050000` (`64 KiB`): `u-boot-env2` (`mac_start`/`mac_end`)
  - `mtd3`/`mtd4` `0x060000`/`0x160000` (`1 MiB` each): `jffs`/`jffs2`
  - `mtd5` `0x260000` (`0xda0000`): `firmware` (`ih_magic=0x83800000`, `comp=1` GZIP in `25.12.7`)
  - `mtdblock8`: persistent JFFS2 `/overlay` (`7.3M`).

## U-Boot v3 Tuning Highlights & Recovery Scripts
- `gs1900boot`: `read 539 ms (7020 KiB/s)`, `crc 74 ms`, `gunzip 507 ms (9.5 MiB)`, `flush 9,503,390 B (~25 ms)`, `total 606 ms` after read.
- `CONFIG_CC_OPTIMIZE_FOR_SIZE=y` + `CONFIG_CC_OPTIMIZE_LIBS_FOR_SPEED=y` (full `-O2` exceeded `mtd0` at `274,371 B`).
- `CONFIG_BOOTDELAY=2`, `CONFIG_SF_DEFAULT_SPEED=50000000`, `CONFIG_ENV_SPI_MAX_HZ=50000000`, `CONFIG_TFTP_WINDOWSIZE=1` (reliable `2.93 MiB/s`; `setenv tftpwindowsize 2` gives `4.6 MiB/s` interactively).
- `scripts/tftp_recovery_server.py`: Read-only RFC 1350 + `blksize`/`tsize` TFTP server (`192.168.1.15:69`).
- `scripts/ch341a_spi_health_check.py`: Finite-timeout CH341A pin-contact & erase/write test before `flashrom -w`.

## Verified Artifacts (`backups/SHA256SUMS`)
- `u-boot-gs1900-8-v3-rom.bin`: `e8998d876a2bfe51861eeb6be2d4de1906a96a03fc905261fc2d57f87cd2aa30`
- `u-boot-env-v3-1k.bin`: `e224741f7e1f570da373ba989427ba7402e75e8b9402a3f7c7d5599b1dd7f461`
- `gs1900-8_a1_full_16m_v3_recovery.bin`: `c5c331e092808fb9039e929657cd6614358d7b05bcf32034397954e674f296f0`
- `uboot/0001-zyxel-gs1900-8-v2026.10.patch`: `735a05391c54f8b970ca1e8500001d562179d03dec6a646c4074b99b15420eff`
