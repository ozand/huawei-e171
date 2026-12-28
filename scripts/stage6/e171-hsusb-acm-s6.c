// SPDX-License-Identifier: GPL-2.0-only
/*
 * Persistent ChipIdea/tdi_4x USB CDC-ACM console (0525:a4a7) for Huawei E171.
 * Stage 6: RAM-testable 0:AMSS candidate with:
 *  - OEMSBL-matched cold HSUSB0/ULPI init (runs only when PTS == 0)
 *  - Read-only ULPI PHY snapshot (regs 0x00..0x17 + 0x31)
 *  - /dev/e171cmd bridge to PID 1 for SH <cmd> (BusyBox on microSD)
 *  - Strictly guarded AMSS helpers (blk 32..165, writes DISARMED by default)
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
#define NAND_PHYS		0x60000000UL
#define VIC_PHYS		0x80000400UL
#define USB_DMA_PHYS		0x01f20000UL
#define USB_DMA_SIZE		0x00004000UL

#define AMSS_BLK_MIN		32U
#define AMSS_BLK_MAX		166U /* exclusive: blk 32..165 */
#define AMSS_PAGE_MIN		(AMSS_BLK_MIN * 64U)
#define AMSS_PAGE_MAX		(AMSS_BLK_MAX * 64U)
#define E171_AMSS_ALLOW_WRITE	0
#ifndef E171_FORCE_COLD_INIT
#define E171_FORCE_COLD_INIT	0
#endif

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
#define CI_EPSTAT		0x1b8
#define CI_EPCOMPLETE		0x1bc
#define CI_EPCTRL(n)		(0x1c0 + ((n) * 4))

#define EP_BIT_OUT(n)		(1U << (n))
#define EP_BIT_IN(n)		(1U << (16 + (n)))
#define QH_IDX(ep, in)		(((ep) * 2) + ((in) ? 1 : 0))
#define OFF_QH(idx)		((idx) * 0x40)
#define OFF_BUF_EP0_OUT		0x2000
#define OFF_BUF_EP0_IN		0x2100
#define OFF_BUF_EP1_OUT		0x2200
#define OFF_BUF_EP1_IN		0x2400
#define EP1_IN_MAX		1800U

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
static const char str_prd[] = "Linux-6.1.119-Stage6";
static u8 line_coding[7] = { 0x00, 0xc2, 0x01, 0x00, 0, 0, 8 };

static void __iomem *u_reg, *u_dma, *clk_reg, *n_reg, *v_reg;
static u32 td_seq[6], orig_portsc, orig_clk0c, orig_a68;
static int td_last_slot[6], cold_inited;
static u8 ulpi_snap[24], ulpi_r31;

static DECLARE_WAIT_QUEUE_HEAD(cmd_wq);
static char sh_req[128], sh_resp[1600];
static int sh_pending, sh_done, sd_ready;
static u32 sh_resp_len;

static int ulpi_read_reg(u8 reg, u8 *val)
{
	int k = 50000;
	writel(0x40000000U | ((u32)reg << 16), u_reg + CI_ULPIVIEW);
	while ((readl(u_reg + CI_ULPIVIEW) & 0x40000000U) && --k)
		cpu_relax();
	if (!k)
		return -1;
	*val = (u8)((readl(u_reg + CI_ULPIVIEW) >> 8) & 0xffU);
	return 0;
}

static int ulpi_write_reg(u8 reg, u8 val)
{
	int k = 50000;
	writel(0x60000000U | ((u32)reg << 16) | val, u_reg + CI_ULPIVIEW);
	while ((readl(u_reg + CI_ULPIVIEW) & 0x40000000U) && --k)
		cpu_relax();
	return k ? 0 : -1;
}

/* Matches OEMSBL 0x21f80..0x2211c & 0x363c0/0x36504 for cold 0:AMSS boot */
static void e171_hsusb_cold_init(void)
{
	u8 v = 0;
	int i;
	if (!clk_reg)
		return;
	cold_inited = 1;
	/* Match OEMSBL 0x363f0/0x364e0/0x36534/0x36610 exactly:
	 * ID 19 (bit 15 = 0x8000): assert then release reset
	 * ID 21 (bit 17 = 0x20000): disable (clear [31:17]) then enable */
	writel((readl(clk_reg + 0x00c) & 0x00037fffU) | 0x00008000U, clk_reg + 0x00c);
	writel(readl(clk_reg + 0x00c) & 0x0001ffffU, clk_reg + 0x00c);
	mdelay(1);
	writel((readl(clk_reg + 0x00c) & 0x0001ffffU) | 0x00020000U, clk_reg + 0x00c);
	writel(readl(clk_reg + 0x00c) & 0x00037fffU, clk_reg + 0x00c);
	writel(0x80000000U, u_reg + CI_PORTSC1);
	writel(readl(clk_reg + 0xa68) & 0x1fU, clk_reg + 0xa68);
	if (ulpi_read_reg(0x06, &v) == 0)
		ulpi_write_reg(0x06, v | 0x40U);
	writel(readl(clk_reg + 0x00c) & 0x0001ffffU, clk_reg + 0x00c);
	mdelay(1);
	writel((readl(clk_reg + 0x00c) & 0x0001ffffU) | 0x00020000U, clk_reg + 0x00c);
	mdelay(1);
	for (i = 0; i < 10 && ulpi_read_reg(0x15, &v) != 0; i++) {
		writel(readl(clk_reg + 0x00c) & 0x0001ffffU, clk_reg + 0x00c);
		mdelay(1);
		writel((readl(clk_reg + 0x00c) & 0x0001ffffU) | 0x00020000U, clk_reg + 0x00c);
		mdelay(1);
	}
}

static u32 simple_crc32(const u8 *buf, u32 len)
{
	u32 crc = 0xffffffffU, i, j;
	for (i = 0; i < len; i++) {
		crc ^= buf[i];
		for (j = 0; j < 8; j++)
			crc = (crc & 1U) ? ((crc >> 1) ^ 0xedb88320U) : (crc >> 1);
	}
	return ~crc;
}

static int nand_wait_op(void)
{
	int k;
	for (k = 0; k < 20000; k++) {
		if (readl(v_reg + 0x88) & 2U) {
			writel(2U, v_reg + 0x14);
			return 0;
		}
		udelay(2);
	}
	writel(2U, v_reg + 0x14);
	return -1;
}

static int nand_read_page_2k(u32 page_idx, u8 *out, u32 *last_st)
{
	u32 s, w, st = 0;
	if (!n_reg || !v_reg)
		return -1;
	writel(page_idx << 9, n_reg + 0x300);
	for (s = 0; s < 4; s++) {
		writel(2U, v_reg + 0x14);
		writel(1U, n_reg + 0x304);
		if (nand_wait_op() != 0)
			return -2;
		st = readl(n_reg + 0x308);
		if (st & 0x08U) {
			if (last_st) *last_st = st;
			return -3;
		}
		for (w = 0; w < 128; w++) {
			u32 val = readl(n_reg + (w * 4));
			memcpy(out + s * 512 + w * 4, &val, 4);
		}
	}
	if (last_st) *last_st = st;
	return 0;
}

static ssize_t e171cmd_read(struct file *f, char __user *ub, size_t cnt, loff_t *p)
{
	size_t n;
	if (wait_event_interruptible(cmd_wq, sh_pending))
		return -ERESTARTSYS;
	n = strlen(sh_req);
	if (n > cnt) n = cnt;
	if (copy_to_user(ub, sh_req, n))
		return -EFAULT;
	sh_pending = 0;
	return n;
}

static ssize_t e171cmd_write(struct file *f, const char __user *ub, size_t cnt, loff_t *p)
{
	char tmp[64];
	if (cnt == 4 && !copy_from_user(tmp, ub, 4) && !strncmp(tmp, "SD=", 3)) {
		sd_ready = (tmp[3] == '1');
		return 4;
	}
	if (cnt > sizeof(sh_resp) - 1) cnt = sizeof(sh_resp) - 1;
	if (sh_resp_len + cnt > sizeof(sh_resp) - 1)
		cnt = sizeof(sh_resp) - 1 - sh_resp_len;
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

static struct miscdevice e171cmd_dev = {
	.minor = 121,
	.name = "e171cmd",
	.fops = &e171cmd_fops,
};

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
	buf[0] = 2 + n * 2;
	buf[1] = 0x03;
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
	while ((readl(u_reg + CI_EPSETUPSTAT) & 1U) && --k)
		cpu_relax();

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

static void ci_send_reply(const char *msg)
{
	u32 n = strlen(msg);
	if (n > EP1_IN_MAX) n = EP1_IN_MAX;
	memcpy_toio(u_dma + OFF_BUF_EP1_IN, msg, n);
	ci_prime(1, 1, OFF_BUF_EP1_IN, n);
}

static int parse_u32(const char *s, u32 *out)
{
	u32 v = 0;
	if (!s || !*s) return -1;
	while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
	*out = v;
	return 0;
}

static char s6_out[1700];
static u8 s6_page[2048];

static int ci_handle_ep1_out(int *quit)
{
	int idx = QH_IDX(1, 0), pos = 0, i;
	struct ci_dtd __iomem *td = u_dma + 0x1000 + td_last_slot[idx] * 0x20;
	u32 rem = (readl(&td->token) >> 16) & 0x7fffU;
	u32 rx = rem <= 64 ? 64 - rem : 0;
	char in[68];

	if (rx) memcpy_fromio(in, u_dma + OFF_BUF_EP1_OUT, rx);
	in[rx] = '\0';
	memset_io(u_dma + OFF_BUF_EP1_OUT, 0, 64);
	while (rx && (in[rx - 1] == '\r' || in[rx - 1] == '\n')) in[--rx] = '\0';
	if (!rx) return 0;

	if (!strcmp(in, "PING")) {
		snprintf(s6_out, sizeof(s6_out), "PONG Linux %s %s jiffies=%lu\r\n",
			 init_uts_ns.name.release, init_uts_ns.name.machine, jiffies);
	} else if (!strcmp(in, "UNAME")) {
		snprintf(s6_out, sizeof(s6_out), "%s %s %s\r\n",
			 init_uts_ns.name.sysname, init_uts_ns.name.release, init_uts_ns.name.machine);
	} else if (!strncmp(in, "ECHO ", 5)) {
		snprintf(s6_out, sizeof(s6_out), "ECHO_OK %s\r\n", in + 5);
	} else if (!strcmp(in, "SDSTAT")) {
		snprintf(s6_out, sizeof(s6_out), "SDROOT=%s\r\n", sd_ready ? "READY" : "ABSENT");
	} else if (!strcmp(in, "ULPI")) {
		pos += snprintf(s6_out + pos, sizeof(s6_out) - pos,
				"PORTSC1=0x%08x CLK0C=0x%08x A68=0x%08x COLD=%d R31=0x%02x ULPI=",
				orig_portsc, orig_clk0c, orig_a68, cold_inited, ulpi_r31);
		for (i = 0; i < 24 && pos + 4 < (int)sizeof(s6_out); i++)
			pos += snprintf(s6_out + pos, sizeof(s6_out) - pos, "%02x", ulpi_snap[i]);
		snprintf(s6_out + pos, sizeof(s6_out) - pos, "\r\n");
	} else if (!strcmp(in, "AMSS_INFO")) {
		snprintf(s6_out, sizeof(s6_out),
			 "ID=0x%08x ST=0x%08x CFG328=0x%08x BLK=%u..%u PAGE=%u..%u WRITE=%s\r\n",
			 n_reg ? readl(n_reg + 0x320) : 0, n_reg ? readl(n_reg + 0x308) : 0,
			 n_reg ? readl(n_reg + 0x328) : 0, AMSS_BLK_MIN, AMSS_BLK_MAX - 1,
			 AMSS_PAGE_MIN, AMSS_PAGE_MAX - 1,
			 E171_AMSS_ALLOW_WRITE ? "ARMED" : "DISARMED");
	} else if (!strncmp(in, "AMSS_READ_PAGE ", 15)) {
		u32 pg = 0, st = 0; int rc;
		if (parse_u32(in + 15, &pg) || pg < AMSS_PAGE_MIN || pg >= AMSS_PAGE_MAX) {
			snprintf(s6_out, sizeof(s6_out), "ERR_BOUNDS page=%u\r\n", pg);
		} else if ((rc = nand_read_page_2k(pg, s6_page, &st)) != 0) {
			snprintf(s6_out, sizeof(s6_out), "ERR_READ rc=%d st=0x%08x\r\n", rc, st);
		} else {
			pos += snprintf(s6_out + pos, sizeof(s6_out) - pos,
					"PAGE=%u CRC32=0x%08x ST=0x%08x HEAD=", pg, simple_crc32(s6_page, 2048), st);
			for (i = 0; i < 16; i++)
				pos += snprintf(s6_out + pos, sizeof(s6_out) - pos, "%02x", s6_page[i]);
			snprintf(s6_out + pos, sizeof(s6_out) - pos, "\r\n");
		}
	} else if (!strncmp(in, "AMSS_ERASE ", 11)) {
		u32 blk = 0;
		if (parse_u32(in + 11, &blk) || blk < AMSS_BLK_MIN || blk >= AMSS_BLK_MAX)
			snprintf(s6_out, sizeof(s6_out), "ERR_BOUNDS blk=%u\r\n", blk);
		else if (!E171_AMSS_ALLOW_WRITE)
			snprintf(s6_out, sizeof(s6_out), "ERR_DISARMED blk=%u\r\n", blk);
		else
			snprintf(s6_out, sizeof(s6_out), "ERR_UNIMPL\r\n");
	} else if (!strncmp(in, "AMSS_WRITE_PAGE ", 16)) {
		u32 pg = 0;
		if (parse_u32(in + 16, &pg) || pg < AMSS_PAGE_MIN || pg >= AMSS_PAGE_MAX)
			snprintf(s6_out, sizeof(s6_out), "ERR_BOUNDS page=%u\r\n", pg);
		else if (!E171_AMSS_ALLOW_WRITE)
			snprintf(s6_out, sizeof(s6_out), "ERR_DISARMED page=%u\r\n", pg);
		else
			snprintf(s6_out, sizeof(s6_out), "ERR_UNIMPL\r\n");
	} else if (!strncmp(in, "SH ", 3)) {
		unsigned long t0 = jiffies;
		snprintf(sh_req, sizeof(sh_req), "%s", in + 3);
		sh_resp_len = 0; sh_resp[0] = '\0'; sh_done = 0; sh_pending = 1;
		wake_up_interruptible(&cmd_wq);
		while (!sh_done && time_before(jiffies, t0 + msecs_to_jiffies(4000)))
			msleep(10);
		if (!sh_done) snprintf(s6_out, sizeof(s6_out), "ERR_SH_TIMEOUT\r\n");
		else snprintf(s6_out, sizeof(s6_out), "%s", sh_resp);
	} else if (!strcmp(in, "REBOOT") || !strcmp(in, "QUIT")) {
		snprintf(s6_out, sizeof(s6_out), "BYE_WDT_RESET\r\n");
		*quit = 1;
	} else {
		snprintf(s6_out, sizeof(s6_out), "ERR_CMD [%s]\r\n", in);
	}
	ci_send_reply(s6_out);
	return 1;
}

static int acm_thread(void *unused)
{
	unsigned long deadline;
	int configured = 0, wait_lc = 0, quit = 0, i;
	u32 loop = 0;

	orig_portsc = readl(u_reg + CI_PORTSC1);
	orig_clk0c = clk_reg ? readl(clk_reg + 0x00c) : 0;
	orig_a68 = clk_reg ? readl(clk_reg + 0xa68) : 0;

	/* Only run cold HSUSB0/ULPI clock init if OEMSBL didn't already set PTS,
	 * or when explicitly forced for RAM cold-init validation. */
	if (E171_FORCE_COLD_INIT || !(orig_portsc & 0xc0000000U)) {
		if (E171_FORCE_COLD_INIT) {
			/* Simulate cold state: stop HSUSB0, clear PORTSC1, disable clk 21/19 */
			writel(0, u_reg + CI_USBINTR);
			writel(0, u_reg + CI_USBCMD);
			writel(0, u_reg + CI_PORTSC1);
			if (clk_reg) {
				writel((readl(clk_reg + 0x00c) & 0x00037fffU) | 0x00008000U, clk_reg + 0x00c);
				writel(readl(clk_reg + 0x00c) & 0x0001ffffU, clk_reg + 0x00c);
			}
			mdelay(5);
		}
		e171_hsusb_cold_init();
	}

	writel(0, u_reg + CI_USBINTR);
	writel(0, u_reg + CI_USBCMD);
	mdelay(50);
	writel(2U, u_reg + CI_USBCMD);
	deadline = jiffies + msecs_to_jiffies(200);
	while ((readl(u_reg + CI_USBCMD) & 2U) && time_before(jiffies, deadline))
		cpu_relax();

	/* Dummy read to wake/sync ULPI viewport, then snapshot regs 0x00..0x17 + 0x31 */
	{
		u8 dummy = 0;
		ulpi_read_reg(0x00, &dummy);
		mdelay(1);
	}
	for (i = 0; i < 24; i++)
		ulpi_read_reg((u8)i, &ulpi_snap[i]);
	ulpi_read_reg(0x31, &ulpi_r31);

	memset_io(u_dma, 0, USB_DMA_SIZE);
	writel(0x1aU, u_reg + CI_USBMODE);
	writel(USB_DMA_PHYS, u_reg + CI_EPLISTADDR);
	writel(0xffffffffU, u_reg + CI_USBSTS);
	ci_reset_eps();
	writel((readl(u_reg + CI_PORTSC1) & 0xc0000000U) | (1U << 24), u_reg + CI_PORTSC1);
	mdelay(150);
	writel(1U, u_reg + CI_USBCMD);

	/* Persistent service loop (45s failsafe ONLY in forced cold-init test) */
	deadline = jiffies + msecs_to_jiffies(45000);
	while (!quit && !kthread_should_stop() &&
	       (!E171_FORCE_COLD_INIT || time_before(jiffies, deadline))) {
		if (readl(u_reg + CI_USBSTS) & (1U << 6)) {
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
			ci_handle_ep1_out(&quit);
			if (!quit) ci_prime(1, 0, OFF_BUF_EP1_OUT, 64);
		}
		udelay(100);
		if (!(++loop & 63)) cond_resched();
	}
	msleep(150);
	writel(0, u_reg + CI_USBCMD);
	local_irq_disable();
	for (;;) cpu_relax();
	return 0;
}

static int __init e171_hsusb_s6_init(void)
{
	u_reg = ioremap(HSUSB0_PHYS, 0x1000);
	u_dma = ioremap(USB_DMA_PHYS, USB_DMA_SIZE);
	clk_reg = ioremap(SYSCLK_PHYS, 0x1000);
	n_reg = ioremap(NAND_PHYS, 0x1000);
	v_reg = ioremap(VIC_PHYS, 0x1000);
	if (!u_reg || !u_dma)
		return -ENOMEM;
	misc_register(&e171cmd_dev);
	kthread_run(acm_thread, NULL, "e171acm");
	pr_info("e171-s6: persistent CDC-ACM started (AMSS writes DISARMED)\n");
	return 0;
}
late_initcall(e171_hsusb_s6_init);
