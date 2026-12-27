// SPDX-License-Identifier: GPL-2.0+
/*
 * Realtek RTL838x (Otto) CPU-port DMA Ethernet driver for U-Boot.
 * Reuses switch/PHY initialization performed by BootWare (or OpenWrt).
 * Register layout verified from Linux drivers/net/ethernet/rtl838x_eth.c
 * and live JG926A (RTL8382M) MMIO inspection.
 */
#include <cpu_func.h>
#include <dm.h>
#include <errno.h>
#include <malloc.h>
#include <net.h>
#include <asm/addrspace.h>
#include <asm/io.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/string.h>

#define RTL838X_SW_BASE			0xbb000000UL
#define RTL838X_CPU_PORT		28

#define RTL838X_RST_GLB_CTRL_0		0x003c
#define RTL838X_INT_RW_CTRL		0x0058
#define RTL838X_MAC_ALE			0x6b04
#define RTL838X_DMA_RX_BASE		0x9f00
#define RTL838X_DMA_TX_BASE		0x9f40
#define RTL838X_DMA_IF_INTR_MSK		0x9f50
#define RTL838X_DMA_IF_INTR_STS		0x9f54
#define RTL838X_DMA_IF_CTRL		0x9f58
#define RTL838X_MAC_FORCE_MODE_CTRL	0xa104
#define RTL838X_MAC2			0xa320
#define RTL838X_MAC			0xa9ec
#define RTL838X_DMA_IF_RX_RING_SIZE	0xb7e4
#define RTL838X_DMA_IF_RX_RING_CNTR	0xb7e8
#define RTL838X_MAC_PORT_CTRL(p)	(0xd560 + ((p) << 7))

#define RTL838X_TX_DO			BIT(1)
#define RTL838X_RX_EN			BIT(2)
#define RTL838X_TX_EN			BIT(3)
#define RTL838X_RX_TRUNCATE_EN		BIT(4)
#define RTL838X_TX_PAD_EN		BIT(5)
#define RTL838X_WRAP			BIT(1)

#define RTL_RXRINGS			8
#define RTL_RXLEN			32
#define RTL_TXRINGS			2
#define RTL_TXLEN			16
#define RTL_BUF_SIZE			1600
#define RTL_DEFAULT_MTU			1536
#define RTL_ETH_ZLEN			60

struct rtl_p_hdr {
	u32 buf;
	u16 reserved;
	u16 size;
	u16 offset;
	u16 len;
	u16 cpu_tag[10];
} __packed;

struct rtl_ring_b {
	u32 rx_r[RTL_RXRINGS][RTL_RXLEN];
	u32 tx_r[RTL_TXRINGS][RTL_TXLEN];
	struct rtl_p_hdr rx_hdr[RTL_RXRINGS][RTL_RXLEN];
	struct rtl_p_hdr tx_hdr[RTL_TXRINGS][RTL_TXLEN];
	u8 rx_space[RTL_RXRINGS * RTL_RXLEN * RTL_BUF_SIZE] __aligned(ARCH_DMA_MINALIGN);
	u8 tx_space[RTL_TXRINGS * RTL_TXLEN * RTL_BUF_SIZE] __aligned(ARCH_DMA_MINALIGN);
};

struct rtl838x_eth_priv {
	struct rtl_ring_b *ring_alloc;
	struct rtl_ring_b *ring; /* KSEG1 uncached alias */
	u32 c_rx[RTL_RXRINGS];
	u32 c_tx;
	int last_rx_ring;
	int last_rx_idx;
};

static inline u32 sw_r32(u32 reg)
{
	return readl((void *)(RTL838X_SW_BASE + reg));
}

static inline void sw_w32(u32 val, u32 reg)
{
	writel(val, (void *)(RTL838X_SW_BASE + reg));
}

static inline void sw_w32_mask(u32 clear, u32 set, u32 reg)
{
	sw_w32((sw_r32(reg) & ~clear) | set, reg);
}

static inline bool rtl838x_mac_is_unset(u32 hi, u32 lo)
{
	hi &= 0xffff;
	return (hi == 0 && lo == 0) || (hi == 0x00e0 && lo == 0x4c000000);
}

static int rtl838x_eth_read_rom_hwaddr(struct udevice *dev)
{
	struct eth_pdata *pdata = dev_get_plat(dev);
	u32 hi, lo;
	u8 mac[6];

	hi = sw_r32(RTL838X_MAC2);
	lo = sw_r32(RTL838X_MAC2 + 4);
	if (rtl838x_mac_is_unset(hi, lo)) {
		hi = sw_r32(RTL838X_MAC_ALE);
		lo = sw_r32(RTL838X_MAC_ALE + 4);
	}
	if (rtl838x_mac_is_unset(hi, lo))
		return -ENODATA;
	mac[0] = (hi >> 8) & 0xff;
	mac[1] = hi & 0xff;
	mac[2] = (lo >> 24) & 0xff;
	mac[3] = (lo >> 16) & 0xff;
	mac[4] = (lo >> 8) & 0xff;
	mac[5] = lo & 0xff;

	if (is_valid_ethaddr(mac)) {
		memcpy(pdata->enetaddr, mac, 6);
		return 0;
	}
	return -ENODATA;
}

static int rtl838x_eth_write_hwaddr(struct udevice *dev)
{
	struct eth_pdata *pdata = dev_get_plat(dev);
	const u8 *m = pdata->enetaddr;
	u32 hi = ((u32)m[0] << 8) | m[1];
	u32 lo = ((u32)m[2] << 24) | ((u32)m[3] << 16) | ((u32)m[4] << 8) | m[5];

	sw_w32(hi, RTL838X_MAC);
	sw_w32(lo, RTL838X_MAC + 4);
	sw_w32(hi, RTL838X_MAC_ALE);
	sw_w32(lo, RTL838X_MAC_ALE + 4);
	sw_w32(hi, RTL838X_MAC2);
	sw_w32(lo, RTL838X_MAC2 + 4);
	return 0;
}

static void rtl838x_init_rings(struct rtl838x_eth_priv *priv)
{
	struct rtl_ring_b *r = priv->ring;
	int i, j;

	for (i = 0; i < RTL_RXRINGS; i++) {
		for (j = 0; j < RTL_RXLEN; j++) {
			struct rtl_p_hdr *h = &r->rx_hdr[i][j];
			u8 *buf = &r->rx_space[(i * RTL_RXLEN + j) * RTL_BUF_SIZE];

			memset(h, 0, sizeof(*h));
			h->buf = (u32)CKSEG1ADDR(buf);
			h->size = RTL_BUF_SIZE;
			r->rx_r[i][j] = (u32)CKSEG1ADDR(h) | 1 |
					(j == (RTL_RXLEN - 1) ? RTL838X_WRAP : 0);
		}
		priv->c_rx[i] = 0;
		sw_w32((u32)CKSEG1ADDR(&r->rx_r[i][0]), RTL838X_DMA_RX_BASE + i * 4);
	}

	for (i = 0; i < RTL_TXRINGS; i++) {
		for (j = 0; j < RTL_TXLEN; j++) {
			struct rtl_p_hdr *h = &r->tx_hdr[i][j];
			u8 *buf = &r->tx_space[(i * RTL_TXLEN + j) * RTL_BUF_SIZE];

			memset(h, 0, sizeof(*h));
			h->buf = (u32)CKSEG1ADDR(buf);
			h->size = RTL_BUF_SIZE;
			r->tx_r[i][j] = (u32)CKSEG1ADDR(h) |
					(j == (RTL_TXLEN - 1) ? RTL838X_WRAP : 0);
		}
		sw_w32((u32)CKSEG1ADDR(&r->tx_r[i][0]), RTL838X_DMA_TX_BASE + i * 4);
	}
	priv->c_tx = 0;
	priv->last_rx_ring = -1;
	priv->last_rx_idx = -1;
}

static int rtl838x_eth_start(struct udevice *dev)
{
	struct rtl838x_eth_priv *priv = dev_get_priv(dev);
	int i;

	sw_w32(0x3, RTL838X_INT_RW_CTRL);

	sw_w32_mask(0x3, 0, RTL838X_MAC_PORT_CTRL(RTL838X_CPU_PORT));
	mdelay(2);

	sw_w32(0, RTL838X_DMA_IF_INTR_MSK);
	sw_w32(0xffffffff, RTL838X_DMA_IF_INTR_STS);

	sw_w32_mask(0, 0xc, RTL838X_RST_GLB_CTRL_0);
	for (i = 0; i < 10000; i++) {
		if (!(sw_r32(RTL838X_RST_GLB_CTRL_0) & 0xc))
			break;
		udelay(20);
	}
	mdelay(5);

	sw_w32(0xffffffff, RTL838X_DMA_IF_RX_RING_SIZE);
	rtl838x_init_rings(priv);

	sw_w32((RTL_DEFAULT_MTU << 16) | RTL838X_RX_TRUNCATE_EN |
	       RTL838X_TX_PAD_EN | RTL838X_RX_EN | RTL838X_TX_EN,
	       RTL838X_DMA_IF_CTRL);
	sw_w32(0xffffffff, RTL838X_DMA_IF_INTR_STS);

	sw_w32_mask(0, 0x3 | BIT(3), RTL838X_MAC_PORT_CTRL(RTL838X_CPU_PORT));
	sw_w32(0x6192f, RTL838X_MAC_FORCE_MODE_CTRL + RTL838X_CPU_PORT * 4);

	rtl838x_eth_write_hwaddr(dev);
	return 0;
}

static int rtl838x_eth_send(struct udevice *dev, void *packet, int length)
{
	struct rtl838x_eth_priv *priv = dev_get_priv(dev);
	struct rtl_ring_b *r = priv->ring;
	u32 idx = priv->c_tx;
	struct rtl_p_hdr *h = &r->tx_hdr[0][idx];
	int i, len;

	for (i = 0; i < 50000; i++) {
		if (!(r->tx_r[0][idx] & 1))
			break;
		udelay(1);
	}
	if (r->tx_r[0][idx] & 1)
		return -ETIMEDOUT;

	if (length > RTL_BUF_SIZE - 4)
		return -EINVAL;

	len = length < RTL_ETH_ZLEN ? RTL_ETH_ZLEN : length;
	memset((void *)CKSEG1ADDR(h->buf), 0, len + 4);
	memcpy((void *)CKSEG1ADDR(h->buf), packet, length);
	memset(h->cpu_tag, 0, sizeof(h->cpu_tag));
	h->offset = 0;
	h->reserved = 0;
	h->size = len + 4;
	h->len = len + 4;

	__asm__ __volatile__("sync" ::: "memory");

	r->tx_r[0][idx] |= 1;

	for (i = 0; i < 10; i++) {
		if ((sw_r32(RTL838X_DMA_IF_CTRL) & 0xc) == 0xc)
			break;
	}
	sw_w32_mask(0, RTL838X_TX_DO, RTL838X_DMA_IF_CTRL);

	for (i = 0; i < 100000; i++) {
		if (!(r->tx_r[0][idx] & 1))
			break;
		udelay(1);
	}
	if (r->tx_r[0][idx] & 1)
		return -ETIMEDOUT;

	priv->c_tx = (idx + 1) % RTL_TXLEN;
	return 0;
}

static int rtl838x_eth_recv(struct udevice *dev, int flags, uchar **packetp)
{
	struct rtl838x_eth_priv *priv = dev_get_priv(dev);
	struct rtl_ring_b *r = priv->ring;
	int q;

	for (q = 0; q < RTL_RXRINGS; q++) {
		u32 idx = priv->c_rx[q];
		struct rtl_p_hdr *h;
		int pkt_len;

		if (r->rx_r[q][idx] & 1)
			continue;

		h = &r->rx_hdr[q][idx];
		pkt_len = h->len;
		priv->last_rx_ring = q;
		priv->last_rx_idx = idx;

		sw_w32(0xffffffff, RTL838X_DMA_IF_RX_RING_SIZE);
		{
			u32 v = sw_r32(RTL838X_DMA_IF_RX_RING_CNTR + q * 4);

			sw_w32(v, RTL838X_DMA_IF_RX_RING_CNTR + q * 4);
		}

		__asm__ __volatile__("sync" ::: "memory");

		if (pkt_len <= 4 || pkt_len > RTL_BUF_SIZE)
			return 0;
		*packetp = (uchar *)CKSEG1ADDR(h->buf);
		return pkt_len - 4;
	}

	return -EAGAIN;
}

static int rtl838x_eth_free_pkt(struct udevice *dev, uchar *packet, int length)
{
	struct rtl838x_eth_priv *priv = dev_get_priv(dev);
	struct rtl_ring_b *r = priv->ring;
	int q = priv->last_rx_ring;
	int idx = priv->last_rx_idx;
	struct rtl_p_hdr *h;
	u8 *buf;

	if (q < 0 || idx < 0)
		return 0;

	h = &r->rx_hdr[q][idx];
	buf = &r->rx_space[(q * RTL_RXLEN + idx) * RTL_BUF_SIZE];
	memset(h, 0, sizeof(*h));
	h->buf = (u32)CKSEG1ADDR(buf);
	h->size = RTL_BUF_SIZE;

	__asm__ __volatile__("sync" ::: "memory");

	r->rx_r[q][idx] = (u32)CKSEG1ADDR(h) | 1 |
			  (idx == (RTL_RXLEN - 1) ? RTL838X_WRAP : 0);
	priv->c_rx[q] = (idx + 1) % RTL_RXLEN;
	priv->last_rx_ring = -1;
	priv->last_rx_idx = -1;
	return 0;
}

static void rtl838x_eth_stop(struct udevice *dev)
{
	sw_w32_mask(0x3, 0, RTL838X_MAC_PORT_CTRL(RTL838X_CPU_PORT));
	sw_w32_mask(RTL838X_RX_EN | RTL838X_TX_EN, 0, RTL838X_DMA_IF_CTRL);
	sw_w32(0, RTL838X_DMA_IF_INTR_MSK);
	sw_w32(0xffffffff, RTL838X_DMA_IF_INTR_STS);
}

static int rtl838x_eth_probe(struct udevice *dev)
{
	struct rtl838x_eth_priv *priv = dev_get_priv(dev);
	size_t sz = sizeof(struct rtl_ring_b);

	priv->ring_alloc = memalign(ARCH_DMA_MINALIGN, sz);
	if (!priv->ring_alloc)
		return -ENOMEM;

	memset(priv->ring_alloc, 0, sz);
	flush_dcache_range((ulong)priv->ring_alloc,
			   (ulong)priv->ring_alloc + ALIGN(sz, ARCH_DMA_MINALIGN));
	priv->ring = (struct rtl_ring_b *)CKSEG1ADDR(priv->ring_alloc);
	return 0;
}

static const struct eth_ops rtl838x_eth_ops = {
	.start		= rtl838x_eth_start,
	.send		= rtl838x_eth_send,
	.recv		= rtl838x_eth_recv,
	.free_pkt	= rtl838x_eth_free_pkt,
	.stop		= rtl838x_eth_stop,
	.write_hwaddr	= rtl838x_eth_write_hwaddr,
	.read_rom_hwaddr = rtl838x_eth_read_rom_hwaddr,
};

static const struct udevice_id rtl838x_eth_ids[] = {
	{ .compatible = "realtek,rtl838x-eth" },
	{}
};

U_BOOT_DRIVER(rtl838x_eth) = {
	.name		= "rtl838x_eth",
	.id		= UCLASS_ETH,
	.of_match	= rtl838x_eth_ids,
	.probe		= rtl838x_eth_probe,
	.ops		= &rtl838x_eth_ops,
	.priv_auto	= sizeof(struct rtl838x_eth_priv),
	.plat_auto	= sizeof(struct eth_pdata),
};
