// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal USB CDC NCM 1.0 (0525:a4a2, Linux cdc_ncm + Windows 10/11 UsbNcm.sys)
 * network interface (usb0) over ChipIdea/tdi_4x polling on Huawei E171 (MSM6290).
 * Uses 0525:a4a2 (in upstream systemd 82-net-auto-link-local.hwdb) so Linux
 * NetworkManager auto-assigns 169.254.x.x/16 with zero sudo, while IAD + 02/0D/00
 * binds cdc_ncm on Linux and inbox UsbNcm.sys on Windows 10/11.
 * RAM-only (ADR-001). Uses NTH16 + NDP16 ("NCMH"/"NCM0") inside 16 KiB DMA @ 0x01f20000.
 */
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/kthread.h>
#include <linux/miscdevice.h>
#include <linux/netdevice.h>
#include <linux/printk.h>
#include <linux/skbuff.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/usb/cdc.h>

#define HSUSB0_PHYS		0x80002000UL
#define SYSCLK_PHYS		0x80000000UL
#define USB_DMA_PHYS		0x01f20000UL
#define USB_DMA_SIZE		0x00004000UL

#define CI_USBCMD		0x140
#define CI_USBSTS		0x144
#define CI_USBINTR		0x148
#define CI_DEVADDR		0x154
#define CI_EPLISTADDR		0x158
#define CI_ULPIVIEW		0x170
#define CI_PORTSC1		0x184
#define CI_USBMODE		0x1a8
#define CI_EPSETUPSTAT		0x1ac
#define CI_EPPRIME		0x1b0
#define CI_EPFLUSH		0x1b4
#define CI_EPCOMPLETE		0x1bc
#define CI_EPCTRL(n)		(0x1c0 + ((n) * 4))

#define EP_BIT_OUT(n)		(1U << (n))
#define EP_BIT_IN(n)		(1U << (16 + (n)))
#define QH_IDX(ep, in)		(((ep) * 2) + ((in) ? 1 : 0))
#define OFF_QH(idx)		((idx) * 0x40)
#define OFF_BUF_EP0_OUT		0x2000
#define OFF_BUF_EP0_IN		0x2100
#define OFF_BUF_EP2_IN		0x2200
#define OFF_BUF_EP1_OUT		0x2800 /* 2048 B within one 4 KiB page */
#define OFF_BUF_EP1_IN		0x3000 /* 2048 B within one 4 KiB page */
#define NTB_MAX_SIZE		2048U
#define NCM_HDR_PAD		28U    /* 12 B NTH16 + 16 B NDP16 */
#define ETH_BUF_MAX		1514U
#define TX_Q_LIMIT		32U
#define SAFETY_TIMEOUT_S	180U

struct ci_qh { u32 cap, cur_dtd, next_dtd, token, buf[5], rsvd, setup[2]; };
struct ci_dtd { u32 next_dtd, token, buf[5], rsvd; };

/* IAD-enabled composite-class device descriptor (required for Windows UsbNcm.sys) */
static const u8 desc_dev[18] = {
	18, 0x01, 0x00, 0x02, 0xef, 0x02, 0x01, 64,
	0x25, 0x05, 0xa2, 0xa4, 0x00, 0x01, 1, 2, 3, 1
};
/* 94 B CDC NCM 1.0 config: IAD + IF0 Comm/NCM + EP2 IN INT + IF1 Alt0/Alt1 NTB Data */
static const u8 desc_cfg_tpl[94] = {
	9, 0x02, 94, 0x00, 2, 1, 0, 0x80, 50,
	8, 0x0b, 0, 2, 0x02, 0x0d, 0x00, 0,
	9, 0x04, 0, 0, 1, 0x02, 0x0d, 0x00, 0,
	5, 0x24, 0x00, 0x10, 0x01,
	5, 0x24, 0x06, 0x00, 0x01,
	13, 0x24, 0x0f, 0x04, 0, 0, 0, 0, 0xea, 0x05, 0, 0, 0,
	6, 0x24, 0x1a, 0x00, 0x01, 0x00,
	7, 0x05, 0x82, 0x03, 16, 0x00, 9,
	9, 0x04, 1, 0, 0, 0x0a, 0x00, 0x01, 0,
	9, 0x04, 1, 1, 2, 0x0a, 0x00, 0x01, 0,
	7, 0x05, 0x01, 0x02, 0x00, 0x02, 0, /* bytes 84..85: EP1 OUT MPS */
	7, 0x05, 0x81, 0x02, 0x00, 0x02, 0  /* bytes 91..92: EP1 IN MPS */
};
static const struct usb_cdc_ncm_ntb_parameters ncm_params = {
	.wLength = cpu_to_le16(sizeof(struct usb_cdc_ncm_ntb_parameters)),
	.bmNtbFormatsSupported = cpu_to_le16(1), /* NTB-16 only */
	.dwNtbInMaxSize = cpu_to_le32(NTB_MAX_SIZE),
	.wNdpInDivisor = cpu_to_le16(4),
	.wNdpInPayloadRemainder = cpu_to_le16(0),
	.wNdpInAlignment = cpu_to_le16(4),
	.wPadding1 = 0,
	.dwNtbOutMaxSize = cpu_to_le32(NTB_MAX_SIZE),
	.wNdpOutDivisor = cpu_to_le16(4),
	.wNdpOutPayloadRemainder = cpu_to_le16(0),
	.wNdpOutAlignment = cpu_to_le16(4),
	.wNtbOutMaxDatagrams = cpu_to_le16(8),
};
static const u8 desc_str0[4] = { 4, 0x03, 0x09, 0x04 };
static const char str_mfg[] = "Huawei-E171-Linux";
static const char str_prd[] = "E171-CDC-NCM-Web";
static const char str_ser[] = "E171NCM001";
static const char str_mac[] = "02E171000011"; /* host-side NIC MAC */
static const u8 dev_mac[6] = { 0x02, 0xe1, 0x71, 0x00, 0x00, 0x12 };

static void __iomem *u_reg, *u_dma, *clk_reg;
static u32 td_seq[6];
static int td_last_slot[6];
static struct net_device *e171_ndev;
static struct sk_buff_head tx_q;
static spinlock_t tx_lock;
static int data_alt, tx_busy, tx_need_zlp, notify_pending, ep0_wait_out, ep0_wait_ntb_sz;
static u32 ep1_mps = 512U, tx_ntb_max = NTB_MAX_SIZE;
static u16 tx_ntb_seq;
static int do_reboot, keep_alive;
static ssize_t e171net_write(struct file *f, const char __user *ub, size_t cnt, loff_t *p)
{
	char tmp[16];
	size_t n = cnt < sizeof(tmp) - 1 ? cnt : sizeof(tmp) - 1;
	if (copy_from_user(tmp, ub, n))
		return -EFAULT;
	tmp[n] = '\0';
	if (!strncmp(tmp, "REBOOT", 6)) {
		do_reboot = 1;
		pr_info("e171-ncm: REBOOT requested\n");
	} else if (!strncmp(tmp, "KEEP", 4)) {
		keep_alive = 1;
	}
	return cnt;
}

static const struct file_operations e171net_fops = {
	.owner = THIS_MODULE,
	.write = e171net_write,
};
static struct miscdevice e171net_dev = { .minor = 122, .name = "e171net", .fops = &e171net_fops };

static inline struct ci_qh __iomem *qh_ptr(int idx) { return u_dma + OFF_QH(idx); }

static u32 cur_mps(void)
{
	u32 pspd = (readl(u_reg + CI_PORTSC1) >> 26) & 3U;
	return (pspd == 2U) ? 512U : 64U;
}

static void ci_prime(int ep, int in, u32 buf_off, u32 len)
{
	int idx = QH_IDX(ep, in);
	int slot = (idx * 2) + (td_seq[idx]++ & 1);
	struct ci_qh __iomem *qh = qh_ptr(idx);
	struct ci_dtd __iomem *td = u_dma + 0x1000 + slot * 0x20;
	u32 td_phys = USB_DMA_PHYS + 0x1000 + slot * 0x20;
	u32 buf_phys = USB_DMA_PHYS + buf_off;
	u32 bit = in ? EP_BIT_IN(ep) : EP_BIT_OUT(ep);
	int k;

	td_last_slot[idx] = slot;
	for (k = 2000; (readl(u_reg + CI_EPPRIME) & bit) && k; k--) cpu_relax();
	writel(1U, &td->next_dtd);
	writel((len << 16) | 0x80U | (1U << 15), &td->token);
	writel(buf_phys, &td->buf[0]);
	writel((buf_phys & ~0xfffU) + 0x1000U, &td->buf[1]);
	writel(0, &td->buf[2]); writel(0, &td->buf[3]); writel(0, &td->buf[4]);
	wmb();
	writel(td_phys, &qh->next_dtd);
	writel(0, &qh->token);
	wmb();
	writel(bit, u_reg + CI_EPPRIME);
	for (k = 2000; (readl(u_reg + CI_EPPRIME) & bit) && k; k--) cpu_relax();
}

static void ep0_send(const void *data, u32 len, u32 wlen)
{
	u32 n = len < wlen ? len : wlen;
	if (n > 256) n = 256;
	if (n) memcpy_toio(u_dma + OFF_BUF_EP0_IN, data, n);
	ci_prime(0, 1, OFF_BUF_EP0_IN, n);
	if (n) ci_prime(0, 0, OFF_BUF_EP0_OUT, 0);
}

static void ep0_send_str(const char *s, u32 wlen)
{
	u8 buf[64];
	u32 i, n = strlen(s);
	if (n > 30) n = 30;
	buf[0] = 2 + n * 2; buf[1] = 0x03;
	for (i = 0; i < n; i++) { buf[2 + i * 2] = s[i]; buf[3 + i * 2] = 0; }
	ep0_send(buf, buf[0], wlen);
}

static void ep0_stall(void)
{
	writel(readl(u_reg + CI_EPCTRL(0)) | 0x00010001U, u_reg + CI_EPCTRL(0));
}

static void send_ncm_notify(u16 connected)
{
	u8 notif[8] = { 0xa1, 0x00, connected & 0xff, connected >> 8, 0, 0, 0, 0 };
	memcpy_toio(u_dma + OFF_BUF_EP2_IN, notif, 8);
	ci_prime(2, 1, OFF_BUF_EP2_IN, 8);
}

static void ci_reset_eps(void)
{
	int i;
	writel(0xffffffffU, u_reg + CI_EPFLUSH);
	writel(0xffffffffU, u_reg + CI_EPSETUPSTAT);
	writel(0xffffffffU, u_reg + CI_EPCOMPLETE);
	writel(0, u_reg + CI_DEVADDR);
	for (i = 0; i < 6; i++) {
		struct ci_qh __iomem *qh = qh_ptr(i);
		writel(0, &qh->cur_dtd); writel(1U, &qh->next_dtd); writel(0, &qh->token);
	}
	ep1_mps = cur_mps();
	tx_ntb_max = NTB_MAX_SIZE;
	writel(0x00800080U, u_reg + CI_EPCTRL(0));
	writel((64U << 16) | (1U << 15), &qh_ptr(QH_IDX(0, 0))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(0, 1))->cap);
	writel((ep1_mps << 16), &qh_ptr(QH_IDX(1, 0))->cap);
	writel((ep1_mps << 16), &qh_ptr(QH_IDX(1, 1))->cap);
	writel((16U << 16), &qh_ptr(QH_IDX(2, 1))->cap);
	data_alt = 0; tx_busy = 0; tx_need_zlp = 0; notify_pending = 0;
	ep0_wait_out = 0; ep0_wait_ntb_sz = 0;
	if (e171_ndev) netif_carrier_off(e171_ndev);
	wmb();
}
static void ci_activate_data_ep(int alt)
{
	data_alt = alt;
	if (alt == 1) {
		ep1_mps = cur_mps();
		writel((ep1_mps << 16), &qh_ptr(QH_IDX(1, 0))->cap);
		writel((ep1_mps << 16), &qh_ptr(QH_IDX(1, 1))->cap);
		writel(0x00c800c8U, u_reg + CI_EPCTRL(1));
		writel(0x00cc0000U, u_reg + CI_EPCTRL(2));
		tx_busy = 0; tx_need_zlp = 0;
		ci_prime(1, 0, OFF_BUF_EP1_OUT, NTB_MAX_SIZE);
		send_ncm_notify(1);
		notify_pending = 1;
		if (e171_ndev) {
			netif_carrier_on(e171_ndev);
			netif_wake_queue(e171_ndev);
		}
	} else {
		writel(EP_BIT_OUT(1) | EP_BIT_IN(1), u_reg + CI_EPFLUSH);
		tx_busy = 0; tx_need_zlp = 0;
		if (e171_ndev) netif_carrier_off(e171_ndev);
	}
}

static void ci_handle_setup(int *configured)
{
	u32 s0, s1;
	u8 bm, req, z[4] = { 0, 0, 0, 0 };
	u16 wval, widx, wlen;
	int k = 2000;

	do {
		writel(readl(u_reg + CI_USBCMD) | (1U << 13), u_reg + CI_USBCMD);
		s0 = readl(&qh_ptr(0)->setup[0]);
		s1 = readl(&qh_ptr(0)->setup[1]);
	} while (!(readl(u_reg + CI_USBCMD) & (1U << 13)));
	writel(readl(u_reg + CI_USBCMD) & ~(1U << 13), u_reg + CI_USBCMD);
	writel(1U, u_reg + CI_EPSETUPSTAT);
	while ((readl(u_reg + CI_EPSETUPSTAT) & 1U) && --k) cpu_relax();

	bm = s0 & 0xff; req = (s0 >> 8) & 0xff;
	wval = (s0 >> 16) & 0xffff; widx = s1 & 0xffff; wlen = (s1 >> 16) & 0xffff;
	if (bm == 0x80 && req == 0x06) {
		u8 dt = wval >> 8, di = wval & 0xff;
		if (dt == 1) ep0_send(desc_dev, sizeof(desc_dev), wlen);
		else if (dt == 2) {
			u8 cfg[sizeof(desc_cfg_tpl)];
			u32 mps = cur_mps();
			memcpy(cfg, desc_cfg_tpl, sizeof(cfg));
			cfg[84] = mps & 0xff; cfg[85] = (mps >> 8) & 0xff;
			cfg[91] = mps & 0xff; cfg[92] = (mps >> 8) & 0xff;
			ep0_send(cfg, sizeof(cfg), wlen);
		} else if (dt == 3 && di == 0) ep0_send(desc_str0, sizeof(desc_str0), wlen);
		else if (dt == 3 && di == 1) ep0_send_str(str_mfg, wlen);
		else if (dt == 3 && di == 2) ep0_send_str(str_prd, wlen);
		else if (dt == 3 && di == 3) ep0_send_str(str_ser, wlen);
		else if (dt == 3 && di == 4) ep0_send_str(str_mac, wlen);
		else ep0_stall();
	} else if (bm == 0x00 && req == 0x05) {
		writel(((u32)(wval & 0x7f) << 25) | (1U << 24), u_reg + CI_DEVADDR);
		ep0_send(NULL, 0, 0);
	} else if (bm == 0x00 && req == 0x09) {
		*configured = wval & 0xff;
		if (*configured) writel(0x00cc0000U, u_reg + CI_EPCTRL(2));
		else ci_activate_data_ep(0);
		ep0_send(NULL, 0, 0);
	} else if (bm == 0x80 && req == 0x08) {
		u8 c = *configured ? 1 : 0; ep0_send(&c, 1, wlen);
	} else if (bm == 0x01 && req == 0x0b) { /* SET_INTERFACE */
		if (widx == 1 && (wval == 0 || wval == 1)) {
			ci_activate_data_ep((int)wval);
			ep0_send(NULL, 0, 0);
		} else if (widx == 0 && wval == 0) {
			ep0_send(NULL, 0, 0);
		} else ep0_stall();
	} else if (bm == 0x81 && req == 0x0a) { /* GET_INTERFACE */
		u8 alt = (widx == 1) ? (u8)data_alt : 0;
		ep0_send(&alt, 1, wlen);
	} else if (bm == 0xa1 && req == USB_CDC_GET_NTB_PARAMETERS) {
		ep0_send(&ncm_params, sizeof(ncm_params), wlen);
	} else if (bm == 0xa1 && req == USB_CDC_GET_NTB_FORMAT) {
		ep0_send(z, 2, wlen); /* 0 = 16-bit NTB */
	} else if (bm == 0x21 && req == USB_CDC_SET_NTB_FORMAT) {
		if (wval == 0) ep0_send(NULL, 0, 0);
		else ep0_stall();
	} else if (bm == 0xa1 && req == USB_CDC_GET_NTB_INPUT_SIZE) {
		__le32 sz = cpu_to_le32(tx_ntb_max);
		ep0_send(&sz, 4, wlen);
	} else if (bm == 0x21 && req == USB_CDC_SET_NTB_INPUT_SIZE) {
		if (wlen >= 4) {
			ep0_wait_out = 1; ep0_wait_ntb_sz = 1;
			ci_prime(0, 0, OFF_BUF_EP0_OUT, wlen < 64 ? wlen : 64);
		} else ep0_send(NULL, 0, 0);
	} else if (bm == 0x21 && (req == 0x43 || req == 0x40 || req == 0x41 || req == 0x42)) {
		if (wlen) {
			ep0_wait_out = 1;
			ci_prime(0, 0, OFF_BUF_EP0_OUT, wlen < 256 ? wlen : 256);
		} else ep0_send(NULL, 0, 0);
	} else if ((bm == 0x80 || bm == 0x81 || bm == 0x82) && req == 0x00) {
		ep0_send(z, 2, wlen);
	} else {
		ep0_send((bm & 0x80) ? z : NULL, 0, 0);
	}
}

static void ci_handle_ep1_out(void)
{
	int idx = QH_IDX(1, 0);
	struct ci_dtd __iomem *td = u_dma + 0x1000 + td_last_slot[idx] * 0x20;
	u32 tok = readl(&td->token);
	u32 rem = (tok >> 16) & 0x7fffU;
	u32 rx = rem <= NTB_MAX_SIZE ? NTB_MAX_SIZE - rem : 0;
	static u8 ntb[NTB_MAX_SIZE];

	if (rx >= NCM_HDR_PAD && e171_ndev && !(tok & 0x78U)) {
		struct usb_cdc_ncm_nth16 *nth;
		u16 ndp_idx, blk_len;
		int hops = 0;

		memcpy_fromio(ntb, u_dma + OFF_BUF_EP1_OUT, rx);
		nth = (struct usb_cdc_ncm_nth16 *)ntb;
		blk_len = le16_to_cpu(nth->wBlockLength);
		if (blk_len == 0 || blk_len > rx) blk_len = (u16)rx;
		ndp_idx = le16_to_cpu(nth->wNdpIndex);
		if (le32_to_cpu(nth->dwSignature) == USB_CDC_NCM_NTH16_SIGN &&
		    le16_to_cpu(nth->wHeaderLength) == 12) {
			while (ndp_idx >= 12 && (u32)ndp_idx + 12 <= blk_len && hops++ < 8) {
				struct usb_cdc_ncm_ndp16 *ndp = (struct usb_cdc_ncm_ndp16 *)(ntb + ndp_idx);
				u16 nlen = le16_to_cpu(ndp->wLength);
				u16 nmax, i;
				if (le32_to_cpu(ndp->dwSignature) != USB_CDC_NCM_NDP16_NOCRC_SIGN)
					break;
				if (nlen < 12 || (u32)ndp_idx + nlen > blk_len)
					break;
				nmax = (nlen - 8) / 4;
				for (i = 0; i < nmax; i++) {
					u16 di = le16_to_cpu(ndp->dpe16[i].wDatagramIndex);
					u16 dl = le16_to_cpu(ndp->dpe16[i].wDatagramLength);
					struct sk_buff *skb;
					if (di == 0 && dl == 0) break;
					if (dl < ETH_HLEN || dl > ETH_BUF_MAX || (u32)di + dl > blk_len)
						continue;
					skb = netdev_alloc_skb_ip_align(e171_ndev, dl);
					if (skb) {
						memcpy(skb_put(skb, dl), ntb + di, dl);
						skb->protocol = eth_type_trans(skb, e171_ndev);
						e171_ndev->stats.rx_packets++;
						e171_ndev->stats.rx_bytes += dl;
						netif_rx(skb);
					} else {
						e171_ndev->stats.rx_dropped++;
					}
				}
				ndp_idx = le16_to_cpu(ndp->wNextNdpIndex);
			}
		}
	}
	if (data_alt == 1)
		ci_prime(1, 0, OFF_BUF_EP1_OUT, NTB_MAX_SIZE);
}

static void ci_pump_tx(void)
{
	struct sk_buff *skb;
	struct usb_cdc_ncm_nth16 nth;
	struct {
		__le32 sig;
		__le16 len, next, idx0, len0, idx1, len1;
	} __packed ndp;
	unsigned long flags;
	u32 elen, tlen;

	if (tx_busy || data_alt != 1)
		return;
	if (tx_need_zlp) {
		tx_need_zlp = 0;
		tx_busy = 1;
		ci_prime(1, 1, OFF_BUF_EP1_IN, 0);
		return;
	}
	spin_lock_irqsave(&tx_lock, flags);
	skb = __skb_dequeue(&tx_q);
	if (skb_queue_len(&tx_q) < TX_Q_LIMIT / 2 && e171_ndev)
		netif_wake_queue(e171_ndev);
	spin_unlock_irqrestore(&tx_lock, flags);
	if (!skb)
		return;
	elen = skb->len;
	if (elen > ETH_BUF_MAX) elen = ETH_BUF_MAX;
	tlen = NCM_HDR_PAD + elen;
	if (tlen > tx_ntb_max) { dev_kfree_skb_any(skb); return; }

	nth.dwSignature = cpu_to_le32(USB_CDC_NCM_NTH16_SIGN);
	nth.wHeaderLength = cpu_to_le16(12);
	nth.wSequence = cpu_to_le16(tx_ntb_seq++);
	nth.wBlockLength = cpu_to_le16((u16)tlen);
	nth.wNdpIndex = cpu_to_le16(12);

	ndp.sig = cpu_to_le32(USB_CDC_NCM_NDP16_NOCRC_SIGN);
	ndp.len = cpu_to_le16(16);
	ndp.next = 0;
	ndp.idx0 = cpu_to_le16(NCM_HDR_PAD);
	ndp.len0 = cpu_to_le16((u16)elen);
	ndp.idx1 = 0; ndp.len1 = 0;

	memcpy_toio(u_dma + OFF_BUF_EP1_IN, &nth, sizeof(nth));
	memcpy_toio(u_dma + OFF_BUF_EP1_IN + 12, &ndp, sizeof(ndp));
	memcpy_toio(u_dma + OFF_BUF_EP1_IN + NCM_HDR_PAD, skb->data, elen);
	tx_busy = 1;
	tx_need_zlp = (ep1_mps && tlen > 0 && (tlen % ep1_mps) == 0);
	ci_prime(1, 1, OFF_BUF_EP1_IN, tlen);
	if (e171_ndev) {
		e171_ndev->stats.tx_packets++;
		e171_ndev->stats.tx_bytes += elen;
	}
	dev_kfree_skb_any(skb);
}

static int e171_eth_open(struct net_device *dev) { netif_start_queue(dev); return 0; }
static int e171_eth_stop(struct net_device *dev) { netif_stop_queue(dev); return 0; }

static netdev_tx_t e171_eth_xmit(struct sk_buff *skb, struct net_device *dev)
{
	unsigned long flags;
	if (data_alt != 1 || skb->len > ETH_BUF_MAX) {
		dev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	spin_lock_irqsave(&tx_lock, flags);
	if (skb_queue_len(&tx_q) >= TX_Q_LIMIT) {
		netif_stop_queue(dev);
		dev->stats.tx_dropped++;
		spin_unlock_irqrestore(&tx_lock, flags);
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	__skb_queue_tail(&tx_q, skb);
	if (skb_queue_len(&tx_q) >= TX_Q_LIMIT) netif_stop_queue(dev);
	spin_unlock_irqrestore(&tx_lock, flags);
	return NETDEV_TX_OK;
}

static const struct net_device_ops e171_eth_ops = {
	.ndo_open = e171_eth_open,
	.ndo_stop = e171_eth_stop,
	.ndo_start_xmit = e171_eth_xmit,
};

static int ulpi_read_reg(u8 reg, u8 *val)
{
	int k = 50000;
	writel(0x40000000U | ((u32)reg << 16), u_reg + CI_ULPIVIEW);
	while ((readl(u_reg + CI_ULPIVIEW) & 0x40000000U) && --k) cpu_relax();
	if (!k) return -1;
	*val = (u8)((readl(u_reg + CI_ULPIVIEW) >> 8) & 0xffU);
	return 0;
}

static int ulpi_write_reg(u8 reg, u8 val)
{
	int k = 50000;
	writel(0x60000000U | ((u32)reg << 16) | val, u_reg + CI_ULPIVIEW);
	while ((readl(u_reg + CI_ULPIVIEW) & 0x40000000U) && --k) cpu_relax();
	return k ? 0 : -1;
}

static void e171_hsusb_cold_init(void)
{
	u8 v = 0; int i;
	if (!clk_reg) return;
	writel((readl(clk_reg + 0x00c) & 0x00037fffU) | 0x00008000U, clk_reg + 0x00c);
	writel(readl(clk_reg + 0x00c) & 0x0001ffffU, clk_reg + 0x00c);
	mdelay(1);
	writel((readl(clk_reg + 0x00c) & 0x0001ffffU) | 0x00020000U, clk_reg + 0x00c);
	writel(readl(clk_reg + 0x00c) & 0x00037fffU, clk_reg + 0x00c);
	writel(0x80000000U, u_reg + CI_PORTSC1);
	writel(readl(clk_reg + 0xa68) & 0x1fU, clk_reg + 0xa68);
	if (ulpi_read_reg(0x06, &v) == 0) ulpi_write_reg(0x06, v | 0x40U);
	for (i = 0; i < 10 && ulpi_read_reg(0x15, &v) != 0; i++) {
		writel(readl(clk_reg + 0x00c) & 0x0001ffffU, clk_reg + 0x00c); mdelay(1);
		writel((readl(clk_reg + 0x00c) & 0x0001ffffU) | 0x00020000U, clk_reg + 0x00c); mdelay(1);
	}
}

static int ncm_thread(void *unused)
{
	unsigned long deadline, safety = jiffies + msecs_to_jiffies(SAFETY_TIMEOUT_S * 1000U);
	int configured = 0;
	u32 loop = 0;

	if (!(readl(u_reg + CI_PORTSC1) & 0xc0000000U)) e171_hsusb_cold_init();
	writel(0, u_reg + CI_USBINTR); writel(0, u_reg + CI_USBCMD); mdelay(50);
	writel(2U, u_reg + CI_USBCMD);
	deadline = jiffies + msecs_to_jiffies(200);
	while ((readl(u_reg + CI_USBCMD) & 2U) && time_before(jiffies, deadline)) cpu_relax();
	memset_io(u_dma, 0, USB_DMA_SIZE);
	writel(0x1aU, u_reg + CI_USBMODE);
	writel(USB_DMA_PHYS, u_reg + CI_EPLISTADDR);
	writel(0xffffffffU, u_reg + CI_USBSTS);
	ci_reset_eps();
	writel((readl(u_reg + CI_PORTSC1) & 0xc0000000U) | (1U << 24), u_reg + CI_PORTSC1);
	mdelay(150); writel(1U, u_reg + CI_USBCMD);
	pr_info("e171-ncm: CDC NCM 1.0 started (0525:a4a2, mps=%u)\n", cur_mps());

	while (!do_reboot && !kthread_should_stop()) {
		if (!keep_alive && time_after(jiffies, safety)) {
			pr_info("e171-ncm: safety timeout, resetting to stock\n");
			break;
		}
		if (readl(u_reg + CI_USBSTS) & (1U << 6)) {
			writel(1U << 6, u_reg + CI_USBSTS);
			configured = 0; ci_reset_eps();
		}
		if (readl(u_reg + CI_EPSETUPSTAT) & 1U) ci_handle_setup(&configured);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(0)) {
			writel(EP_BIT_OUT(0), u_reg + CI_EPCOMPLETE);
			if (ep0_wait_out) {
				if (ep0_wait_ntb_sz) {
					__le32 sz;
					u32 v;
					memcpy_fromio(&sz, u_dma + OFF_BUF_EP0_OUT, 4);
					v = le32_to_cpu(sz);
					if (v >= 512U && v < NTB_MAX_SIZE) tx_ntb_max = v;
					else tx_ntb_max = NTB_MAX_SIZE;
					ep0_wait_ntb_sz = 0;
				}
				ep0_wait_out = 0;
				ep0_send(NULL, 0, 0);
			}
		}
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(0))
			writel(EP_BIT_IN(0), u_reg + CI_EPCOMPLETE);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(2)) {
			writel(EP_BIT_IN(2), u_reg + CI_EPCOMPLETE);
			notify_pending = 0;
		}
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(1)) {
			writel(EP_BIT_IN(1), u_reg + CI_EPCOMPLETE);
			tx_busy = 0;
		}
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(1)) {
			writel(EP_BIT_OUT(1), u_reg + CI_EPCOMPLETE);
			ci_handle_ep1_out();
		}
		ci_pump_tx();
		if (tx_busy || !skb_queue_empty(&tx_q)) {
			if (!(++loop & 255)) cond_resched();
		} else {
			udelay(50);
			if (!(++loop & 63)) cond_resched();
		}
	}
	msleep(200); writel(0, u_reg + CI_USBCMD);
	local_irq_disable();
	for (;;) cpu_relax();
	return 0;
}

static int __init e171_hsusb_ncm_init(void)
{
	struct net_device *dev;
	int rc;

	u_reg = ioremap(HSUSB0_PHYS, 0x1000);
	u_dma = ioremap(USB_DMA_PHYS, USB_DMA_SIZE);
	clk_reg = ioremap(SYSCLK_PHYS, 0x1000);
	if (!u_reg || !u_dma) return -ENOMEM;

	spin_lock_init(&tx_lock);
	skb_queue_head_init(&tx_q);
	dev = alloc_etherdev(0);
	if (!dev) return -ENOMEM;
	strscpy(dev->name, "usb%d", IFNAMSIZ);
	dev->netdev_ops = &e171_eth_ops;
	eth_hw_addr_set(dev, dev_mac);
	rc = register_netdev(dev);
	if (rc) { free_netdev(dev); return rc; }
	e171_ndev = dev;
	netif_carrier_off(dev);
	misc_register(&e171net_dev);
	kthread_run(ncm_thread, NULL, "e171ncm");
	pr_info("e171-ncm: registered %s (%pM)\n", dev->name, dev->dev_addr);
	return 0;
}
late_initcall(e171_hsusb_ncm_init);
