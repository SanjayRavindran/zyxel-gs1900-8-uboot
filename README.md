# ZyXEL GS1900-8 A1 — Custom U-Boot v2026.10 (v3 Max-Perf) & OpenWrt 25.12.7

Repository: **https://github.com/SanjayRavindran/zyxel-gs1900-8-uboot**

Bare-metal recovery tooling, custom cold-booting **U-Boot `v2026.10` (`v3` Max-Perf Edition)** source/patch, verified **OpenWrt `25.12.7`** configuration metadata, and engineering documentation for the **ZyXEL GS1900-8 A1** managed switch.

> Recovered from a 100% erased (`0xFF`) `MX25L12835F` SPI-NOR flash chip with no OEM U-Boot backup, now running unattended at hardware maximums: **50 MHz SPI (`7,020 KiB/s`, 3.63× faster)**, `-O2` fast zlib/CRC32/LZMA libs, `g_len` exact cache flush, fast-poll PHY init, `32-RX`/`16-TX` DMA rings, Otto WDT reset, `bootlimit=3` boot-loop protection, and stock-compatible `1 KiB` `u-boot-env`.

## Hardware Identity

| Component | Verified Value |
|---|---|
| Model / Revision | ZyXEL GS1900-8 **A1** (confirmed via `RTL8231` `gpio-1:00` active-low `reset`) |
| SoC | Realtek `RTL8380M rev B (6275)` — MIPS 4KEc BE @ `500 MHz` (`0xbb0000d4 = 0x83806800`) |
| DRAM | Nanya `NT5TU128M8GE-AC`, `128 MiB` 8-bit DDR2 @ `300 MHz` (LXB `200 MHz`) |
| Calibrated DDR2 Tap | `0x101e0f00` (fast-path `F 101e0f00 O` with automatic 2D-sweep fallback) |
| SPI-NOR Flash | Macronix `MX25L12835F`, `16 MiB` (`RDID c2 20 18`, **50 MHz** `SFCR=0x3fc00044`) |
| Switch PHYs | 8× internal `RTL8218B` (ports `8..15`), CPU port `28` (`eth0: ethernet@1b00a300`) |
| `RTL8231` #1 | Hardware Serial LED controller (`LED_CLK`/`LED_DAT` pins 122/123) — drives all 8 port LEDs in ASIC |
| `RTL8231` #2 | MDIO GPIO expander (`gpio-1:00`, `gpiochip1`, 37 GPIOs `536–572`); `gpio-539` = `reset`, 36 spare |
| Factory MAC Block | `10:7b:ef:e4:03:ba` – `10:7b:ef:e4:03:c2` (`ethaddr=10:7b:ef:e4:03:ba`) |
| Live LAN IP | `192.168.1.92/24` (gw/DNS `192.168.1.1`, hostname `gs1900-8`) |
| Bootloader | Custom U-Boot `v2026.10` (**`v3.1`**, `253,755 B`, `8,389 B` headroom under `mtd0`, 1-LED/port init) |
| OS | OpenWrt `25.12.7` (`r33553-be3d18fc70`, Linux `6.12.122`, `apk` package manager) |

## U-Boot v2.1 vs v3 Live Benchmarks

| Metric | v2.1 (Baseline) | v3 (Max-Perf) | Gain |
|---|---|---|---|
| SPI Read (`3,875,577 B`) | `1,959 ms` (`1,932 KiB/s`) | **`539 ms` (`7,020 KiB/s`)** | **3.63× faster** |
| Kernel CRC32 (`3.7 MiB`) | unmeasured (`-Os`) | **`74 ms`** (`-O2` libs) | fast `-O2` libs |
| `gunzip` (`9.5 MiB` out) | unmeasured (`-Os`) | **`507 ms`** (`18.3 MiB/s`) | fast `-O2` libs |
| Cache Flush | `30 MiB` (over-flushed) | **`9.5 MiB`** (`g_len`, ~`25 ms`) | **3.3× less flushed** |
| Total `gs1900boot` (read+crc+gunzip+flush) | ~`3.0+ s` | **`1,145 ms` (`1.15 s`)** | **~2.6× faster** |
| PHY Patch Wait | `300 ms` + `50 ms` fixed | `10 ms` + `2 ms` poll | **~290 ms saved** |
| `bootdelay` | `3 s` | **`2 s`** | **1.0 s saved** |
| DRAM `mtest` (`16 MiB`) | — | **`0.366 s`**, 0 errors | verified |
| TFTP (`5.3 MiB`, default `win=1`) | `1,780 ms` (`2.92 MiB/s`) | `1,732 ms` (`2.93 MiB/s`, `win=2`: **`4.6 MiB/s`**) | 100% reliable |
| ROM Size / `mtd0` Headroom | `240,507 B` / `21,637 B` | `253,755 B` / `8,389 B` | fits `256 KiB` |

## Repository Layout

- [README.md](README.md) — Overview, hardware identity, and benchmark summary
- [BUILD.md](BUILD.md) — Step-by-step instructions to build, verify, and assemble a `16 MiB` recovery image
- [LICENSE](LICENSE) — `GPL-2.0-or-later`
- [docs/zyxel-gs1900-8-uboot-and-recovery-guide.md](docs/zyxel-gs1900-8-uboot-and-recovery-guide.md) — Complete register map, dual-`RTL8231` analysis, MTD layout, U-Boot v3 internals, recovery playbooks, and live verification results
- [uboot/0001-zyxel-gs1900-8-v2026.10.patch](uboot/0001-zyxel-gs1900-8-v2026.10.patch) — Clean `63 KiB` patch against upstream U-Boot `v2026.10` (`55084065`)
- [uboot/src/](uboot/src/) — Extracted board, SoC, driver, DTS, and defconfig sources for easy review
- [scripts/tftp_recovery_server.py](scripts/tftp_recovery_server.py) — Standalone read-only Python RFC 1350 + `blksize`/`tsize` TFTP server
- [scripts/ch341a_spi_health_check.py](scripts/ch341a_spi_health_check.py) — Finite-timeout `MX25L12835F` CH341A pin-contact & erase/write health check
- [openwrt/gs1900-leds/](openwrt/gs1900-leds/) — OpenWrt `25.12.7` LED integration (UCI `/etc/config/gs1900_leds`, CLI `/usr/sbin/gs1900-led`, `procd` boot/reload service, LuCI **System → Port LEDs** view)
- [backups/SHA256SUMS](backups/SHA256SUMS) — Checksums & env sources ([env1_v3.txt](backups/env1_v3.txt), [env2.txt](backups/env2.txt)); binary `.bin` dumps, `archive_20261227/`, and confidential `datasheet.pdf` stay strictly local via `.gitignore`
- [skills/zyxel-gs1900-8-ops/SKILL.md](skills/zyxel-gs1900-8-ops/SKILL.md) — Reusable Antigravity operational skill

## Quick Recovery Commands (at `GS1900-8#`)

With `sudo python3 scripts/tftp_recovery_server.py /path/to/images` running on `192.168.1.15:69`:

```text
# Boot OpenWrt 25.12.7 initramfs over TFTP without touching SPI flash:
run tftp_boot

# Optional faster TFTP burst on a clean Gigabit link (4.6 MiB/s):
setenv tftpwindowsize 2; run tftp_boot

# Download & flash OpenWrt 25.12.7 sysupgrade (safety-checked @0x260000):
run tftp_restore

# Upgrade U-Boot safely from RAM (checks MIPS reset vector + size + byte-verifies @0x0):
tftpboot 0x81000000 gs1900-8-uboot.bin
gs1900uboot 0x81000000 ${filesize}
```

## OpenWrt LED Control (CLI & LuCI)

- **LuCI:** `System → Port LEDs` (`lan1..lan8`: Hardware Link/Activity, Force On, Force Off, Blink Slow, Blink Fast) and `System → LED Configuration` (`green:sys`).
- **CLI:**
  ```sh
  gs1900-led status
  gs1900-led hw                 # all 8 ports hardware Link/Activity
  gs1900-led off                # all 8 port LEDs off
  gs1900-led set 4 blink        # override single port (1..8|all)
  gs1900-led sys heartbeat      # green:sys trigger (on|off|blink|heartbeat)
  ```
