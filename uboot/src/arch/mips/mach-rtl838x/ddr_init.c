// SPDX-License-Identifier: GPL-2.0+
/*
 * Cold-boot PLL, early UART0, watchdog keepalive, and DRAM initialization
 * for Realtek RTL838x:
 *   - HPE 1920-24G-PoE+ 370W (JG926A / RTL8382M, 128 MiB 8-bit DDR3)
 *   - Zyxel GS1900-8 A1      (RTL8380M, 128 MiB 8-bit DDR2 NT5TU128M8GE-AC)
 */
#include <linux/types.h>

#define MMIO32(addr)		(*(volatile u32 *)(addr))

static __always_inline void rtl_delay(u32 loops)
{
	volatile u32 i = loops;

	while (i--)
		__asm__ __volatile__("" ::: "memory");
}

static __always_inline void dmcr_write(u32 val)
{
	MMIO32(0xb800101c) = val;
	while ((s32)MMIO32(0xb800101c) < 0)
		;
}

static __always_inline void rtl_init_watchdog_keepalive(void)
{
	MMIO32(0xbb000058) = 0x00000003;
	MMIO32(0xbb00a000) |= 0x00008000;
#ifndef CONFIG_TARGET_ZYXEL_GS1900_8
	MMIO32(0xbb00a00c) = (MMIO32(0xbb00a00c) & 0xfffffff0) | 0x00000008;
#endif
}

static __always_inline void rtl_init_plls(void)
{
	MMIO32(0xbb000fc0) &= ~0x00001000;
	MMIO32(0xbb000fc0) &= ~0x00000001;
	MMIO32(0xbb000fcc) = (MMIO32(0xbb000fcc) & 0xff7fffff) | 0x00800000;
	MMIO32(0xbb000fc4) = (MMIO32(0xbb000fc4) & 0xfff00000) | 0x00000748;
	MMIO32(0xbb000fc8) = (MMIO32(0xbb000fc8) & 0xe3ffffff) | 0x0c000000;
	MMIO32(0xbb000fc0) |= 0x00000001;
	while (!(MMIO32(0xbb000fc0) & 0x00000100))
		;
	MMIO32(0xbb000fc0) |= 0x00001000;

	MMIO32(0xbb000fc0) &= ~0x00000004;
	MMIO32(0xbb000fe4) = (MMIO32(0xbb000fe4) & 0xff7fffff);
	MMIO32(0xbb000fdc) = (MMIO32(0xbb000fdc) & 0xfff00000) | 0x0000414c;
	MMIO32(0xbb000fe0) = (MMIO32(0xbb000fe0) & 0xe3ffffff) | 0x04000000;
	MMIO32(0xbb000fc0) |= 0x00000004;
	while (!(MMIO32(0xbb000fc0) & 0x00000400))
		;
}

static __always_inline void rtl_ddr3_latch_phy(void)
{
	volatile u32 dummy;
	u32 val, i;

	val = MMIO32(0xb800101c);
	MMIO32(0xb800101c) = val;
	for (i = 0; i < 10; i++)
		dummy = MMIO32(0xb8001000);
	while ((s32)MMIO32(0xb800101c) < 0)
		;

	val = MMIO32(0xb8001500) & ~0x00000010;
	MMIO32(0xb8001500) = val;
	for (i = 0; i < 10; i++)
		dummy = MMIO32(0xb8001000);
	MMIO32(0xb8001500) = val | 0x00000010;
	(void)dummy;
}

#ifdef CONFIG_TARGET_ZYXEL_GS1900_8

#define GS1900_DDR2_PROVEN_TAP	0x101e0f00U

static __always_inline void rtl_init_uart0_115200(void)
{
	MMIO32(0xb8002004) = 0x00000000;
	MMIO32(0xb800200c) = 0x83000000;
	MMIO32(0xb8002000) = 0x6c000000;
	MMIO32(0xb8002004) = 0x00000000;
	MMIO32(0xb800200c) = 0x03000000;
	MMIO32(0xb8002010) = 0x03000000;
	MMIO32(0xb8002008) = 0xc1000000;
	MMIO32(0xb8002010) = 0x43000000;
}

static __always_inline void sram_putc(u8 c)
{
	while (!(MMIO32(0xb8002014) & 0x20000000))
		;
	MMIO32(0xb8002000) = ((u32)c) << 24;
}

static __always_inline void sram_puthex(u32 v)
{
	s32 shift;

	for (shift = 28; shift >= 0; shift -= 4) {
		u32 d = (v >> shift) & 0xf;

		sram_putc((d < 10) ? (u8)('0' + d) : (u8)('a' + d - 10));
	}
}

static __always_inline void rtl_ddr2_zq_cal(void)
{
	u32 i = 0x10000, zq_sts;

	MMIO32(0xb800101c) = (MMIO32(0xb800101c) & 0xfeefffff) | 0x01000000;
	MMIO32(0xb8003a00) |= 0x00000003;
	MMIO32(0xb8001094) = 0x8000107c;
	while ((s32)MMIO32(0xb8001094) < 0 && --i)
		;
	MMIO32(0xb800101c) &= 0xfeffffff;

	zq_sts = (MMIO32(0xb8001098) & 0x3fffffff) >> 29;
	sram_putc('Z');
	sram_puthex(zq_sts);
	sram_putc(' ');

	if (zq_sts != 0) {
		MMIO32(0xb8003a00) = 0x00000003;
		for (i = 0; i < 8; i++)
			MMIO32(0xb8003a04 + i * 4) = 0x0032d256;
		for (i = 0; i < 6; i++)
			MMIO32(0xb8003a24 + i * 4) = 0x0000025b;
	}
}

static __always_inline u32 ddr2_eye_test(void)
{
	u32 i;

	for (i = 0; i < 16; i++) {
		MMIO32(0xa0000000 + i * 4) = (i * 0x12345679U) ^ 0xa5a55a5aU;
		MMIO32(0xa0001000 + i * 4) = ~(i * 0x12345679U);
	}
	__asm__ __volatile__("sync" ::: "memory");
	for (i = 0; i < 16; i++) {
		if (MMIO32(0xa0000000 + i * 4) != ((i * 0x12345679U) ^ 0xa5a55a5aU))
			return 0;
		if (MMIO32(0xa0001000 + i * 4) != ~(i * 0x12345679U))
			return 0;
	}
	for (i = 0; i < 16; i++) {
		MMIO32(0xa0000000 + i * 4) = (i & 1) ? 0xaa55cc33U : 0x55aa33ccU;
		MMIO32(0xa0001000 + i * 4) = (i & 1) ? 0x55aa33ccU : 0xaa55cc33U;
	}
	__asm__ __volatile__("sync" ::: "memory");
	for (i = 0; i < 16; i++) {
		if (MMIO32(0xa0000000 + i * 4) != ((i & 1) ? 0xaa55cc33U : 0x55aa33ccU))
			return 0;
		if (MMIO32(0xa0001000 + i * 4) != ((i & 1) ? 0x55aa33ccU : 0xaa55cc33U))
			return 0;
	}
	return 1;
}

static __always_inline u32 ddr2_bank_alias_check(void)
{
	MMIO32(0xa0000000) = 0x1111aaaaU;
	MMIO32(0xa2000000) = 0x2222bbbbU;
	MMIO32(0xa4000000) = 0x3333ccccU;
	MMIO32(0xa6000000) = 0x4444ddddU;
	MMIO32(0xa7fff000) = 0x5555eeeeU;
	__asm__ __volatile__("sync" ::: "memory");

	return MMIO32(0xa0000000) == 0x1111aaaaU &&
	       MMIO32(0xa2000000) == 0x2222bbbbU &&
	       MMIO32(0xa4000000) == 0x3333ccccU &&
	       MMIO32(0xa6000000) == 0x4444ddddU &&
	       MMIO32(0xa7fff000) == 0x5555eeeeU;
}

static __always_inline void rtl_ddr2_apply_taps(u32 tap_dq)
{
	u32 i;

	for (i = 0; i < 8; i++)
		MMIO32(0xb8001510 + i * 4) = tap_dq;
	for (i = 8; i < 16; i++)
		MMIO32(0xb8001510 + i * 4) = 0x1e000000;
	for (i = 16; i < 24; i++)
		MMIO32(0xb8001510 + i * 4) = tap_dq;
	for (i = 24; i < 32; i++)
		MMIO32(0xb8001510 + i * 4) = 0x00000000;
	MMIO32(0xb8001590) = 0x00000000;

	rtl_ddr3_latch_phy();
	MMIO32(0xb8001500) &= ~0x00000010;
	MMIO32(0xb8001500) |= 0x00000010;
	MMIO32(0xb8001004) = 0x20320000;
	rtl_delay(0x80000);
}

static __always_inline void rtl_ddr2_mrs(u32 emr1, u32 mr)
{
	dmcr_write(emr1 | 1U);
	dmcr_write(emr1);
	dmcr_write(mr | 0x100U);
	rtl_delay(0x2000);
	dmcr_write(mr);
	dmcr_write(emr1);
	dmcr_write(0x00120000);
	dmcr_write(0x00130000);
	MMIO32(0xb8001500) = (MMIO32(0xb8001500) & ~0x00000010) | 0x00000010;
}

static __always_inline void rtl_init_ddr2(void)
{
	u32 i, attempt;

	MMIO32(0xb8001000) &= 0xff3fffff;
	MMIO32(0xb8001500) = 0x80000010;
	MMIO32(0xb8001504) = 0x0000007f;
	MMIO32(0xb8001508) = 0x00000000;
	MMIO32(0xb8003600) &= 0xbfffffff;

	while (!(MMIO32(0xbb000fc0) & 0x00002000))
		MMIO32(0xbb000fc0) |= 0x00002000;
	rtl_delay(0x10000);

	MMIO32(0xb8001004) = 0x20320000;
	MMIO32(0xb8001008) = 0x44333830;
	MMIO32(0xb800100c) = 0x0505030f;
	MMIO32(0xb8001010) = 0x0630d000;

	rtl_ddr2_zq_cal();
	MMIO32(0xb8001000) |= 0x000001e0;

	MMIO32(0xb8001050) = 0x80000000;
	do {
		MMIO32(0xb8001060) = 0xab400000;
	} while (MMIO32(0xb8001060) != 0xab400000);
	rtl_delay(0x10000);

	/* Fast path: apply proven calibrated BL4 tap 0x101e0f00 and verify */
	rtl_ddr2_mrs(0x00110040U, 0x00100852U);
	rtl_ddr2_apply_taps(GS1900_DDR2_PROVEN_TAP);
	if (ddr2_eye_test() && ddr2_bank_alias_check()) {
		sram_putc('F');
		sram_putc(' ');
		sram_puthex(GS1900_DDR2_PROVEN_TAP);
		sram_putc(' ');
		sram_putc('O');
		sram_putc('\r');
		sram_putc('\n');
		return;
	}

	/* Fallback: full 2D (wr, rd) eye sweep across BL4/150, BL8/150, BL4/75 */
	for (attempt = 0; attempt < 3; attempt++) {
		u32 bl = (attempt == 1) ? 0x3U : 0x2U;
		u32 emr1 = (attempt == 2) ? 0x00110004U : 0x00110040U;
		u16 pass_mask[16];
		u32 wi, ri;
		u32 best_wr_start = 0, best_wr_len = 0, cur_wr_start = 0, cur_wr_len = 0;
		u32 best_single_wi = 0, best_single_len = 0, best_single_start = 0;

		rtl_ddr2_mrs(emr1, 0x00100850U | bl);
		for (wi = 0; wi < 16; wi++) {
			u32 wr = wi * 2, max_run = 0, max_start = 0, cur_run = 0, cur_start = 0;
			u16 row_mask = 0;

			for (ri = 0; ri < 16; ri++) {
				u32 tap = (wr << 24) | ((ri * 2) << 8);

				for (i = 0; i < 32; i++)
					MMIO32(0xb8001510 + i * 4) = tap;
				rtl_ddr3_latch_phy();
				if (ddr2_eye_test()) {
					row_mask |= (u16)(1U << ri);
					if (cur_run == 0)
						cur_start = ri;
					if (++cur_run > max_run) {
						max_run = cur_run;
						max_start = cur_start;
					}
				} else {
					cur_run = 0;
				}
			}
			pass_mask[wi] = row_mask;
			if (max_run > best_single_len) {
				best_single_len = max_run;
				best_single_wi = wi;
				best_single_start = max_start;
			}
			if (max_run >= 4) {
				if (cur_wr_len == 0)
					cur_wr_start = wi;
				if (++cur_wr_len > best_wr_len) {
					best_wr_len = cur_wr_len;
					best_wr_start = cur_wr_start;
				}
			} else {
				cur_wr_len = 0;
			}
		}

		if (best_wr_len > 0 || best_single_len > 0) {
			u32 sel_wi = best_wr_len ? best_wr_start + (best_wr_len >> 1) : best_single_wi;
			u32 sel_start = best_single_start, sel_len = best_single_len;
			u32 wr_c, rd_min, rd_max, tap_dq, ok;

			if (best_wr_len > 0) {
				u32 cur_s = 0, cur_l = 0;

				sel_len = 0;
				for (ri = 0; ri < 16; ri++) {
					if (pass_mask[sel_wi] & (1U << ri)) {
						if (cur_l == 0)
							cur_s = ri;
						if (++cur_l > sel_len) {
							sel_len = cur_l;
							sel_start = cur_s;
						}
					} else {
						cur_l = 0;
					}
				}
			}
			wr_c = sel_wi * 2;
			rd_min = sel_start * 2;
			rd_max = (sel_start + sel_len - 1) * 2;
			tap_dq = (wr_c << 24) | (rd_max << 16) | (((rd_min + rd_max) >> 1) << 8) | rd_min;
			rtl_ddr2_apply_taps(tap_dq);
			ok = ddr2_bank_alias_check();
			sram_putc('B');
			sram_putc((u8)('0' + bl));
			sram_putc(' ');
			sram_putc('T');
			sram_puthex(tap_dq);
			sram_putc(' ');
			sram_putc(ok ? 'O' : 'F');
			sram_putc('\r');
			sram_putc('\n');
			if (ok)
				break;
		} else {
			sram_putc('B');
			sram_putc((u8)('0' + bl));
			sram_putc('N');
			sram_putc('\r');
			sram_putc('\n');
		}
	}
}

void __attribute__((__noinline__, optimize("O2"))) rtl838x_ddr_pll_init(void)
{
	rtl_init_watchdog_keepalive();
	rtl_init_plls();
	rtl_init_uart0_115200();
	sram_putc('G');
	sram_putc('S');
	sram_putc('\r');
	sram_putc('\n');
	sram_putc('I');
	sram_puthex(MMIO32(0xbb0000d4));
	sram_putc(' ');
	sram_putc('M');
	sram_puthex(MMIO32(0xb8001000));
	sram_putc(' ');
	sram_putc('S');
	sram_puthex(MMIO32(0xb80010fc));
	sram_putc(' ');
	rtl_init_ddr2();
}

#else /* CONFIG_TARGET_HPE_JG926A */

static __always_inline void rtl_init_uart0_38400(void)
{
	MMIO32(0xb8002004) = 0x00000000;
	MMIO32(0xb800200c) = 0x83000000;
	MMIO32(0xb8002000) = 0x45000000;
	MMIO32(0xb8002004) = 0x01000000;
	MMIO32(0xb800200c) = 0x03000000;
	MMIO32(0xb8002010) = 0x03000000;
	MMIO32(0xb8002008) = 0xc1000000;
	MMIO32(0xb8002010) = 0x43000000;
}

static __always_inline void rtl_init_ddr3(void)
{
	u32 i = 0x10000;

	MMIO32(0xb8001000) &= 0xff3fffff;
	MMIO32(0xb8001500) = 0x80000010;
	MMIO32(0xb8001504) = 0x0000007f;
	MMIO32(0xb8001508) = 0x00000000;
	MMIO32(0xb8003600) &= 0xbfffffff;
	while (!(MMIO32(0xbb000fc0) & 0x00002000))
		MMIO32(0xbb000fc0) |= 0x00002000;
	rtl_delay(0x10000);
	MMIO32(0xb8001004) = 0x20320000;
	MMIO32(0xb8001000) |= 0x000001e0;
	MMIO32(0xb8001008) = 0x54433830;
	MMIO32(0xb800100c) = 0x0404030f;
	MMIO32(0xb8001010) = 0x0630d000;
	MMIO32(0xb800101c) = (MMIO32(0xb800101c) & 0xfeefffff) | 0x01000000;
	MMIO32(0xb8003a00) |= 0x0000000b;
	MMIO32(0xb8001094) = 0x8000107c;
	while ((s32)MMIO32(0xb8001094) < 0 && --i)
		;
	MMIO32(0xb800101c) &= 0xfeffffff;
	MMIO32(0xb8001000) |= 0x000001e0;
	MMIO32(0xb8001050) = 0x80000000;
	do {
		MMIO32(0xb8001060) = 0xab400000;
	} while (MMIO32(0xb8001060) != 0xab400000);
	rtl_delay(0x10000);
	for (i = 0; i < 8; i++)
		MMIO32(0xb8001510 + i * 4) = 0x0a1e0f00;
	for (i = 8; i < 16; i++)
		MMIO32(0xb8001510 + i * 4) = 0x1e000000;
	for (i = 16; i < 24; i++)
		MMIO32(0xb8001510 + i * 4) = 0x001e0f00;
	for (i = 24; i < 32; i++)
		MMIO32(0xb8001510 + i * 4) = 0x00000000;
	MMIO32(0xb8001590) = 0x00000000;
	rtl_ddr3_latch_phy();
	dmcr_write(0x00110043);
	dmcr_write(0x00110042);
	dmcr_write(0x00101320);
	rtl_delay(0x800);
	dmcr_write(0x00110042);
	dmcr_write(0x00120400);
	dmcr_write(0x00130000);
	MMIO32(0xb8001500) = (MMIO32(0xb8001500) & ~0x00000010) | 0x00000010;
	MMIO32(0xb8001500) &= ~0x00000010;
	MMIO32(0xb8001500) |= 0x00000010;
	MMIO32(0xb8001004) = 0x20320000;
	MMIO32(0xb8001000) |= 0x000001e0;
	rtl_delay(0x80000);
}

void __attribute__((__noinline__, optimize("O2"))) rtl838x_ddr_pll_init(void)
{
	rtl_init_watchdog_keepalive();
	rtl_init_plls();
	rtl_init_uart0_38400();
	rtl_init_ddr3();
}

#endif
