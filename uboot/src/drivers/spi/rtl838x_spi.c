// SPDX-License-Identifier: GPL-2.0+
/*
 * Realtek RTL838x/RTL839x (Otto) SPI-NOR controller driver.
 * Register layout verified from Linux drivers/spi/spi-realtek-rtl.c
 * and live RTL8380M/RTL8382M MMIO inspection.
 */
#include <dm.h>
#include <errno.h>
#include <spi.h>
#include <asm/io.h>
#include <linux/bitops.h>

#define RTL_SPI_SFCR		0x00
#define RTL_SPI_SFCR_CLK_DIV_SHIFT 29
#define RTL_SPI_SFCR_CLK_DIV_MASK  (0x7U << RTL_SPI_SFCR_CLK_DIV_SHIFT)
#define RTL_SPI_SFCR_RBO	BIT(28)
#define RTL_SPI_SFCR_WBO	BIT(27)

#define RTL_SPI_SFCSR		0x08
#define RTL_SPI_SFCSR_CSB0	BIT(31)
#define RTL_SPI_SFCSR_CSB1	BIT(30)
#define RTL_SPI_SFCSR_LEN_MASK	(0x3U << 28)
#define RTL_SPI_SFCSR_LEN1	(0x0U << 28)
#define RTL_SPI_SFCSR_LEN4	(0x3U << 28)
#define RTL_SPI_SFCSR_RDY	BIT(27)
#define RTL_SPI_SFCSR_CS	BIT(24)

#define RTL_SPI_SFDR		0x0c

#define RTL_SPI_LXB_HZ		200000000U
#define RTL_SPI_MAX_HZ		50000000U
#define RTL_SPI_TIMEOUT_ITERS	1000000

struct rtl838x_spi_priv {
	void __iomem *base;
	uint speed_hz;
};

static inline int rtl838x_spi_wait_ready(struct rtl838x_spi_priv *priv)
{
	int i;

	for (i = 0; i < RTL_SPI_TIMEOUT_ITERS; i++) {
		if (readl(priv->base + RTL_SPI_SFCSR) & RTL_SPI_SFCSR_RDY)
			return 0;
	}

	return -ETIMEDOUT;
}

static inline void rtl838x_spi_set_size(struct rtl838x_spi_priv *priv, int size)
{
	u32 val = readl(priv->base + RTL_SPI_SFCSR);

	val &= ~RTL_SPI_SFCSR_LEN_MASK;
	if (size == 4)
		val |= RTL_SPI_SFCSR_LEN4;
	else
		val |= RTL_SPI_SFCSR_LEN1;
	writel(val, priv->base + RTL_SPI_SFCSR);
}

static int rtl838x_spi_cs_info(struct udevice *bus, uint cs,
			       struct spi_cs_info *info)
{
	if (cs != 0)
		return -EINVAL;

	return 0;
}

static int rtl838x_spi_set_speed(struct udevice *bus, uint speed)
{
	struct rtl838x_spi_priv *priv = dev_get_priv(bus);
	u32 div, val;

	if (!speed || speed > RTL_SPI_MAX_HZ)
		speed = RTL_SPI_MAX_HZ;

	/* SPI_CLK = LXB (200 MHz) / (2 * (div + 1)), clamp div to [1..7] */
	div = (RTL_SPI_LXB_HZ / (2 * speed));
	if (div > 0)
		div -= 1;
	if (div < 1)
		div = 1;
	if (div > 7)
		div = 7;

	rtl838x_spi_wait_ready(priv);
	val = readl(priv->base + RTL_SPI_SFCR);
	val &= ~RTL_SPI_SFCR_CLK_DIV_MASK;
	val |= (div << RTL_SPI_SFCR_CLK_DIV_SHIFT) | RTL_SPI_SFCR_RBO | RTL_SPI_SFCR_WBO;
	writel(val, priv->base + RTL_SPI_SFCR);
	priv->speed_hz = RTL_SPI_LXB_HZ / (2 * (div + 1));

	return 0;
}

static int rtl838x_spi_set_mode(struct udevice *bus, uint mode)
{
	return 0;
}

static int rtl838x_spi_xfer(struct udevice *dev, unsigned int bitlen,
			    const void *dout, void *din, unsigned long flags)
{
	struct udevice *bus = dev->parent;
	struct rtl838x_spi_priv *priv = dev_get_priv(bus);
	const u8 *tx = dout;
	u8 *rx = din;
	unsigned int len;
	u32 val;
	int ret;

	if (bitlen % 8)
		return -EINVAL;

	len = bitlen / 8;

	if (flags & SPI_XFER_BEGIN) {
		ret = rtl838x_spi_wait_ready(priv);
		if (ret)
			return ret;
		val = readl(priv->base + RTL_SPI_SFCSR);
		val &= ~RTL_SPI_SFCSR_CSB0;
		writel(val, priv->base + RTL_SPI_SFCSR);
	}

	if (tx) {
		if (len >= 4) {
			ret = rtl838x_spi_wait_ready(priv);
			if (ret)
				goto out;
			rtl838x_spi_set_size(priv, 4);
			if (!((uintptr_t)tx & 3)) {
				const u32 *tx32 = (const u32 *)tx;

				while (len >= 4) {
					ret = rtl838x_spi_wait_ready(priv);
					if (ret)
						goto out;
					writel(*tx32++, priv->base + RTL_SPI_SFDR);
					len -= 4;
				}
				tx = (const u8 *)tx32;
			} else {
				while (len >= 4) {
					ret = rtl838x_spi_wait_ready(priv);
					if (ret)
						goto out;
					val = ((u32)tx[0] << 24) | ((u32)tx[1] << 16) |
					      ((u32)tx[2] << 8) | (u32)tx[3];
					writel(val, priv->base + RTL_SPI_SFDR);
					tx += 4;
					len -= 4;
				}
			}
		}
		if (len) {
			ret = rtl838x_spi_wait_ready(priv);
			if (ret)
				goto out;
			rtl838x_spi_set_size(priv, 1);
			while (len) {
				ret = rtl838x_spi_wait_ready(priv);
				if (ret)
					goto out;
				writel((u32)*tx++ << 24, priv->base + RTL_SPI_SFDR);
				len--;
			}
		}
	} else if (rx) {
		if (len >= 4) {
			ret = rtl838x_spi_wait_ready(priv);
			if (ret)
				goto out;
			rtl838x_spi_set_size(priv, 4);
			if (!((uintptr_t)rx & 3)) {
				u32 *rx32 = (u32 *)rx;

				while (len >= 4) {
					ret = rtl838x_spi_wait_ready(priv);
					if (ret)
						goto out;
					*rx32++ = readl(priv->base + RTL_SPI_SFDR);
					len -= 4;
				}
				rx = (u8 *)rx32;
			} else {
				while (len >= 4) {
					ret = rtl838x_spi_wait_ready(priv);
					if (ret)
						goto out;
					val = readl(priv->base + RTL_SPI_SFDR);
					rx[0] = (val >> 24) & 0xff;
					rx[1] = (val >> 16) & 0xff;
					rx[2] = (val >> 8) & 0xff;
					rx[3] = val & 0xff;
					rx += 4;
					len -= 4;
				}
			}
		}
		if (len) {
			ret = rtl838x_spi_wait_ready(priv);
			if (ret)
				goto out;
			rtl838x_spi_set_size(priv, 1);
			while (len) {
				ret = rtl838x_spi_wait_ready(priv);
				if (ret)
					goto out;
				*rx++ = (readl(priv->base + RTL_SPI_SFDR) >> 24) & 0xff;
				len--;
			}
		}
	}

	ret = 0;
out:
	if (flags & SPI_XFER_END) {
		rtl838x_spi_wait_ready(priv);
		val = readl(priv->base + RTL_SPI_SFCSR);
		val |= RTL_SPI_SFCSR_CSB0;
		writel(val, priv->base + RTL_SPI_SFCSR);
	}

	return ret;
}

static int rtl838x_spi_probe(struct udevice *bus)
{
	struct rtl838x_spi_priv *priv = dev_get_priv(bus);
	fdt_addr_t addr;
	u32 val;

	addr = dev_read_addr(bus);
	if (addr == FDT_ADDR_T_NONE)
		return -EINVAL;

	priv->base = map_physmem(addr, 0x100, MAP_NOCACHE);

	rtl838x_spi_wait_ready(priv);
	/* 50 MHz SPI clock (div=1) + big-endian read/write byte ordering */
	val = readl(priv->base + RTL_SPI_SFCR);
	val &= ~RTL_SPI_SFCR_CLK_DIV_MASK;
	val |= (1U << RTL_SPI_SFCR_CLK_DIV_SHIFT) | RTL_SPI_SFCR_RBO | RTL_SPI_SFCR_WBO;
	writel(val, priv->base + RTL_SPI_SFCR);
	priv->speed_hz = RTL_SPI_MAX_HZ;

	/* De-assert CS0/CS1 and select CS0 */
	val = readl(priv->base + RTL_SPI_SFCSR);
	val |= RTL_SPI_SFCSR_CSB0 | RTL_SPI_SFCSR_CSB1;
	val &= ~RTL_SPI_SFCSR_CS;
	writel(val, priv->base + RTL_SPI_SFCSR);

	return 0;
}

static const struct dm_spi_ops rtl838x_spi_ops = {
	.xfer		= rtl838x_spi_xfer,
	.set_speed	= rtl838x_spi_set_speed,
	.set_mode	= rtl838x_spi_set_mode,
	.cs_info	= rtl838x_spi_cs_info,
};

static const struct udevice_id rtl838x_spi_ids[] = {
	{ .compatible = "realtek,rtl8380-spi" },
	{ .compatible = "realtek,rtl8382-spi" },
	{}
};

U_BOOT_DRIVER(rtl838x_spi) = {
	.name		= "rtl838x_spi",
	.id		= UCLASS_SPI,
	.of_match	= rtl838x_spi_ids,
	.ops		= &rtl838x_spi_ops,
	.priv_auto	= sizeof(struct rtl838x_spi_priv),
	.probe		= rtl838x_spi_probe,
};
