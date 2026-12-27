// SPDX-License-Identifier: GPL-2.0+
/*
 * RTL838x CPU helpers.
 */
#include <command.h>
#include <cpu_func.h>
#include <asm/io.h>
#include <asm/addrspace.h>

#ifdef CONFIG_TARGET_ZYXEL_GS1900_8

/* Realtek Otto watchdog (0xb8003150 + 0x8): enable + shortest timeout + SoC reset mode (0) */
#define RTL838X_OTTO_WDT_CTRL	0xb8003158
#define OTTO_WDT_CTRL_ENABLE	0x80000000U

void _machine_restart(void)
{
	writel(OTTO_WDT_CTRL_ENABLE, (void *)RTL838X_OTTO_WDT_CTRL);
	for (;;)
		;
}

#else

#define RTL838X_PINMUX_WDT		0xbb00a000
#define RTL838X_PINMUX_WDT_HEARTBEAT	0x00008000

void _machine_restart(void)
{
	volatile unsigned int *r = (volatile unsigned int *)RTL838X_PINMUX_WDT;

	*r = *r & ~RTL838X_PINMUX_WDT_HEARTBEAT;
	for (;;)
		;
}

#endif
