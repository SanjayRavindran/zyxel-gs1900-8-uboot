// SPDX-License-Identifier: GPL-2.0+
#include <env.h>
#include <init.h>
#include <net.h>
#include <asm/global_data.h>
#include <asm/io.h>
#include <linux/types.h>

DECLARE_GLOBAL_DATA_PTR;

extern void gs1900_switch_preinit(void);

static const u8 gs1900_default_mac[6] = { 0x10, 0x7b, 0xef, 0xe4, 0x03, 0xba };

int board_init(void)
{
	gs1900_switch_preinit();
	return 0;
}

int board_late_init(void)
{
	u8 mac[6];
	u32 hi, lo;

	if (!eth_env_get_enetaddr("ethaddr", mac)) {
		memcpy(mac, gs1900_default_mac, 6);
		eth_env_set_enetaddr("ethaddr", mac);
	}
	hi = ((u32)mac[0] << 8) | mac[1];
	lo = ((u32)mac[2] << 24) | ((u32)mac[3] << 16) |
	     ((u32)mac[4] << 8) | mac[5];

	writel(0x3, (void *)0xbb000058);
	writel(hi, (void *)0xbb00a9ec);
	writel(lo, (void *)0xbb00a9f0);
	writel(hi, (void *)0xbb006b04);
	writel(lo, (void *)0xbb006b08);
	writel(hi, (void *)0xbb00a320);
	writel(lo, (void *)0xbb00a324);

	printf("GS1900-8: 8-port internal RTL8218B ready, MAC %pM\n", mac);
	return 0;
}
