// SPDX-License-Identifier: GPL-2.0+
#include <command.h>
#include <cpu_func.h>
#include <gzip.h>
#include <image.h>
#include <malloc.h>
#include <spi.h>
#include <spi_flash.h>
#include <time.h>
#include <asm/io.h>
#include <linux/bitops.h>
#include <linux/string.h>
#include <lzma/LzmaTools.h>
#include <u-boot/crc.h>

#define GS1900_DEFAULT_FLASH_OFFSET	0x00260000U
#define GS1900_MAX_IMAGE_SIZE		0x00da0000U
#define GS1900_MAX_DECOMP_SIZE		0x01e00000U
#define GS1900_UIMAGE_MAGIC		0x83800000U
#define GS1900_STD_UIMAGE_MAGIC		0x27051956U
#define GS1900_SQUASHFS_MAGIC		0x68737173U
#define GS1900_MIPS_RESET_INSN		0x10000001U
#define GS1900_UBOOT_MAX_SIZE		0x00040000U
#define GS1900_UBOOT_MIN_SIZE		0x00010000U
#define GS1900_SECTOR_SIZE		0x00010000U
#define GS1900_RAM_STAGE_ADDR		0x82000000UL

static int gs1900_verify_uimage(const u8 *buf, u32 avail, bool req_gs,
				struct legacy_img_hdr *out_hdr)
{
	struct legacy_img_hdr hdr;
	u32 magic, hcrc, hcalc, dcrc, dcalc, size;

	if (avail < sizeof(hdr)) {
		printf("gs1900: too small (%u B)\n", avail);
		return -1;
	}
	memcpy(&hdr, buf, sizeof(hdr));
	magic = be32_to_cpu(hdr.ih_magic);
	if (req_gs ? (magic != GS1900_UIMAGE_MAGIC) :
	    (magic != GS1900_UIMAGE_MAGIC && magic != GS1900_STD_UIMAGE_MAGIC)) {
		printf("gs1900: bad magic 0x%08x\n", magic);
		return -1;
	}
	hcrc = be32_to_cpu(hdr.ih_hcrc);
	hdr.ih_hcrc = 0;
	hcalc = crc32(0, (const u8 *)&hdr, sizeof(hdr));
	if (hcalc != hcrc) {
		printf("gs1900: hdr CRC 0x%08x != 0x%08x\n", hcalc, hcrc);
		return -1;
	}
	size = be32_to_cpu(hdr.ih_size);
	if (!size || size > avail - sizeof(hdr) || size > GS1900_MAX_IMAGE_SIZE) {
		printf("gs1900: bad payload size %u\n", size);
		return -1;
	}
	dcrc = be32_to_cpu(hdr.ih_dcrc);
	dcalc = crc32(0, buf + sizeof(hdr), size);
	if (dcalc != dcrc) {
		printf("gs1900: data CRC 0x%08x != 0x%08x\n", dcalc, dcrc);
		return -1;
	}
	if (out_hdr)
		*out_hdr = hdr;
	return 0;
}

static int gs1900_boot_uimage_mem(const u8 *buf, u32 avail)
{
	struct legacy_img_hdr hdr;
	u32 size, load, ep;
	const u8 *payload;
	unsigned long out_len;
	ulong t0 = get_timer(0), t1;
	int ret;

	if (gs1900_verify_uimage(buf, avail, false, &hdr))
		return CMD_RET_FAILURE;
	size = be32_to_cpu(hdr.ih_size);
	load = be32_to_cpu(hdr.ih_load);
	ep = be32_to_cpu(hdr.ih_ep);
	payload = buf + sizeof(hdr);
	t1 = get_timer(0);
	printf("gs1900boot: comp=%u size=%u load=0x%08x ep=0x%08x (crc %lu ms)\n",
	       hdr.ih_comp, size, load, ep, t1 - t0);

	if (hdr.ih_comp == IH_COMP_NONE) {
		memcpy((void *)(uintptr_t)load, payload, size);
		out_len = size;
	} else if (hdr.ih_comp == IH_COMP_GZIP) {
		unsigned long g_len = size;

		ret = gunzip((void *)(uintptr_t)load, GS1900_MAX_DECOMP_SIZE,
			     (unsigned char *)payload, &g_len);
		if (ret) {
			printf("gs1900boot: GZIP failed (%d)\n", ret);
			return CMD_RET_FAILURE;
		}
		out_len = g_len;
		printf("gs1900boot: gunzip ok (%lu B in %lu ms)\n", g_len, get_timer(t1));
	} else if (hdr.ih_comp == IH_COMP_LZMA) {
		SizeT lz_len = GS1900_MAX_DECOMP_SIZE;

		ret = lzmaBuffToBuffDecompress((u8 *)(uintptr_t)load, &lz_len,
					       (u8 *)payload, size);
		if (ret) {
			printf("gs1900boot: LZMA failed (%d)\n", ret);
			return CMD_RET_FAILURE;
		}
		out_len = (unsigned long)lz_len;
	} else {
		printf("gs1900boot: unsupported comp %u\n", hdr.ih_comp);
		return CMD_RET_FAILURE;
	}

	writel(0x3, (void *)0xbb000058);
	writel(readl((void *)0xbb000ff8) & ~BIT(30), (void *)0xbb000ff8);
	flush_cache(load, out_len);
	printf("gs1900boot: jumping to 0x%08x (flush %lu B, total %lu ms)...\n", ep, out_len, get_timer(t0));
	((void (*)(int, char **, char **, int))(uintptr_t)ep)(0, NULL, NULL, 0);
	return CMD_RET_FAILURE;
}

static int gs1900_flash_verify(u32 flash_off, const u8 *src, u32 len, u32 max_len)
{
	struct spi_flash *flash;
	u32 erase_len = ALIGN(len, GS1900_SECTOR_SIZE), off, chunk;
	u8 *rbuf;
	int ret = CMD_RET_FAILURE;

	if (erase_len > max_len) {
		printf("gs1900: erase 0x%x > max 0x%x\n", erase_len, max_len);
		return CMD_RET_FAILURE;
	}
	rbuf = malloc(GS1900_SECTOR_SIZE);
	if (!rbuf)
		return CMD_RET_FAILURE;
	flash = spi_flash_probe(CONFIG_SF_DEFAULT_BUS, CONFIG_SF_DEFAULT_CS,
				CONFIG_SF_DEFAULT_SPEED, CONFIG_SF_DEFAULT_MODE);
	if (!flash) {
		printf("gs1900: sf probe failed\n");
		free(rbuf);
		return CMD_RET_FAILURE;
	}
	printf("gs1900: erase 0x%x+0x%x, write %u B\n", flash_off, erase_len, len);
	if (spi_flash_erase(flash, flash_off, erase_len) ||
	    spi_flash_write(flash, flash_off, len, src)) {
		printf("gs1900: erase/write failed\n");
		goto out;
	}
	for (off = 0; off < len; off += chunk) {
		chunk = min(GS1900_SECTOR_SIZE, len - off);
		if (spi_flash_read(flash, flash_off + off, chunk, rbuf) ||
		    memcmp(src + off, rbuf, chunk)) {
			printf("gs1900: VERIFY FAIL @0x%x\n", flash_off + off);
			goto out;
		}
	}
	printf("gs1900: VERIFIED %u B @0x%x\n", len, flash_off);
	ret = CMD_RET_SUCCESS;
out:
	spi_flash_free(flash);
	free(rbuf);
	return ret;
}

static int do_gs1900boot(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	u32 off = (argc >= 2) ? (u32)hextoul(argv[1], NULL) : GS1900_DEFAULT_FLASH_OFFSET;
	struct spi_flash *flash;
	struct legacy_img_hdr hdr;
	u32 magic, size, total;
	u8 *buf = (u8 *)GS1900_RAM_STAGE_ADDR;
	ulong t0, dt;
	int ret;

	flash = spi_flash_probe(CONFIG_SF_DEFAULT_BUS, CONFIG_SF_DEFAULT_CS,
				CONFIG_SF_DEFAULT_SPEED, CONFIG_SF_DEFAULT_MODE);
	if (!flash)
		return CMD_RET_FAILURE;
	ret = spi_flash_read(flash, off, sizeof(hdr), &hdr);
	if (ret) {
		spi_flash_free(flash);
		return CMD_RET_FAILURE;
	}
	magic = be32_to_cpu(hdr.ih_magic);
	size = be32_to_cpu(hdr.ih_size);
	if ((magic != GS1900_UIMAGE_MAGIC && magic != GS1900_STD_UIMAGE_MAGIC) ||
	    !size || size > GS1900_MAX_IMAGE_SIZE - sizeof(hdr)) {
		printf("gs1900boot: bad hdr @0x%x (0x%08x/%u)\n", off, magic, size);
		spi_flash_free(flash);
		return CMD_RET_FAILURE;
	}
	total = sizeof(hdr) + size;
	printf("gs1900boot: reading %u B @0x%x\n", total, off);
	t0 = get_timer(0);
	ret = spi_flash_read(flash, off, total, buf);
	dt = get_timer(t0);
	spi_flash_free(flash);
	if (!ret)
		printf("gs1900boot: read %lu ms (%lu KiB/s)\n", dt, dt ? (ulong)((total / 1024UL) * 1000UL / dt) : 0UL);
	if (ret)
		return CMD_RET_FAILURE;
	return gs1900_boot_uimage_mem(buf, total);
}

static int do_gs1900bootm(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	if (argc < 2)
		return CMD_RET_USAGE;
	return gs1900_boot_uimage_mem((const u8 *)hextoul(argv[1], NULL),
				      GS1900_MAX_IMAGE_SIZE);
}

static int do_gs1900restore(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	const u8 *buf;
	u32 len, pos, k_end;
	struct legacy_img_hdr hdr;
	bool has_hsqs = false;

	if (argc < 3)
		return CMD_RET_USAGE;
	buf = (const u8 *)hextoul(argv[1], NULL);
	len = (u32)hextoul(argv[2], NULL);
	if (len < sizeof(hdr) || len > GS1900_MAX_IMAGE_SIZE) {
		printf("gs1900restore: REFUSING bad len %u\n", len);
		return CMD_RET_FAILURE;
	}
	if (gs1900_verify_uimage(buf, len, true, &hdr))
		return CMD_RET_FAILURE;
	k_end = (u32)sizeof(hdr) + be32_to_cpu(hdr.ih_size);
	for (pos = k_end; pos + 4 <= len; pos += 4) {
		u32 m;

		memcpy(&m, buf + pos, 4);
		if (be32_to_cpu(m) == GS1900_SQUASHFS_MAGIC) {
			has_hsqs = true;
			break;
		}
	}
	if (!has_hsqs) {
		printf("gs1900restore: REFUSING missing hsqs\n");
		return CMD_RET_FAILURE;
	}
	return gs1900_flash_verify(GS1900_DEFAULT_FLASH_OFFSET, buf, len,
				   GS1900_MAX_IMAGE_SIZE);
}

static int do_gs1900uboot(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	const u8 *buf;
	u32 len, rvec;

	if (argc < 3)
		return CMD_RET_USAGE;
	buf = (const u8 *)hextoul(argv[1], NULL);
	len = (u32)hextoul(argv[2], NULL);
	if (len < GS1900_UBOOT_MIN_SIZE || len > GS1900_UBOOT_MAX_SIZE) {
		printf("gs1900uboot: REFUSING bad len %u\n", len);
		return CMD_RET_FAILURE;
	}
	memcpy(&rvec, buf, 4);
	if (be32_to_cpu(rvec) != GS1900_MIPS_RESET_INSN) {
		printf("gs1900uboot: REFUSING bad reset vec 0x%08x\n",
		       be32_to_cpu(rvec));
		return CMD_RET_FAILURE;
	}
	return gs1900_flash_verify(0x00000000U, buf, len, GS1900_UBOOT_MAX_SIZE);
}

U_BOOT_CMD(gs1900boot, 2, 0, do_gs1900boot, "boot OpenWrt from SPI", "[off]");
U_BOOT_CMD(gs1900bootm, 2, 0, do_gs1900bootm, "boot OpenWrt from RAM", "<addr>");
U_BOOT_CMD(gs1900restore, 3, 0, do_gs1900restore, "flash fw @0x260000", "<addr> <len>");
U_BOOT_CMD(gs1900uboot, 3, 0, do_gs1900uboot, "flash u-boot @0x0", "<addr> <len>");
