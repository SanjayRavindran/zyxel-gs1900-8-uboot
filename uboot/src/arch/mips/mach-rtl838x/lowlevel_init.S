/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * Cold-boot lowlevel_init for HPE 1920-24G-PoE+ 370W (JG926A / RTL8382M).
 * Enables the 64 KiB on-chip SRAM at 0x9f000000/0xbf000000 on both SRAM
 * controllers (verified from BootWare mtd0 @ 0xbfc00590..0xbfc005b8), copies
 * rtl838x_ddr_pll_init() (4 KiB, strictly PIC/inlined) into uncached SRAM
 * at 0xbf000000 so PLL switching never fetches over SPI-NOR XIP, sets a
 * temporary SRAM stack, and executes it from SRAM.
 */
#include <asm/asm.h>
#include <asm/regdef.h>

	.set noreorder

LEAF(lowlevel_init)
	move	s0, ra

	/* Enable 64 KiB internal SRAM on BOTH controllers (BootWare 0xbfc00590..0xbfc005b8) */
	li	t0, 0xb8001300
	li	t1, 0x1f000001
	sw	t1, 0(t0)
	li	t2, 0x0000000a
	sw	t2, 4(t0)
	li	t0, 0xb8004000
	sw	t1, 0(t0)
	sw	t2, 4(t0)

	/* Copy 4 KiB starting at rtl838x_ddr_pll_init into uncached SRAM (0xbf000000) */
	la	t0, rtl838x_ddr_pll_init
	li	t1, 0xbf000000
	li	t2, 0x2000
	addu	t3, t1, t2
1:
	lw	t4, 0(t0)
	addiu	t0, t0, 4
	sw	t4, 0(t1)
	addiu	t1, t1, 4
	bne	t1, t3, 1b
	 nop
	sync

	/* Temporary stack in uncached SRAM (top of 64 KiB minus 256 B) */
	li	sp, 0xbf00ff00

	/* Run PLL/UART/DDR3 init from uncached SRAM, matching BootWare Stage 1 */
	li	t9, 0xbf000000
	jalr	t9
	 nop

	move	ra, s0
	jr	ra
	 nop
	END(lowlevel_init)
