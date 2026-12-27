# Building U-Boot v2026.10 (v3 Max-Perf) for ZyXEL GS1900-8 A1

## Prerequisites

- Linux build host (tested on Ubuntu x86_64)
- MIPS32 BE musl cross-compiler (`mips-openwrt-linux-musl-gcc`, e.g., from OpenWrt 25.12 `realtek/rtl838x` toolchain)
- Standard build dependencies: `make`, `bison`, `flex`, `libssl-dev`, `python3`, `git`, `bc`, `device-tree-compiler`

## 1. Clone Upstream U-Boot & Apply Patch

```bash
git clone https://source.denx.de/u-boot/u-boot.git u-boot-gs1900-8
cd u-boot-gs1900-8
git checkout 55084065   # v2026.10
git apply /path/to/zyxel-gs1900-8-uboot/uboot/0001-zyxel-gs1900-8-v2026.10.patch
```

## 2. Configure & Build

```bash
export CROSS_COMPILE=/path/to/toolchain-mips_24kc_gcc-14.3.0_musl/bin/mips-openwrt-linux-musl-
export ARCH=mips

# ROM image (cold-boot from SPI-NOR offset 0x0)
make zyxel_gs1900_8_rom_defconfig
make -j"$(nproc)" u-boot.bin
cp u-boot.bin u-boot-gs1900-8-v3-rom.bin

# Optional RAM image (chainload via `tftpboot 0x81000000 ... && go 0x81000000`)
make zyxel_gs1900_8_ram_defconfig
make -j"$(nproc)" u-boot.bin
cp u-boot.bin u-boot-gs1900-8-v3-ram.bin
```

> **Note:** Keep `CONFIG_CC_OPTIMIZE_FOR_SIZE=y` + `CONFIG_CC_OPTIMIZE_LIBS_FOR_SPEED=y`.
> Full `-O2` across all U-Boot code grows the ROM binary to ~274 KiB, exceeding `mtd0` (256 KiB).

## 3. Mandatory Offline Verification Gates

Before flashing any ROM image, verify both the SRAM preloader (`ddr_init.o`) and ROM size/reset vector:

```bash
# 1. ROM size must fit inside mtd0 (262,144 B); v3 builds at 253,755 B (8,389 B headroom)
stat -c %s u-boot-gs1900-8-v3-rom.bin

# 2. First word must be MIPS reset vector branch 0x10000001
python3 -c 'import struct; d=open("u-boot-gs1900-8-v3-rom.bin","rb").read(4); print(hex(struct.unpack(">I",d)[0]))'

# 3. ddr_init.o must stay strictly PIC, < 8 KiB, zero .rel.text.*, zero j/jal/jalr
${CROSS_COMPILE}size arch/mips/mach-rtl838x/ddr_init.o
${CROSS_COMPILE}readelf -r arch/mips/mach-rtl838x/ddr_init.o | grep -c 'rel\.text' || true
${CROSS_COMPILE}objdump -d arch/mips/mach-rtl838x/ddr_init.o | grep -cE '\s(j|jal|jalr)\s' || true
```

Expected v3 values:
- `u-boot-gs1900-8-v3-rom.bin`: `253,755 B` (`8,389 B` headroom)
- Reset vector: `0x10000001`
- `ddr_init.o` `.text`: `4,920 B` (`< 8,192 B`), `0` relocations, `0` jumps

## 4. Generate Stock-Compatible 1 KiB U-Boot Environment

OpenWrt `25.12.7` uses `/etc/fw_env.config` pointing to `/dev/mtd1 0x0 0x400 0x10000` (`1 KiB`):

```bash
./tools/mkenvimage -b -s 0x400 -o u-boot-env-v3-1k.bin /path/to/backups/env1_v3.txt
```

## 5. Assemble Complete 16 MiB Bare-Metal CH341A Recovery Image

```bash
python3 - <<'PY'
img = bytearray(b"\xff" * 0x1000000)
def put(off, path):
    data = open(path, "rb").read()
    img[off:off + len(data)] = data
put(0x000000, "u-boot-gs1900-8-v3-rom.bin")
put(0x040000, "u-boot-env-v3-1k.bin")
put(0x050000, "u-boot-env2.bin")
put(0x260000, "openwrt-25.12.7-realtek-rtl838x-zyxel_gs1900-8-a1-squashfs-sysupgrade.bin")
open("gs1900-8_a1_full_16m_v3_recovery.bin", "wb").write(img)
PY
```

Flash only after running `scripts/ch341a_spi_health_check.py` to confirm clean SPI pin contact.
