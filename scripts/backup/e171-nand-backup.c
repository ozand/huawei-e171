// SPDX-License-Identifier: GPL-2.0-only
/*
 * Strictly READ-ONLY Qualcomm MSM6290 EBI2 NAND backup streamer over HSUSB0 CDC-ACM.
 * Issue #13: Zero write, erase, program, or OTP opcodes exist in this file.
 *
 * Uses OEMSBL's verified read-only sequence (0x2e658..0x2e6c0 + 0x2dbbc):
 *   - NAND_BASE = 0x60000000 (ioremap 0x1000)
 *   - VIC_IRQ_STATUS1 = 0x80000488 (bit 1 = NAND op complete)
 *   - VIC_IRQ_CLEAR1  = 0x80000414 (write 2)
 *   - CMD = 1 (read 512B sector), 4 sectors per 2048B page.
 * Streams raw bytes over HSUSB0 CDC-ACM (0525:a4a7 -> /dev/ttyACM*).
 */
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/printk.h>
#include <linux/string.h>

#define HSUSB0_PHYS	0x80002000UL
#define USB_DMA_PHYS	0x01f20000UL
#define USB_DMA_SIZE	0x00004000UL
#define NAND_PHYS	0x60000000UL
#define VIC_PHYS	0x80000400UL

#define CI_USBCMD	0x140
#define CI_USBSTS	0x144
#define CI_USBINTR	0x148
#define CI_DEVADDR	0x154
#define CI_EPLISTADDR	0x158
#define CI_PORTSC1	0x184
#define CI_USBMODE	0x1a8
#define CI_EPSETUPSTAT	0x1ac
#define CI_EPPRIME	0x1b0
#define CI_EPFLUSH	0x1b4
#define CI_EPSTAT	0x1b8
#define CI_EPCOMPLETE	0x1bc
#define CI_EPCTRL(n)	(0x1c0 + ((n) * 4))

#define EP_BIT_OUT(n)	(1U << (n))
#define EP_BIT_IN(n)	(1U << (16 + (n)))
#define QH_IDX(ep, in)	(((ep) * 2) + ((in) ? 1 : 0))

#define OFF_QH(idx)	((idx) * 0x40)
#define OFF_BUF_EP0_OUT	0x2000
#define OFF_BUF_EP0_IN	0x2100
#define OFF_BUF_EP1_OUT	0x2200
#define OFF_BUF_EP1_IN	0x2400	/* 4096 B window up to 0x33ff */

struct ci_qh {
	u32 cap, cur_dtd, next_dtd, token, buf[5], rsvd, setup[2];
};

struct ci_dtd {
	u32 next_dtd, token, buf[5], rsvd;
};

static const u8 desc_dev[18] = {
	18, 0x01, 0x00, 0x02, 0x02, 0x00, 0x00, 64,
	0x25, 0x05, 0xa7, 0xa4, 0x00, 0x01, 1, 2, 0, 1
};
static const u8 desc_cfg[67] = {
	9, 0x02, 67, 0x00, 2, 1, 0, 0x80, 50,
	9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
	5, 0x24, 0x00, 0x10, 0x01,
	5, 0x24, 0x01, 0x00, 0x01,
	4, 0x24, 0x02, 0x02,
	5, 0x24, 0x06, 0x00, 0x01,
	7, 0x05, 0x82, 0x03, 8, 0x00, 16,
	9, 0x04, 1, 0, 2, 0x0a, 0x00, 0x00, 0,
	7, 0x05, 0x01, 0x02, 64, 0x00, 0,
	7, 0x05, 0x81, 0x02, 64, 0x00, 0
};
static const u8 desc_str0[4] = { 4, 0x03, 0x09, 0x04 };
static u8 line_coding[7] = { 0x00, 0xc2, 0x01, 0x00, 0, 0, 8 };

static void __iomem *u_reg, *u_dma, *n_reg, *v_reg;
static u32 td_seq[6];
static int td_last_slot[6];
static u8 page_buf[2048];

static inline struct ci_qh __iomem *qh_ptr(int idx) { return u_dma + OFF_QH(idx); }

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
	for (k = 2000; (readl(u_reg + CI_EPPRIME) & bit) && k; k--)
		cpu_relax();

	writel(1U, &td->next_dtd);
	writel((len << 16) | 0x80U | (1U << 15), &td->token);
	writel(buf_phys, &td->buf[0]);
	writel((buf_phys & ~0xfffU) + 0x1000U, &td->buf[1]);
	writel(0, &td->buf[2]);
	writel(0, &td->buf[3]);
	writel(0, &td->buf[4]);
	wmb();

	writel(td_phys, &qh->next_dtd);
	writel(0, &qh->token);
	wmb();
	writel(bit, u_reg + CI_EPPRIME);
	for (k = 2000; (readl(u_reg + CI_EPPRIME) & bit) && k; k--)
		cpu_relax();
}

static int ci_ep1_send_sync(const void *data, u32 len)
{
	unsigned long dl = jiffies + msecs_to_jiffies(4000);

	if (len > 2048)
		len = 2048;
	memcpy_toio(u_dma + OFF_BUF_EP1_IN, data, len);
	ci_prime(1, 1, OFF_BUF_EP1_IN, len);
	while (!(readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(1))) {
		if (time_after(jiffies, dl))
			return -1;
		cpu_relax();
	}
	writel(EP_BIT_IN(1), u_reg + CI_EPCOMPLETE);
	return 0;
}

static int nand_wait_op(void)
{
	int k;

	for (k = 0; k < 20000; k++) {
		if (readl(v_reg + 0x88) & 2U) {
			writel(2U, v_reg + 0x14);
			return 0;
		}
		udelay(1);
	}
	/* Fallback: check controller busy bit */
	for (k = 0; k < 5000; k++) {
		if (!(readl(n_reg + 0x308) & 0x40U))
			return 0;
		udelay(1);
	}
	return -1;
}

/* Strictly READ-ONLY: issues only CMD=1 (read 512B sector), 4 sectors per 2048B page.
 * MSM6290 EBI2 NAND_ADDR0[31:9] holds the 2 KiB page index (verified against E173 OEMSBL:
 * << 11 stepped by 4 pages = 0x2000; << 9 steps by 1 contiguous 2 KiB page = 0x0800). */
static int nand_read_page(u32 page_idx, u8 out[2048], u32 *err_out)
{
	u32 s, errs = 0;

	writel(page_idx << 9, n_reg + 0x300); /* [31:9] = 2 KiB page index */
	wmb();
	for (s = 0; s < 4; s++) {
		u32 st;
		writel(1U, n_reg + 0x304);
		if (nand_wait_op() < 0)
			return -1;
		st = readl(n_reg + 0x308);
		if (st & 0x80000008U)
			errs++;
		memcpy_fromio(out + s * 512, n_reg, 512);
	}
	if (err_out)
		*err_out = errs;
	return 0;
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
	u8 buf[64]; u32 i, n = strlen(s);
	if (n > 30) n = 30;
	buf[0] = 2 + n * 2; buf[1] = 0x03;
	for (i = 0; i < n; i++) { buf[2 + i * 2] = s[i]; buf[3 + i * 2] = 0; }
	ep0_send(buf, buf[0], wlen);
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
		writel(0, &qh->cur_dtd);
		writel(1U, &qh->next_dtd);
		writel(0, &qh->token);
	}
	writel(0x00800080U, u_reg + CI_EPCTRL(0));
	writel((64U << 16) | (1U << 15), &qh_ptr(QH_IDX(0, 0))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(0, 1))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(1, 0))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(1, 1))->cap);
	writel((8U << 16), &qh_ptr(QH_IDX(2, 1))->cap);
	wmb();
}

static void ci_handle_setup(int *configured, int *wait_lc)
{
	u32 s0, s1; u8 bm, req; u16 wval, wlen; u8 z[2] = { 0, 0 }; int k;
	do {
		writel(readl(u_reg + CI_USBCMD) | (1U << 13), u_reg + CI_USBCMD);
		s0 = readl(&qh_ptr(0)->setup[0]);
		s1 = readl(&qh_ptr(0)->setup[1]);
	} while (!(readl(u_reg + CI_USBCMD) & (1U << 13)));
	writel(readl(u_reg + CI_USBCMD) & ~(1U << 13), u_reg + CI_USBCMD);
	writel(1U, u_reg + CI_EPSETUPSTAT);
	for (k = 2000; (readl(u_reg + CI_EPSETUPSTAT) & 1U) && k; k--)
		cpu_relax();
	bm = s0 & 0xff; req = (s0 >> 8) & 0xff; wval = (s0 >> 16) & 0xffff; wlen = (s1 >> 16) & 0xffff;
	if (bm == 0x80 && req == 0x06) {
		u8 dt = wval >> 8, di = wval & 0xff;
		if (dt == 1) ep0_send(desc_dev, sizeof(desc_dev), wlen);
		else if (dt == 2) ep0_send(desc_cfg, sizeof(desc_cfg), wlen);
		else if (dt == 3 && di == 0) ep0_send(desc_str0, sizeof(desc_str0), wlen);
		else if (dt == 3 && di == 1) ep0_send_str("Huawei-E171-NAND-RO", wlen);
		else if (dt == 3 && di == 2) ep0_send_str("E171-Backup-Stream", wlen);
		else writel(readl(u_reg + CI_EPCTRL(0)) | 0x00010001U, u_reg + CI_EPCTRL(0));
	} else if (bm == 0x00 && req == 0x05) {
		writel(((u32)(wval & 0x7f) << 25) | (1U << 24), u_reg + CI_DEVADDR);
		ep0_send(NULL, 0, 0);
	} else if (bm == 0x00 && req == 0x09) {
		*configured = wval & 0xff;
		if (*configured) {
			writel(0x00c800c8U, u_reg + CI_EPCTRL(1));
			writel(0x00cc0000U, u_reg + CI_EPCTRL(2));
			ci_prime(1, 0, OFF_BUF_EP1_OUT, 64);
		}
		ep0_send(NULL, 0, 0);
	} else if (bm == 0x80 && req == 0x08) {
		u8 c = *configured ? 1 : 0; ep0_send(&c, 1, wlen);
	} else if (bm == 0x80 && req == 0x00) {
		ep0_send(z, 2, wlen);
	} else if (bm == 0x21 && req == 0x20) {
		if (wlen) { *wait_lc = 1; ci_prime(0, 0, OFF_BUF_EP0_OUT, wlen < 64 ? wlen : 64); }
		else ep0_send(NULL, 0, 0);
	} else if (bm == 0xa1 && req == 0x21) {
		ep0_send(line_coding, sizeof(line_coding), wlen);
	} else {
		ep0_send(NULL, 0, 0);
	}
}

static void handle_cmd(int *quit)
{
	int idx = QH_IDX(1, 0);
	struct ci_dtd __iomem *td = u_dma + 0x1000 + td_last_slot[idx] * 0x20;
	u32 rem = (readl(&td->token) >> 16) & 0x7fffU;
	u32 rx = rem <= 64 ? 64 - rem : 0;
	char in[68], out[128];

	if (rx) memcpy_fromio(in, u_dma + OFF_BUF_EP1_OUT, rx);
	in[rx] = '\0';
	memset_io(u_dma + OFF_BUF_EP1_OUT, 0, 64);
	while (rx && (in[rx - 1] == '\r' || in[rx - 1] == '\n')) in[--rx] = '\0';
	if (!rx) return;

	if (!strcmp(in, "ID")) {
		snprintf(out, sizeof(out), "NAND_ID=0x%08x ST=0x%08x CFG328=0x%08x CFG32C=0x%08x\n",
			 readl(n_reg + 0x320), readl(n_reg + 0x308),
			 readl(n_reg + 0x328), readl(n_reg + 0x32c));
		ci_ep1_send_sync(out, strlen(out));
	} else if (!strncmp(in, "DUMP ", 5)) {
		u32 start = 0, count = 0, i, errs = 0, fail = 0;
		if (sscanf(in + 5, "%u %u", &start, &count) != 2 ||
		    start >= 65536 || count == 0 || start + count > 65536) {
			ci_ep1_send_sync("ERR bad_range\n", 14);
			return;
		}
		snprintf(out, sizeof(out), "DATA %u %u\n", start, count);
		ci_ep1_send_sync(out, strlen(out));
		for (i = 0; i < count; i++) {
			u32 e = 0;
			if (nand_read_page(start + i, page_buf, &e) < 0) {
				fail++;
				memset(page_buf, 0xee, sizeof(page_buf));
			}
			errs += e;
			if (ci_ep1_send_sync(page_buf, 2048) < 0)
				break;
			if (!(i & 15))
				cond_resched();
		}
		snprintf(out, sizeof(out), "DONE start=%u count=%u ecc_err=%u fail=%u\n",
			 start, count, errs, fail);
		ci_ep1_send_sync(out, strlen(out));
	} else if (!strcmp(in, "QUIT")) {
		ci_ep1_send_sync("BYE_WDT_RESET\n", 14);
		*quit = 1;
	} else {
		ci_ep1_send_sync("ERR unknown_cmd\n", 16);
	}
}

static int __init e171_nand_backup_init(void)
{
	unsigned long deadline;
	int configured = 0, wait_lc = 0, quit = 0;
	u32 orig_portsc, loop = 0;

	u_reg = ioremap(HSUSB0_PHYS, 0x1000);
	u_dma = ioremap(USB_DMA_PHYS, USB_DMA_SIZE);
	n_reg = ioremap(NAND_PHYS, 0x1000);
	v_reg = ioremap(VIC_PHYS, 0x1000);
	if (!u_reg || !u_dma || !n_reg || !v_reg) {
		pr_err("e171-nandbk: ioremap failed\n");
		return -ENOMEM;
	}
	orig_portsc = readl(u_reg + CI_PORTSC1);
	writel(0, u_reg + CI_USBINTR);
	writel(0, u_reg + CI_USBCMD);
	mdelay(50);
	writel(2U, u_reg + CI_USBCMD);
	deadline = jiffies + msecs_to_jiffies(200);
	while ((readl(u_reg + CI_USBCMD) & 2U) && time_before(jiffies, deadline))
		cpu_relax();

	memset_io(u_dma, 0, USB_DMA_SIZE);
	writel(0x1aU, u_reg + CI_USBMODE);
	writel(USB_DMA_PHYS, u_reg + CI_EPLISTADDR);
	writel(0xffffffffU, u_reg + CI_USBSTS);
	ci_reset_eps();
	writel((orig_portsc & 0xc0000000U) | (1U << 24), u_reg + CI_PORTSC1);
	mdelay(150);
	writel(1U, u_reg + CI_USBCMD);

	deadline = jiffies + msecs_to_jiffies(600000); /* 10 min safety cap */
	while (time_before(jiffies, deadline) && !quit) {
		u32 sts = readl(u_reg + CI_USBSTS);
		if (sts & (1U << 6)) {
			writel(1U << 6, u_reg + CI_USBSTS);
			configured = 0; wait_lc = 0; ci_reset_eps();
		}
		if (readl(u_reg + CI_EPSETUPSTAT) & 1U)
			ci_handle_setup(&configured, &wait_lc);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(0)) {
			writel(EP_BIT_OUT(0), u_reg + CI_EPCOMPLETE);
			if (wait_lc) {
				memcpy_fromio(line_coding, u_dma + OFF_BUF_EP0_OUT, 7);
				wait_lc = 0; ep0_send(NULL, 0, 0);
			}
		}
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(0))
			writel(EP_BIT_IN(0), u_reg + CI_EPCOMPLETE);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(1))
			writel(EP_BIT_IN(1), u_reg + CI_EPCOMPLETE);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(1)) {
			writel(EP_BIT_OUT(1), u_reg + CI_EPCOMPLETE);
			handle_cmd(&quit);
			if (!quit)
				ci_prime(1, 0, OFF_BUF_EP1_OUT, 64);
		}
		udelay(100);
		if (!(++loop & 63))
			cond_resched();
	}
	if (quit) msleep(150);
	writel(0, u_reg + CI_USBCMD);
	local_irq_disable();
	for (;;) cpu_relax();
	return 0;
}
late_initcall(e171_nand_backup_init);
