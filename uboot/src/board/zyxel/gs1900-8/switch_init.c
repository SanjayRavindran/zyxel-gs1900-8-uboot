// SPDX-License-Identifier: GPL-2.0+
/*
 * Modular RTL8380M 8-port internal-PHY (RTL8218B, ports 8..15) pre-init
 * for Zyxel GS1900-8 A1. Preserves mdio_gpio/RTL8231 pinmux (0xbb00a000,
 * 0xbb00a0e0) so Linux probes RTL8231 cleanly.
 */
#include <asm/io.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/types.h>
#include <stdio.h>

#define SW_BASE			0xbb000000UL
#define SMI_GLB_CTRL		(SW_BASE + 0xa100)
#define SMI_POLL_CTRL		(SW_BASE + 0xa17c)
#define SMI_ACCESS_PHY_CTRL_0	(SW_BASE + 0xa1b8)
#define SMI_ACCESS_PHY_CTRL_1	(SW_BASE + 0xa1bc)
#define SMI_ACCESS_PHY_CTRL_2	(SW_BASE + 0xa1c0)
#define SMI_PAGE_RAW		0xfff

#define GS1900_PHY_BASE		8
#define GS1900_PHY_COUNT	8

struct phy_port_ent {
	u8 reg;
	u16 val;
};

static const struct phy_port_ent int8218b_6275_a[] = {
	{ 0x1f, 0x0b82 }, { 0x10, 0x0000 }, { 0x1f, 0x0a44 }, { 0x11, 0x0418 },
	{ 0x1f, 0x0bc0 }, { 0x16, 0x0c00 }, { 0x1f, 0x0000 }, { 0x1b, 0x809a },
	{ 0x1c, 0x8933 }, { 0x1b, 0x80a3 }, { 0x1c, 0x9233 }, { 0x1b, 0x80ac },
	{ 0x1c, 0xa444 }, { 0x1b, 0x809f }, { 0x1c, 0x6b00 }, { 0x1b, 0x80a8 },
	{ 0x1c, 0x6b22 }, { 0x1b, 0x80b1 }, { 0x1c, 0x6b23 }, { 0x1f, 0x0bc4 },
	{ 0x17, 0xa200 },
};

static const struct phy_port_ent int8218b_6275_b[] = {
	{ 0x1f, 0x0b82 }, { 0x10, 0x0000 }, { 0x1f, 0x0a44 }, { 0x11, 0x0418 },
	{ 0x1f, 0x0bc0 }, { 0x16, 0x0c00 }, { 0x1f, 0x0000 }, { 0x1b, 0x809a },
	{ 0x1c, 0xa444 }, { 0x1b, 0x80a3 }, { 0x1c, 0xa444 }, { 0x1b, 0x80ac },
	{ 0x1c, 0xa444 }, { 0x1b, 0x809f }, { 0x1c, 0x6b20 }, { 0x1b, 0x80a8 },
	{ 0x1c, 0x6b24 }, { 0x1b, 0x80b1 }, { 0x1c, 0x6b24 }, { 0x1b, 0x8012 },
	{ 0x1c, 0xffff }, { 0x1b, 0x81bd }, { 0x1c, 0x2801 }, { 0x1b, 0x8100 },
	{ 0x1c, 0xe91e }, { 0x1b, 0x811f }, { 0x1c, 0xe90e }, { 0x1b, 0x827b },
	{ 0x1c, 0x0000 }, { 0x1f, 0x0bc4 }, { 0x17, 0xb200 },
};

static int smi_wait(void)
{
	int t;

	for (t = 0; t < 10000; t++) {
		if (!(readl((void *)SMI_ACCESS_PHY_CTRL_1) & 1))
			return 0;
		udelay(10);
	}
	return -1;
}

static int smi_read(u32 port, u32 page, u32 reg, u32 *val)
{
	u32 v;

	if (port > 28) {
		*val = 0xffff;
		return -1;
	}
	if (smi_wait())
		return -1;
	writel((readl((void *)SMI_ACCESS_PHY_CTRL_2) & 0x0000ffff) | (port << 16),
	       (void *)SMI_ACCESS_PHY_CTRL_2);
	v = ((reg & 0x1f) << 20) | ((page & 0xfff) << 3) | (0x1f << 15);
	writel(v, (void *)SMI_ACCESS_PHY_CTRL_1);
	writel(v | 1, (void *)SMI_ACCESS_PHY_CTRL_1);
	if (smi_wait())
		return -1;
	*val = readl((void *)SMI_ACCESS_PHY_CTRL_2) & 0xffff;
	return 0;
}

static int smi_write(u32 port, u32 page, u32 reg, u16 val)
{
	u32 v;

	if (port > 28 || smi_wait())
		return -1;
	writel(BIT(port), (void *)SMI_ACCESS_PHY_CTRL_0);
	writel((readl((void *)SMI_ACCESS_PHY_CTRL_2) & 0x0000ffff) | ((u32)val << 16),
	       (void *)SMI_ACCESS_PHY_CTRL_2);
	v = ((page & 0xfff) << 3) | ((reg & 0x1f) << 20) |
	    (readl((void *)SMI_ACCESS_PHY_CTRL_1) & 0xfe000005) | 0xf8005;
	writel(v, (void *)SMI_ACCESS_PHY_CTRL_1);
	return smi_wait();
}

static int phy_wait_patch_ready(u32 base, u32 nports)
{
	u32 i, val = 0;
	int tries, fails = 0;

	for (i = 0; i < nports; i++) {
		smi_write(base + i, SMI_PAGE_RAW, 0x1f, 0x0b82);
		smi_write(base + i, SMI_PAGE_RAW, 0x10, 0x0010);
	}
	mdelay(10);
	for (i = 0; i < nports; i++) {
		for (tries = 0; tries < 250; tries++) {
			val = 0;
			smi_read(base + i, 0x0b80, 0x10, &val);
			if (val & 0x40)
				break;
			mdelay(2);
		}
		if (tries == 250) {
			printf("GS1900-8: PHY port %u patch timeout (0x%x)\n", base + i, val);
			fails++;
		}
	}
	return fails;
}

static void apply_perport(u32 base, const struct phy_port_ent *tbl, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		smi_write(base, SMI_PAGE_RAW, tbl[i].reg, tbl[i].val);
}

static void write_ipd_a42_trim(u32 base)
{
	static const u16 trim[8] = {
		0x0f91, 0x0fd1, 0x0fd1, 0x0f51, 0x0f91, 0x0fd1, 0x0fd1, 0x0f51,
	};
	u32 i;

	for (i = 0; i < 8; i++) {
		smi_write(base + i, SMI_PAGE_RAW, 0x1f, 0x0a42);
		smi_write(base + i, SMI_PAGE_RAW, 0x16, trim[i]);
	}
}

static int init_int_rtl8218b(u32 base)
{
	u32 id = 0, i;
	int flag_b, fails;

	smi_write(base, 0x1f, 0x1b, 0x0002);
	smi_read(base, 0x1f, 0x1c, &id);
	if (id != 0x6275) {
		printf("GS1900-8: int PHY %u unexpected id 0x%x\n", base, id);
		return 1;
	}
	writel(readl((void *)SMI_GLB_CTRL) | 0x8000, (void *)SMI_GLB_CTRL);
	flag_b = (readl((void *)(SW_BASE + 0x3b28)) == 1);
	mdelay(100);
	fails = phy_wait_patch_ready(base, GS1900_PHY_COUNT);
	if (fails)
		return fails;
	for (i = 0; i < GS1900_PHY_COUNT; i++) {
		if (flag_b)
			apply_perport(base + i, int8218b_6275_b, ARRAY_SIZE(int8218b_6275_b));
		else
			apply_perport(base + i, int8218b_6275_a, ARRAY_SIZE(int8218b_6275_a));
	}
	if (flag_b)
		write_ipd_a42_trim(base);
	mdelay(1);
	return 0;
}

void gs1900_switch_preinit(void)
{
	static bool done;
	u32 d4, p, val;
	int fails;

	if (done)
		return;
	done = true;

	writel(0x00000003, (void *)(SW_BASE + 0x0058));
	d4 = readl((void *)(SW_BASE + 0x00d4));
	if ((d4 & 0xffff0000U) != 0x83800000U && (d4 & 0xffff0000U) != 0x83820000U) {
		printf("GS1900-8: unexpected model reg 0x%08x, skip switch init\n", d4);
		return;
	}
	writel(0, (void *)SMI_POLL_CTRL);
	writel(readl((void *)(SW_BASE + 0x6b8c)) | 0x800, (void *)(SW_BASE + 0x6b8c));
	for (p = GS1900_PHY_BASE; p < GS1900_PHY_BASE + GS1900_PHY_COUNT; p++) {
		void *fmr = (void *)(SW_BASE + 0xa104 + p * 4);

		writel(readl(fmr) & 0xf6dfffff, fmr);
	}
	writel(readl((void *)(SW_BASE + 0x3378)) | 1, (void *)(SW_BASE + 0x3378));
	writel(readl((void *)SMI_GLB_CTRL) | 0x8000, (void *)SMI_GLB_CTRL);
	mdelay(10);

	fails = init_int_rtl8218b(GS1900_PHY_BASE);
	for (p = GS1900_PHY_BASE; p < GS1900_PHY_BASE + GS1900_PHY_COUNT; p++) {
		smi_write(p, 0x0000, 0x1e, 0x0001);
		smi_write(p, 0x0000, 0x0d, 0x0007);
		smi_write(p, 0x0000, 0x0e, 0x003c);
		smi_write(p, 0x0000, 0x0d, 0x4007);
		smi_write(p, 0x0000, 0x0e, 0x0000);
		val = 0;
		smi_read(p, 0x0a43, 0x19, &val);
		smi_write(p, 0x0a43, 0x19, val & ~0x10U);
		val = 0;
		smi_read(p, 0x0000, 0x00, &val);
		val &= ~0x800U;
		if (val & 0x1000)
			val |= 0x200;
		smi_write(p, 0x0000, 0x00, val);
		smi_write(p, 0x0000, 0x1e, 0x0000);
		writel(readl((void *)(SW_BASE + 0xd560 + p * 0x80)) | 0x3,
		       (void *)(SW_BASE + 0xd560 + p * 0x80));
	}
	writel(0x0000ff00, (void *)SMI_POLL_CTRL);
	writel(readl((void *)SMI_GLB_CTRL) | 0x8000, (void *)SMI_GLB_CTRL);
	writel(0x00000004, (void *)(SW_BASE + 0x003c));

	/*
	 * Initialize RTL8380M 1-LED/port hardware LED engine for GS1900-8 A1
	 * (ports 8..15 -> front-panel LEDs 1..8; bit 15=0 keeps green:sys on GPIO0).
	 */
	writel(0x2f396a09, (void *)(SW_BASE + 0xa000)); /* LED_GLB_CTRL */
	writel(0x3e007dea, (void *)(SW_BASE + 0xa004)); /* LED_MODE_CTRL */
	writel(0x00000004, (void *)(SW_BASE + 0x1004)); /* LED_MODE_SEL */
	writel(0x0000ff00, (void *)(SW_BASE + 0xa008)); /* LED_P_EN_CTRL */
	if (fails)
		printf("GS1900-8: int PHY init done WITH %d warnings\n", fails);
	else
		printf("GS1900-8: 8-port internal RTL8218B ready\n");
}
