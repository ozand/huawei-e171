// SPDX-License-Identifier: GPL-2.0-only
/*
 * Persistent ChipIdea/tdi_4x USB CDC-ACM console (0525:a4a7) for Huawei E171.
 * Stage 7: keeps Stage-6 SH/PING/UNAME/SDSTAT/REBOOT commands and adds
 * chunked JSON transport (BOT_CLR / BOT_APP / BOT_RUN / BOT_GET) over 64 B EP1 OUT.
 */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/kthread.h>
#include <linux/miscdevice.h>
#include <linux/printk.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/utsname.h>
#include <linux/wait.h>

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
#define OFF_BUF_EP1_OUT		0x2200
#define OFF_BUF_EP1_IN		0x3000 /* dedicated 4 KiB page */
#define EP1_IN_MAX		2048U
#define BOT_REQ_MAX		65536U
#define BOT_RESP_MAX		16384U
#define BOT_GET_CHUNK		512U

struct ci_qh { u32 cap, cur_dtd, next_dtd, token, buf[5], rsvd, setup[2]; };
struct ci_dtd { u32 next_dtd, token, buf[5], rsvd; };

static const u8 desc_dev[18] = {
	18, 0x01, 0x00, 0x02, 0x02, 0x00, 0x00, 64,
	0x25, 0x05, 0xa7, 0xa4, 0x00, 0x01, 1, 2, 0, 1
};
static const u8 desc_cfg[67] = {
	9, 0x02, 67, 0x00, 2, 1, 0, 0x80, 50,
	9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
	5, 0x24, 0x00, 0x10, 0x01, 5, 0x24, 0x01, 0x00, 0x01,
	4, 0x24, 0x02, 0x02, 5, 0x24, 0x06, 0x00, 0x01,
	7, 0x05, 0x82, 0x03, 8, 0x00, 16,
	9, 0x04, 1, 0, 2, 0x0a, 0x00, 0x00, 0,
	7, 0x05, 0x01, 0x02, 64, 0x00, 0,
	7, 0x05, 0x81, 0x02, 64, 0x00, 0
};
static const u8 desc_str0[4] = { 4, 0x03, 0x09, 0x04 };
static const char str_mfg[] = "Huawei-E171-Linux";
static const char str_prd[] = "Linux-6.1.119-E171-RT";
static u8 line_coding[7] = { 0x00, 0xc2, 0x01, 0x00, 0, 0, 8 };

static void __iomem *u_reg, *u_dma, *clk_reg;
static u32 td_seq[6];
static int td_last_slot[6];

static DECLARE_WAIT_QUEUE_HEAD(cmd_wq);
static char sh_req[BOT_REQ_MAX + 16];
static char sh_resp[BOT_RESP_MAX + 1];
static char bot_req[BOT_REQ_MAX + 1];
static char bot_resp[BOT_RESP_MAX + 1];
static u32 bot_req_len, bot_resp_len, sh_req_len, sh_resp_len;
static int sh_pending, sh_done, sd_ready;

static ssize_t e171cmd_read(struct file *f, char __user *ub, size_t cnt, loff_t *p)
{
	size_t n;
	if (wait_event_interruptible(cmd_wq, sh_pending))
		return -ERESTARTSYS;
	n = sh_req_len;
	if (n > cnt) n = cnt;
	if (copy_to_user(ub, sh_req, n))
		return -EFAULT;
	sh_pending = 0;
	return n;
}

static ssize_t e171cmd_write(struct file *f, const char __user *ub, size_t cnt, loff_t *p)
{
	char tmp[8];
	if (cnt == 4 && !copy_from_user(tmp, ub, 4) && !strncmp(tmp, "SD=", 3)) {
		sd_ready = (tmp[3] == '1');
		return 4;
	}
	if (sh_resp_len + cnt > BOT_RESP_MAX)
		cnt = BOT_RESP_MAX - sh_resp_len;
	if (cnt && copy_from_user(sh_resp + sh_resp_len, ub, cnt))
		return -EFAULT;
	sh_resp_len += cnt;
	sh_resp[sh_resp_len] = '\0';
	sh_done = 1;
	return cnt ? cnt : 1;
}

static const struct file_operations e171cmd_fops = {
	.owner = THIS_MODULE,
	.read = e171cmd_read,
	.write = e171cmd_write,
};
static struct miscdevice e171cmd_dev = { .minor = 121, .name = "e171cmd", .fops = &e171cmd_fops };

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
	writel(0x00800080U, u_reg + CI_EPCTRL(0));
	writel((64U << 16) | (1U << 15), &qh_ptr(QH_IDX(0, 0))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(0, 1))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(1, 0))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(1, 1))->cap);
	writel((8U << 16), &qh_ptr(QH_IDX(2, 1))->cap);
	wmb();
}

static int ci_handle_setup(int *configured, int *wait_lc)
{
	u32 s0, s1;
	u8 bm, req, z[2] = { 0, 0 };
	u16 wval, wlen;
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
	wval = (s0 >> 16) & 0xffff; wlen = (s1 >> 16) & 0xffff;
	if (bm == 0x80 && req == 0x06) {
		u8 dt = wval >> 8, di = wval & 0xff;
		if (dt == 1) ep0_send(desc_dev, sizeof(desc_dev), wlen);
		else if (dt == 2) ep0_send(desc_cfg, sizeof(desc_cfg), wlen);
		else if (dt == 3 && di == 0) ep0_send(desc_str0, sizeof(desc_str0), wlen);
		else if (dt == 3 && di == 1) ep0_send_str(str_mfg, wlen);
		else if (dt == 3 && di == 2) ep0_send_str(str_prd, wlen);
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
	} else if (bm == 0x21 && req == 0x22) {
		ep0_send(NULL, 0, 0);
	} else {
		ep0_send((bm & 0x80) ? z : NULL, 0, 0);
	}
	return 0;
}

static void ci_send_bytes(const void *data, u32 n)
{
	if (n > EP1_IN_MAX) n = EP1_IN_MAX;
	if (n) memcpy_toio(u_dma + OFF_BUF_EP1_IN, data, n);
	ci_prime(1, 1, OFF_BUF_EP1_IN, n);
}

static void ci_send_reply(const char *msg)
{
	ci_send_bytes(msg, strlen(msg));
}

static int parse_u32(const char *s, u32 *out)
{
	u32 v = 0;
	if (!s || *s < '0' || *s > '9') return -1;
	while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
	*out = v;
	return 0;
}

static int mmio_ro_allowed(u32 addr, u32 nwords)
{
	u32 end;
	if ((addr & 3U) || !nwords || nwords > 16U)
		return 0;
	end = addr + nwords * 4U - 1U;
	if (end < addr)
		return 0;
	if (addr >= 0x80000000U && end <= 0x8000003fU) return 1; /* CLK_REGIME */
	if (addr >= 0x800000e4U && end <= 0x800000ebU) return 1; /* APP_PLL_E4_E8 */
	if (addr >= 0x80000494U && end <= 0x80000497U) return 1; /* APP_SSBI_DONE */
	if (addr >= 0x90005000U && end <= 0x9000503fU) return 1; /* MDSP_CLK */
	if (addr >= 0x90005048U && end <= 0x90005057U) return 1; /* MDSP_CLK_48 */
	if (addr >= 0x900050e4U && end <= 0x900050ebU) return 1; /* TCXO_PLL */
	if (addr >= 0x80000900U && end <= 0x80000943U) return 1; /* TLMM_0900 */
	if (addr >= 0x84004400U && end <= 0x84004447U) return 1; /* TLMM_8400 */
	if (addr >= 0x80005000U && end <= 0x8000501fU) return 1; /* APP_SSBI0 */
	if (addr >= 0x80005300U && end <= 0x800053ffU) return 1; /* MAOINT */
	if (addr >= 0x90005580U && end <= 0x9000561fU) return 1; /* MODEM_SSBI */
	if (addr >= 0x70c00000U && end <= 0x70c0000fU) return 1; /* QDSP4000_CTL */
	if (addr >= 0x91c00000U && end <= 0x91c0000fU) return 1; /* MDSP_CTL */
	return 0;
}

static int ssbi1_wait_rdy(void __iomem *b)
{
	int k;
	for (k = 0; k < 100; k++) {
		if (!(readl(b + 0x48) & 1U)) return 0; /* 0x900055c8 BUSY */
		udelay(1);
	}
	return 1;
}

static int ssbi1_wait_done(void __iomem *b)
{
	int k;
	for (k = 0; k < 100; k++) {
		if ((readl(b + 0x94) & 0x08U) == 0x08U) return 0; /* 0x90005614 */
		udelay(1);
	}
	return 1;
}

static int ssbi1_rd(void __iomem *b, u8 reg, u8 *out)
{
	if (ssbi1_wait_rdy(b)) return -1;
	writel(0x08U, b + 0x90); /* 0x90005610 */
	writel(0x08U, b + 0x8c); /* 0x9000560c */
	writel(((u32)reg << 16) | 0x01000000U, b + 0x38); /* 0x900055b8 */
	if (ssbi1_wait_done(b)) return -2;
	*out = (u8)readl(b + 0x44); /* 0x900055c4 */
	return 0;
}

static int ssbi1_wr(void __iomem *b, u8 reg, u8 val)
{
	if (ssbi1_wait_rdy(b)) return -1;
	writel(0x08U, b + 0x90);
	writel(0x08U, b + 0x8c);
	writel(((u32)reg << 16) | (u32)val, b + 0x38);
	return ssbi1_wait_done(b) ? -2 : 0;
}

static int app_ssbi0_rd(void __iomem *s, void __iomem *v, u8 reg, u8 *out)
{
	int k;
	for (k = 0; k < 100 && (readl(s + 0x14) & 1U); k++) udelay(1);
	if (k == 100) return -1;
	writel(0x0fU, v + 0x20); /* 0x80000420 clear done */
	writel(((u32)reg << 16) | 0x01000000U, s + 0x08); /* 0x80005008 CMD */
	for (k = 0; k < 100 && !(readl(v + 0x94) & 0x0fU); k++) udelay(1);
	if (k == 100) return -2;
	*out = (u8)readl(s + 0x10); /* 0x80005010 RD_DATA */
	return 0;
}

static void run_ssbi_inst(u32 which, char *out, int out_sz)
{
	int k, kr;
	u32 r0, b0, d0, b1, d1, r2, b2, d2;
	if (which == 0) {
		void __iomem *s = ioremap(0x80005000UL, 0x20);
		void __iomem *v = ioremap(0x80000400UL, 0xa0);
		if (!s || !v) {
			if (s) iounmap(s);
			if (v) iounmap(v);
			snprintf(out, out_sz, "ERR_IOREMAP_INST0\r\n");
			return;
		}
		r0 = readl(s + 0x10); b0 = readl(s + 0x14); d0 = readl(v + 0x94);
		for (kr = 0; kr < 100 && (readl(s + 0x14) & 1U); kr++) udelay(1);
		writel(0x0fU, v + 0x20);
		b1 = readl(s + 0x14); d1 = readl(v + 0x94);
		writel(0x01020000U, s + 0x08);
		for (k = 0; k < 100 && !(readl(v + 0x94) & 0x0fU); k++) udelay(1);
		r2 = readl(s + 0x10); b2 = readl(s + 0x14); d2 = readl(v + 0x94);
		iounmap(v); iounmap(s);
		snprintf(out, out_sz,
			 "INST0 kr=%d k=%d r=%08x->%08x b=%08x/%08x/%08x d=%08x/%08x/%08x\r\n",
			 kr, k, r0, r2, b0, b1, b2, d0, d1, d2);
	} else {
		void __iomem *b = ioremap(0x90005580UL, 0xa0);
		u32 s_00, s_04, s_08, s_0c, s_18, s_600, s_604;
		if (!b) { snprintf(out, out_sz, "ERR_IOREMAP_INST1\r\n"); return; }
		s_00 = readl(b + 0x28); s_04 = readl(b + 0x2c); s_08 = readl(b + 0x30);
		s_0c = readl(b + 0x34); s_18 = readl(b + 0x40);
		s_600 = readl(b + 0x80); s_604 = readl(b + 0x84);
		writel(1U, b + 0x28); writel(1U, b + 0x2c); writel(1U, b + 0x34);
		writel(0x00008015U, b + 0x30); writel(0x000014e5U, b + 0x40);
		writel(0U, b + 0x80); writel(s_604 | 0x02U, b + 0x84);
		r0 = readl(b + 0x44); b0 = readl(b + 0x48); d0 = readl(b + 0x94);
		for (kr = 0; kr < 100 && (readl(b + 0x48) & 1U); kr++) udelay(1);
		writel(0x08U, b + 0x90);
		writel(0x08U, b + 0x8c);
		b1 = readl(b + 0x48); d1 = readl(b + 0x94);
		writel(0x01510000U, b + 0x38);
		for (k = 0; k < 100 && (readl(b + 0x94) & 0x08U) != 0x08U; k++) udelay(1);
		r2 = readl(b + 0x44); b2 = readl(b + 0x48); d2 = readl(b + 0x94);
		writel(s_604, b + 0x84); writel(s_600, b + 0x80); writel(s_18, b + 0x40);
		writel(s_0c, b + 0x34); writel(s_08, b + 0x30);
		writel(s_04, b + 0x2c); writel(s_00, b + 0x28);
		iounmap(b);
		snprintf(out, out_sz,
			 "INST1 kr=%d k=%d r=%08x->%08x b=%08x/%08x/%08x d=%08x/%08x/%08x\r\n",
			 kr, k, r0, r2, b0, b1, b2, d0, d1, d2);
	}
}

static void run_clk04_test(u32 val, char *out, int out_sz)
{
	void __iomem *c = ioremap(0x90005000UL, 0x10);
	u32 orig, applied, restored;
	char sub[160];
	if (!c) { snprintf(out, out_sz, "ERR_IOREMAP_CLK04\r\n"); return; }
	orig = readl(c + 0x04);
	writel(val & 3U, c + 0x04);
	udelay(10);
	applied = readl(c + 0x04);
	run_ssbi_inst(1, sub, sizeof(sub));
	writel(orig, c + 0x04);
	restored = readl(c + 0x04);
	iounmap(c);
	snprintf(out, out_sz, "CLK04 orig=%08x wr=%08x rb=%08x rest=%08x %s",
		 orig, val & 3U, applied, restored, sub);
}

static void run_diag28(u32 do_init, char *out, int out_sz)
{
	void __iomem *s = ioremap(0x80005000UL, 0x20);
	void __iomem *v = ioremap(0x80000400UL, 0xa0);
	void __iomem *b = ioremap(0x90005580UL, 0xa0);
	u8 p01 = 0, p02 = 0, p2b = 0;
	u8 a94 = 0, a00 = 0, a0e = 0, b94 = 0, b00 = 0, b0e = 0, b30 = 0, b78 = 0, b51 = 0;
	int rp1, rp2, rp2b, ra94, ra00, ra0e, w18a, w18b, wff, rb94, rb00, rb0e, rb30, rb78, rb51;
	u32 s_00, s_04, s_08, s_0c, s_18, s_600, s_604;
	if (!s || !v || !b) {
		if (s) iounmap(s);
		if (v) iounmap(v);
		if (b) iounmap(b);
		snprintf(out, out_sz, "ERR_IOREMAP_D28\r\n");
		return;
	}
	/* 1. PMIC on App SSBI ch=0 @ 0x80005000 (read-only) */
	if (do_init) {
		writel(1U, s + 0x04);
		writel(0x00008015U, s + 0x00);
		writel(0x0fU, v + 0x50);
	}
	rp2 = app_ssbi0_rd(s, v, 0x02, &p02);
	rp1 = app_ssbi0_rd(s, v, 0x01, &p01);
	rp2b = app_ssbi0_rd(s, v, 0x2b, &p2b);

	/* 2. RTR6285 on Modem SSBI ch=1 @ 0x900055a8 */
	s_00 = readl(b + 0x28); s_04 = readl(b + 0x2c); s_08 = readl(b + 0x30);
	s_0c = readl(b + 0x34); s_18 = readl(b + 0x40);
	s_600 = readl(b + 0x80); s_604 = readl(b + 0x84);
	writel(1U, b + 0x28); writel(1U, b + 0x2c); writel(1U, b + 0x34);
	writel(0x00008015U, b + 0x30); writel(0x000014e5U, b + 0x40);
	writel(0U, b + 0x80); writel(s_604 | 0x02U, b + 0x84);

	ra94 = ssbi1_rd(b, 0x94, &a94);
	ra00 = ssbi1_rd(b, 0x00, &a00);
	ra0e = ssbi1_rd(b, 0x0e, &a0e);
	w18a = ssbi1_wr(b, 0x18, 0x01); udelay(6);
	w18b = ssbi1_wr(b, 0x18, 0x01);
	wff  = ssbi1_wr(b, 0xff, 0x00);
	rb94 = ssbi1_rd(b, 0x94, &b94);
	rb00 = ssbi1_rd(b, 0x00, &b00);
	rb0e = ssbi1_rd(b, 0x0e, &b0e);
	rb30 = ssbi1_rd(b, 0x30, &b30);
	rb78 = ssbi1_rd(b, 0x78, &b78);
	rb51 = ssbi1_rd(b, 0x51, &b51);

	writel(s_604, b + 0x84); writel(s_600, b + 0x80); writel(s_18, b + 0x40);
	writel(s_0c, b + 0x34); writel(s_08, b + 0x30);
	writel(s_04, b + 0x2c); writel(s_00, b + 0x28);
	iounmap(b); iounmap(v); iounmap(s);
	snprintf(out, out_sz,
		 "D28 i=%u PMIC(02=%d:%02x,01=%d:%02x,2b=%d:%02x) "
		 "PRE(94=%d:%02x,00=%d:%02x,0e=%d:%02x) "
		 "W(%d,%d,%d) POST(94=%d:%02x,00=%d:%02x,0e=%d:%02x,30=%d:%02x,78=%d:%02x,51=%d:%02x)\r\n",
		 do_init, rp2, p02, rp1, p01, rp2b, p2b,
		 ra94, a94, ra00, a00, ra0e, a0e,
		 w18a, w18b, wff, rb94, b94, rb00, b00, rb0e, b0e, rb30, b30, rb78, b78, rb51, b51);
}

static void run_rtr_probe(u32 mode, char *out, int out_sz)
{
	void __iomem *b = ioremap(0x90005580UL, 0xa0);
	u32 s_00, s_04, s_08, s_0c, s_18, s_600, s_604;
	u8 v51 = 0, vfc = 0, v4f = 0, v51b = 0;
	int r51, rfc, r4f, w1 = 0, w2 = 0, r51b = 0, w3 = 0, w4 = 0;
	u32 st_done, st_busy;
	if (!b) { snprintf(out, out_sz, "ERR_IOREMAP_SSBI\r\n"); return; }

	s_00 = readl(b + 0x28); s_04 = readl(b + 0x2c); s_08 = readl(b + 0x30);
	s_0c = readl(b + 0x34); s_18 = readl(b + 0x40);
	s_600 = readl(b + 0x80); s_604 = readl(b + 0x84);

	if (mode >= 2) {
		writel(1U, b + 0x28); writel(1U, b + 0x2c); writel(1U, b + 0x34);
		writel(0x00018001U, b + 0x30);
		writel(0x00008015U, b + 0x30);
		writel(0x000014e5U, b + 0x40);
		writel(0U, b + 0x80);
	}
	writel(s_604 | 0x02U, b + 0x84); /* enable ch=1 SSBI mux */

	r51 = ssbi1_rd(b, 0x51, &v51);
	rfc = ssbi1_rd(b, 0xfc, &vfc);
	r4f = ssbi1_rd(b, 0x4f, &v4f);
	if (mode == 1 || mode == 3) {
		u8 fc_orig = rfc ? 0 : vfc;
		u8 f4_orig = r4f ? 0 : v4f;
		w1 = ssbi1_wr(b, 0xfc, fc_orig | 0x04U);
		udelay(25);
		w2 = ssbi1_wr(b, 0x4f, 0x52U);
		udelay(66);
		r51b = ssbi1_rd(b, 0x51, &v51b);
		w3 = ssbi1_wr(b, 0x4f, f4_orig);
		w4 = ssbi1_wr(b, 0xfc, fc_orig);
	}
	st_busy = readl(b + 0x48);
	st_done = readl(b + 0x94);

	writel(s_604, b + 0x84);
	if (mode >= 2) {
		writel(s_600, b + 0x80); writel(s_18, b + 0x40);
		writel(s_0c, b + 0x34); writel(s_08, b + 0x30);
		writel(s_04, b + 0x2c); writel(s_00, b + 0x28);
	}
	iounmap(b);
	snprintf(out, out_sz,
		 "RTR m=%u mux0=%08x r51=%d:%02x rfc=%d:%02x r4f=%d:%02x "
		 "seq=%d,%d,%d:%02x,%d,%d busy=%08x done=%08x\r\n",
		 mode, s_604, r51, v51, rfc, vfc, r4f, v4f,
		 w1, w2, r51b, v51b, w3, w4, st_busy, st_done);
}

static int parse_hex_u32(const char *s, u32 *out, const char **rest)
{
	u32 v = 0;
	int digits = 0;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
	while (*s) {
		u32 d;
		if (*s >= '0' && *s <= '9') d = *s - '0';
		else if (*s >= 'a' && *s <= 'f') d = 10 + (*s - 'a');
		else if (*s >= 'A' && *s <= 'F') d = 10 + (*s - 'A');
		else break;
		v = (v << 4) | d;
		digits++;
		s++;
	}
	if (!digits) return -1;
	*out = v;
	if (rest) *rest = s;
	return 0;
}

static char s7_out[EP1_IN_MAX + 1];

static int run_cmd_bridge(const char *prefix, const char *body, u32 body_len, u32 timeout_ms)
{
	unsigned long t0 = jiffies;
	u32 plen = prefix ? strlen(prefix) : 0;
	if (plen + body_len > sizeof(sh_req) - 1) return -1;
	if (plen) memcpy(sh_req, prefix, plen);
	if (body_len) memcpy(sh_req + plen, body, body_len);
	sh_req_len = plen + body_len;
	sh_req[sh_req_len] = '\0';
	sh_resp_len = 0; sh_resp[0] = '\0'; sh_done = 0; sh_pending = 1;
	wake_up_interruptible(&cmd_wq);
	while (!sh_done && time_before(jiffies, t0 + msecs_to_jiffies(timeout_ms)))
		msleep(10);
	return sh_done ? 0 : -2;
}

static int ci_handle_ep1_out(int *quit)
{
	int idx = QH_IDX(1, 0);
	struct ci_dtd __iomem *td = u_dma + 0x1000 + td_last_slot[idx] * 0x20;
	u32 rem = (readl(&td->token) >> 16) & 0x7fffU;
	u32 rx = rem <= 64 ? 64 - rem : 0;
	char in[68];

	if (rx) memcpy_fromio(in, u_dma + OFF_BUF_EP1_OUT, rx);
	in[rx] = '\0';
	memset_io(u_dma + OFF_BUF_EP1_OUT, 0, 64);
	while (rx && (in[rx - 1] == '\r' || in[rx - 1] == '\n')) in[--rx] = '\0';
	if (!rx) return 0;

	if (!strcmp(in, "BOT_CLR") || !strcmp(in, "BUF_CLR")) {
		bot_req_len = 0; bot_req[0] = '\0';
		snprintf(s7_out, sizeof(s7_out), "BUF_OK 0\r\n");
	} else if (!strncmp(in, "BOT_APP ", 8) || !strncmp(in, "BUF_APP ", 8)) {
		u32 clen = rx - 8;
		if (bot_req_len + clen > BOT_REQ_MAX) {
			snprintf(s7_out, sizeof(s7_out), "ERR_BUF_FULL\r\n");
		} else {
			memcpy(bot_req + bot_req_len, in + 8, clen);
			bot_req_len += clen; bot_req[bot_req_len] = '\0';
			snprintf(s7_out, sizeof(s7_out), "BUF_OK %u\r\n", bot_req_len);
		}
	} else if (!strncmp(in, "BUF_PUT ", 8) || !strncmp(in, "BUF_PUT64 ", 10)) {
		int is64 = !strncmp(in, "BUF_PUT64 ", 10);
		const char *path = in + (is64 ? 10 : 8);
		char pfx[160];
		int rc;
		snprintf(pfx, sizeof(pfx), "%s:%s\n", is64 ? "PUT64" : "PUT", path);
		rc = run_cmd_bridge(pfx, bot_req, bot_req_len, 10000);
		if (rc != 0) snprintf(s7_out, sizeof(s7_out), "ERR_PUT_TIMEOUT rc=%d\r\n", rc);
		else snprintf(s7_out, sizeof(s7_out), "%s", sh_resp);
	} else if (!strcmp(in, "BOT_RUN") || !strcmp(in, "RT_RUN") || !strcmp(in, "MCP_RUN") || !strcmp(in, "MCPC_RUN")) {
		const char *pfx = !strcmp(in, "RT_RUN") ? "RUN:" : (!strcmp(in, "MCP_RUN") ? "MCP:" : (!strcmp(in, "MCPC_RUN") ? "MCPC:" : "BOT:"));
		int rc = run_cmd_bridge(pfx, bot_req, bot_req_len, 30000);
		if (rc != 0) {
			snprintf(s7_out, sizeof(s7_out), "ERR_RT_TIMEOUT rc=%d\r\n", rc);
		} else {
			memcpy(bot_resp, sh_resp, sh_resp_len);
			bot_resp_len = sh_resp_len; bot_resp[bot_resp_len] = '\0';
			snprintf(s7_out, sizeof(s7_out), "RT_LEN %u\r\n", bot_resp_len);
		}
	} else if (!strncmp(in, "BOT_GET ", 8) || !strncmp(in, "RT_GET ", 7)) {
		u32 off = 0, n;
		const char *arg = !strncmp(in, "RT_GET ", 7) ? in + 7 : in + 8;
		if (parse_u32(arg, &off) || off > bot_resp_len) {
			snprintf(s7_out, sizeof(s7_out), "ERR_RT_OFF\r\n");
		} else {
			n = bot_resp_len - off;
			if (n > BOT_GET_CHUNK) n = BOT_GET_CHUNK;
			ci_send_bytes(bot_resp + off, n);
			return 1;
		}
	} else if (!strcmp(in, "INFO") || !strcmp(in, "LIST")) {
		int rc = run_cmd_bridge(NULL, in, rx, 10000);
		if (rc != 0) snprintf(s7_out, sizeof(s7_out), "ERR_RT_TIMEOUT rc=%d\r\n", rc);
		else {
			memcpy(bot_resp, sh_resp, sh_resp_len);
			bot_resp_len = sh_resp_len; bot_resp[bot_resp_len] = '\0';
			snprintf(s7_out, sizeof(s7_out), "RT_LEN %u\r\n", bot_resp_len);
		}
	} else if (!strncmp(in, "RUN ", 4)) {
		int rc = run_cmd_bridge("RUN:", in + 4, rx - 4, 30000);
		if (rc != 0) snprintf(s7_out, sizeof(s7_out), "ERR_RT_TIMEOUT rc=%d\r\n", rc);
		else {
			memcpy(bot_resp, sh_resp, sh_resp_len);
			bot_resp_len = sh_resp_len; bot_resp[bot_resp_len] = '\0';
			snprintf(s7_out, sizeof(s7_out), "RT_LEN %u\r\n", bot_resp_len);
		}
	} else if (!strcmp(in, "PING")) {
		snprintf(s7_out, sizeof(s7_out), "PONG Linux %s %s jiffies=%lu\r\n",
			 init_uts_ns.name.release, init_uts_ns.name.machine, jiffies);
	} else if (!strcmp(in, "UNAME")) {
		snprintf(s7_out, sizeof(s7_out), "%s %s %s\r\n",
			 init_uts_ns.name.sysname, init_uts_ns.name.release, init_uts_ns.name.machine);
	} else if (!strncmp(in, "ECHO ", 5)) {
		snprintf(s7_out, sizeof(s7_out), "ECHO_OK %s\r\n", in + 5);
	} else if (!strcmp(in, "SDSTAT")) {
		snprintf(s7_out, sizeof(s7_out), "SDROOT=%s\r\n", sd_ready ? "READY" : "ABSENT");
	} else if (!strncmp(in, "SH ", 3)) {
		if (run_cmd_bridge(NULL, in + 3, rx - 3, 8000) != 0)
			snprintf(s7_out, sizeof(s7_out), "ERR_SH_TIMEOUT\r\n");
		else
			snprintf(s7_out, sizeof(s7_out), "%s", sh_resp);
	} else if (!strncmp(in, "MMIO ", 5)) {
		u32 addr = 0, nwords = 1, i;
		const char *rest = NULL;
		if (parse_hex_u32(in + 5, &addr, &rest)) {
			snprintf(s7_out, sizeof(s7_out), "ERR_MMIO_ADDR\r\n");
		} else {
			while (*rest == ' ') rest++;
			if (*rest && parse_u32(rest, &nwords)) nwords = 0;
			if (!mmio_ro_allowed(addr, nwords)) {
				snprintf(s7_out, sizeof(s7_out), "ERR_MMIO_DENY 0x%08x %u\r\n", addr, nwords);
			} else {
				void __iomem *p = ioremap(addr, nwords * 4U);
				if (!p) {
					snprintf(s7_out, sizeof(s7_out), "ERR_IOREMAP 0x%08x\r\n", addr);
				} else {
					int pos = snprintf(s7_out, sizeof(s7_out), "MMIO 0x%08x:", addr);
					for (i = 0; i < nwords && pos < (int)sizeof(s7_out) - 16; i++)
						pos += snprintf(s7_out + pos, sizeof(s7_out) - pos,
								" %08x", readl(p + i * 4U));
					snprintf(s7_out + pos, sizeof(s7_out) - pos, "\r\n");
					iounmap(p);
				}
			}
		}
	} else if (!strncmp(in, "CLK04_TEST ", 11)) {
		u32 cv = 0;
		if (parse_u32(in + 11, &cv) || cv > 3)
			snprintf(s7_out, sizeof(s7_out), "ERR_CLK04\r\n");
		else
			run_clk04_test(cv, s7_out, sizeof(s7_out));
	} else if (!strncmp(in, "SSBI_INST ", 10)) {
		u32 wi = 0;
		if (parse_u32(in + 10, &wi) || wi > 1)
			snprintf(s7_out, sizeof(s7_out), "ERR_INST\r\n");
		else
			run_ssbi_inst(wi, s7_out, sizeof(s7_out));
	} else if (!strncmp(in, "DIAG28 ", 7)) {
		u32 di = 0;
		if (parse_u32(in + 7, &di) || di > 1)
			snprintf(s7_out, sizeof(s7_out), "ERR_D28\r\n");
		else
			run_diag28(di, s7_out, sizeof(s7_out));
	} else if (!strncmp(in, "RTR_PROBE ", 10)) {
		u32 mode = 0;
		if (parse_u32(in + 10, &mode) || mode > 3)
			snprintf(s7_out, sizeof(s7_out), "ERR_RTR_MODE\r\n");
		else
			run_rtr_probe(mode, s7_out, sizeof(s7_out));
	} else if (!strcmp(in, "REBOOT") || !strcmp(in, "QUIT")) {
		snprintf(s7_out, sizeof(s7_out), "BYE_WDT_RESET\r\n");
		*quit = 1;
	} else {
		snprintf(s7_out, sizeof(s7_out), "ERR_CMD [%s]\r\n", in);
	}
	ci_send_reply(s7_out);
	return 1;
}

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

static int acm_thread(void *unused)
{
	unsigned long deadline;
	int configured = 0, wait_lc = 0, quit = 0;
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

	while (!quit && !kthread_should_stop()) {
		if (readl(u_reg + CI_USBSTS) & (1U << 6)) {
			writel(1U << 6, u_reg + CI_USBSTS);
			configured = 0; wait_lc = 0; ci_reset_eps();
		}
		if (readl(u_reg + CI_EPSETUPSTAT) & 1U) ci_handle_setup(&configured, &wait_lc);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(0)) {
			writel(EP_BIT_OUT(0), u_reg + CI_EPCOMPLETE);
			if (wait_lc) { memcpy_fromio(line_coding, u_dma + OFF_BUF_EP0_OUT, 7); wait_lc = 0; ep0_send(NULL, 0, 0); }
		}
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(0)) writel(EP_BIT_IN(0), u_reg + CI_EPCOMPLETE);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(1)) writel(EP_BIT_IN(1), u_reg + CI_EPCOMPLETE);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(1)) {
			writel(EP_BIT_OUT(1), u_reg + CI_EPCOMPLETE);
			ci_handle_ep1_out(&quit);
			if (!quit) ci_prime(1, 0, OFF_BUF_EP1_OUT, 64);
		}
		udelay(100);
		if (!(++loop & 63)) cond_resched();
	}
	msleep(150); writel(0, u_reg + CI_USBCMD);
	local_irq_disable();
	for (;;) cpu_relax();
	return 0;
}

static int __init e171_hsusb_s7_init(void)
{
	u_reg = ioremap(HSUSB0_PHYS, 0x1000);
	u_dma = ioremap(USB_DMA_PHYS, USB_DMA_SIZE);
	clk_reg = ioremap(SYSCLK_PHYS, 0x1000);
	if (!u_reg || !u_dma) return -ENOMEM;
	misc_register(&e171cmd_dev);
	kthread_run(acm_thread, NULL, "e171acm");
	pr_info("e171-s7: persistent CDC-ACM + chunked BOT bridge started\n");
	return 0;
}
late_initcall(e171_hsusb_s7_init);
