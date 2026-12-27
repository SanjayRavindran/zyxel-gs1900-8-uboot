---
name: zyxel-gs1900-8-ops
description: Operate, recover, upgrade OpenWrt 25.12.7, manage LEDs, and build/flash custom U-Boot 2026.10 v3.1 (50 MHz SPI, 1-LED/port, bootlimit=3) on the ZyXEL GS1900-8 A1 switch (192.168.1.92).
---

# ZyXEL GS1900-8 A1 Operations & U-Boot v3.1 Runbook

Operational reference for the **ZyXEL GS1900-8 A1** (`192.168.1.92`, Realtek `RTL8380M rev B 6275`, `128 MiB` 8-bit DDR2 `NT5TU128M8GE-AC`, `16 MiB` `MX25L12835F` SPI-NOR, 2× `RTL8231`, factory MAC `10:7b:ef:e4:03:ba`–`03:c2`), running custom cold-booting **U-Boot `v2026.10` (`v3.1` Max-Perf + 1-LED/port)** and **OpenWrt `25.12.7`** (`r33553-be3d18fc70`, `apk`).

- **GitHub Repo:** https://github.com/SanjayRavindran/zyxel-gs1900-8-uboot
- **Local Workspace:** `C:\Users\Sanjay\Documents\AI Projects\zyxel\` (`README.md`, `BUILD.md`, `docs/`, `uboot/`, `scripts/`, `openwrt/gs1900-leds/`, `skills/`, `backups/` + `SHA256SUMS`; local-only `datasheet.pdf` and `backups/*.bin` / `backups/archive_20261227/`).

## Safety Rules
- **NEVER touch `/home/zero/u-boot-jg926a`** or disrupt production HPE JG926A (`192.168.1.20`).
- **Atorch GR2P-WS guard:** Before toggling `home-assistant:gr2pws_switch` (`off`/`on`), ALWAYS call `gr2pws_status` and confirm `power_w < 12` (GS1900-8 draws ~`3.3–4.0 W`).
- **Never leave OpenWrt GS1900-8 on `192.168.1.1`** (conflicts with VyOS gateway `192.168.1.1`); keep static `192.168.1.92/24`.
- **Over-LAN `mtd0` flashing:** Install `kmod-mtd-rw`, `insmod mtd-rw i_want_a_brick=1`, `mtd write`, **verify `head -c <SIZE> /dev/mtd0 | sha256sum` BEFORE rebooting**, then `rmmod mtd-rw`.
- **Never commit `datasheet.pdf` or `*.bin` dumps** to public GitHub; never print secrets/passwords.

## Verified Hardware Registers, Dual RTL8231 & LED Mapping
- **Model ID:** `0xbb0000d4 = 0x83806800` (`0xbb0000d8` reads `0x0`).
- **Otto WDT SoC Reset:** `writel(0x80000000, 0xb8003158)`.
- **SPI (`SFCR` `0xb8001200`):** `0x3fc00044` (`div=1`, **50 MHz**, `CONFIG_SF_DEFAULT_SPEED=50000000` — **7,020 KiB/s** read, `539 ms` for `3.7 MiB` kernel).
- **DDR2 Calibrated Tap:** `0x101e0f00` (fast-path `F 101e0f00 O` with 2D-sweep fallback).
- **GS1900-8 A1 1-LED/Port Registers (baked into U-Boot `v3.1` `switch_init.c`):**
  - `LED_GLB_CTRL` (`0xbb00a000`) = `0x2f396a09` (bit 15=`0` keeps `green:sys` on `GPIO0`)
  - `LED_MODE_CTRL` (`0xbb00a004`) = `0x3e007dea`
  - `LED_MODE_SEL` (`0xbb001004`) = `0x00000004`
  - `LED_P_EN_CTRL` (`0xbb00a008`) = `0x0000ff00`
- **OpenWrt LED Control (`openwrt/gs1900-leds/`):**
  - LuCI: `System → Port LEDs` (`lan1..lan8`: Hardware, On, Off, Blink Slow, Blink Fast) & `System → LED Configuration` (`green:sys`).
  - CLI: `gs1900-led <apply|status|hw|off|set <1..8|all> <mode>|sys <on|off|blink|heartbeat>>`.
  - Persists via `/etc/init.d/gs1900-leds` (`procd` reload trigger) and `/etc/sysupgrade.conf`.
- **Dual `RTL8231`:** #1 = HW Serial LED controller (pins 122/123); #2 = MDIO GPIO expander (`gpio-1:00`, `gpio-539` active-low `reset`, 36 spare pins).

## SPI-NOR MTD (`MX25L12835F`, 16 MiB)
- `mtd0` `0x000000` (`256 KiB`): `u-boot` (`v3.1`, `253,755 B`, `8,389 B` headroom, `CRC32=0xf9acf17e`)
- `mtd1` `0x040000` (`64 KiB`): `u-boot-env` (**`CONFIG_ENV_SIZE=0x400`, 1 KiB**, stock `/etc/fw_env.config` compatible)
- `mtd2` `0x050000` (`64 KiB`): `u-boot-env2` (`mac_start`/`mac_end`)
- `mtd5` `0x260000` (`0xda0000`): `firmware` (`ih_magic=0x83800000`, `comp=1` GZIP in `25.12.7`)
- `mtdblock8`: persistent JFFS2 `/overlay` (`7.3M`).

## Key Verified Artifacts (`backups/SHA256SUMS`)
- `u-boot-gs1900-8-v3.1-rom.bin`: `a7402efd618553c0f025505f1bf91aa82445a3461c270c4412dec477cc07f3e7`
- `u-boot-env-v3-1k.bin`: `e224741f7e1f570da373ba989427ba7402e75e8b9402a3f7c7d5599b1dd7f461`
- `gs1900-8_a1_full_16m_v3.1_recovery.bin`: `345168e27bba8dae5717261bbd2e69486fff5ef77bf8701ff2a8db3a16829b1f`
- `uboot/0001-zyxel-gs1900-8-v2026.10.patch`: `bba129fda767b21cb5c0f6fe00a1f2343ddbd5d3b50ed4478ded0036e8bfbad2`
