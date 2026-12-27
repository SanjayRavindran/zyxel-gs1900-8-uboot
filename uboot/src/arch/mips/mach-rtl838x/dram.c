// SPDX-License-Identifier: GPL-2.0+
/*
 * RTL838x: DRAM is initialised by H3C BootWare (verified: 128 MiB DDR3-600, 8 bit).
 * Report the fixed size. Limit it so we never relocate over BootWare's own images
 * (Extend @0x86a00000, Basic @0x87600000, stack @0x875ff400) in case we want to return to it.
 */
#include <config.h>
#include <init.h>
#include <asm/global_data.h>
#include <linux/sizes.h>

DECLARE_GLOBAL_DATA_PTR;

int dram_init(void)
{
	gd->ram_size = CFG_SYS_RAM_USABLE_SIZE;
	return 0;
}
