// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal ChipIdea / tdi_4x USB CDC-ACM device driver for Huawei E171 (MSM6290).
 * Issue #9: Live bidirectional host <-> Linux 6.1 USB console (/dev/ttyACM*).
 *
 * Uses unused reserved physical RAM at 0x01f20000 (mapped non-cacheable via
 * ioremap) for QHs, dTDs, and packet buffers -> zero ARM926 VIVT cache issues.
 * Strictly RAM-only; triggers clean WDT reset back to 12d1:1436 on exit.
 */
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/printk.h>
#include <linux/string.h>
#include <linux/utsname.h>

#define HSUSB0_PHYS	0x80002000UL
#define USB_DMA_PHYS	0x01f20000UL
#define USB_DMA_SIZE	0x00004000UL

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

/* Offsets inside USB_DMA_PHYS (0x01f20000) */
#define OFF_QH(idx)	((idx) * 0x40)		/* 0x0000..0x017f */
#define OFF_TD(idx)	(0x1000 + (idx) * 0x20)	/* 0x1000..0x10ff */
#define OFF_BUF_EP0_OUT	0x2000
#define OFF_BUF_EP0_IN	0x2100
#define OFF_BUF_EP1_OUT	0x2200
#define OFF_BUF_EP1_IN	0x2400

struct ci_qh {
	u32 cap;
	u32 cur_dtd;
	u32 next_dtd;
	u32 token;
	u32 buf[5];
	u32 rsvd;
	u32 setup[2];
};

struct ci_dtd {
	u32 next_dtd;
	u32 token;
	u32 buf[5];
	u32 rsvd;
};

/* USB 2.0 Device Descriptor: Linux-USB Serial Gadget (0525:a4a7), CDC ACM */
static const u8 desc_dev[18] = {
	18, 0x01, 0x00, 0x02, 0x02, 0x00, 0x00, 64,
	0x25, 0x05, 0xa7, 0xa4, 0x00, 0x01, 1, 2, 0, 1
};

/* Config Descriptor: IF0 (CDC Comm + EP2 IN intr 8B) + IF1 (CDC Data + EP1 OUT/IN bulk 64B) */
static const u8 desc_cfg[67] = {
	9, 0x02, 67, 0x00, 2, 1, 0, 0x80, 50,
	/* IF0: CDC Communication (Abstract Control Model) */
	9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
	5, 0x24, 0x00, 0x10, 0x01,		/* Header */
	5, 0x24, 0x01, 0x00, 0x01,		/* Call Mgmt -> IF1 */
	4, 0x24, 0x02, 0x02,			/* ACM */
	5, 0x24, 0x06, 0x00, 0x01,		/* Union IF0/IF1 */
	7, 0x05, 0x82, 0x03, 8, 0x00, 16,	/* EP2 IN Interrupt */
	/* IF1: CDC Data */
	9, 0x04, 1, 0, 2, 0x0a, 0x00, 0x00, 0,
	7, 0x05, 0x01, 0x02, 64, 0x00, 0,	/* EP1 OUT Bulk */
	7, 0x05, 0x81, 0x02, 64, 0x00, 0	/* EP1 IN Bulk */
};

static const u8 desc_str0[4] = { 4, 0x03, 0x09, 0x04 };
static const char str_mfg[] = "Huawei-E171-Linux";
static const char str_prd[] = "Linux-6.1.119-Live";
static u8 line_coding[7] = { 0x00, 0xc2, 0x01, 0x00, 0, 0, 8 }; /* 115200 8N1 */

static void __iomem *u_reg;
static void __iomem *u_dma;

static inline struct ci_qh __iomem *qh_ptr(int idx)
{
	return u_dma + OFF_QH(idx);
}

static inline struct ci_dtd __iomem *td_ptr(int idx)
{
	return u_dma + OFF_TD(idx);
}

static u32 td_seq[6];
static int td_last_slot[6];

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

	/* Wait briefly if endpoint still has a primed transfer pending */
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

	if (n > 256)
		n = 256;
	if (n)
		memcpy_toio(u_dma + OFF_BUF_EP0_IN, data, n);
	ci_prime(0, 1, OFF_BUF_EP0_IN, n);
	if (n)
		ci_prime(0, 0, OFF_BUF_EP0_OUT, 0); /* status stage ZLP */
}

static void ep0_send_str(const char *s, u32 wlen)
{
	u8 buf[64];
	u32 i, n = strlen(s);

	if (n > 30)
		n = 30;
	buf[0] = 2 + n * 2;
	buf[1] = 0x03;
	for (i = 0; i < n; i++) {
		buf[2 + i * 2] = s[i];
		buf[3 + i * 2] = 0;
	}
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
	/* EP0: maxpkt 64, IOS=1 on OUT */
	writel((64U << 16) | (1U << 15), &qh_ptr(QH_IDX(0, 0))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(0, 1))->cap);
	/* EP1: Bulk 64B (Full-Speed via PFSC=1) */
	writel((64U << 16), &qh_ptr(QH_IDX(1, 0))->cap);
	writel((64U << 16), &qh_ptr(QH_IDX(1, 1))->cap);
	/* EP2: Intr IN 8B */
	writel((8U << 16), &qh_ptr(QH_IDX(2, 1))->cap);
	wmb();
}

static int ci_handle_setup(int *configured, int *wait_line_coding)
{
	u32 s0, s1;
	u8 bm, req;
	u16 wval, wlen;
	u8 z[2] = { 0, 0 };

	/* Standard ChipIdea setup tripwire (SUTW) */
	do {
		writel(readl(u_reg + CI_USBCMD) | (1U << 13), u_reg + CI_USBCMD);
		s0 = readl(&qh_ptr(0)->setup[0]);
		s1 = readl(&qh_ptr(0)->setup[1]);
	} while (!(readl(u_reg + CI_USBCMD) & (1U << 13)));
	writel(readl(u_reg + CI_USBCMD) & ~(1U << 13), u_reg + CI_USBCMD);
	writel(1U, u_reg + CI_EPSETUPSTAT);
	{
		int k = 2000;
		while ((readl(u_reg + CI_EPSETUPSTAT) & 1U) && --k)
			cpu_relax();
	}

	bm = s0 & 0xff;
	req = (s0 >> 8) & 0xff;
	wval = (s0 >> 16) & 0xffff;
	wlen = (s1 >> 16) & 0xffff;

	if (bm == 0x80 && req == 0x06) { /* GET_DESCRIPTOR */
		u8 dtype = wval >> 8, didx = wval & 0xff;
		if (dtype == 1)
			ep0_send(desc_dev, sizeof(desc_dev), wlen);
		else if (dtype == 2)
			ep0_send(desc_cfg, sizeof(desc_cfg), wlen);
		else if (dtype == 3 && didx == 0)
			ep0_send(desc_str0, sizeof(desc_str0), wlen);
		else if (dtype == 3 && didx == 1)
			ep0_send_str(str_mfg, wlen);
		else if (dtype == 3 && didx == 2)
			ep0_send_str(str_prd, wlen);
		else
			writel(readl(u_reg + CI_EPCTRL(0)) | 0x00010001U, u_reg + CI_EPCTRL(0));
		return 0;
	}
	if (bm == 0x00 && req == 0x05) { /* SET_ADDRESS (USBADRA=1) */
		writel(((u32)(wval & 0x7f) << 25) | (1U << 24), u_reg + CI_DEVADDR);
		ep0_send(NULL, 0, 0);
		pr_info("e171-usb: SET_ADDRESS %u\n", wval & 0x7f);
		return 0;
	}
	if (bm == 0x00 && req == 0x09) { /* SET_CONFIGURATION */
		*configured = wval & 0xff;
		if (*configured) {
			/* EP1 bulk OUT/IN enabled (type=2, en=1, rst=1) */
			writel(0x00c800c8U, u_reg + CI_EPCTRL(1));
			/* EP2 intr IN enabled (type=3, en=1, rst=1) */
			writel(0x00cc0000U, u_reg + CI_EPCTRL(2));
			ci_prime(1, 0, OFF_BUF_EP1_OUT, 64);
		}
		ep0_send(NULL, 0, 0);
		pr_info("e171-usb: SET_CONFIGURATION %d\n", *configured);
		return 0;
	}
	if (bm == 0x80 && req == 0x08) { /* GET_CONFIGURATION */
		u8 c = *configured ? 1 : 0;
		ep0_send(&c, 1, wlen);
		return 0;
	}
	if (bm == 0x80 && req == 0x00) { /* GET_STATUS */
		ep0_send(z, 2, wlen);
		return 0;
	}
	if (bm == 0x21 && req == 0x20) { /* CDC SET_LINE_CODING */
		if (wlen) {
			*wait_line_coding = 1;
			ci_prime(0, 0, OFF_BUF_EP0_OUT, wlen < 64 ? wlen : 64);
		} else {
			ep0_send(NULL, 0, 0);
		}
		return 0;
	}
	if (bm == 0xa1 && req == 0x21) { /* CDC GET_LINE_CODING */
		ep0_send(line_coding, sizeof(line_coding), wlen);
		return 0;
	}
	if (bm == 0x21 && req == 0x22) { /* CDC SET_CONTROL_LINE_STATE */
		ep0_send(NULL, 0, 0);
		pr_info("e171-usb: DTR/RTS wval=0x%04x\n", wval);
		return 0;
	}
	if ((bm & 0x80) == 0)
		ep0_send(NULL, 0, 0);
	else
		ep0_send(z, 0, 0);
	return 0;
}

static void ci_send_reply(const char *msg)
{
	u32 n = strlen(msg);
	if (n > 200)
		n = 200;
	memcpy_toio(u_dma + OFF_BUF_EP1_IN, msg, n);
	ci_prime(1, 1, OFF_BUF_EP1_IN, n);
}

static int ci_handle_ep1_out(int *quit)
{
	int idx = QH_IDX(1, 0);
	struct ci_dtd __iomem *td = u_dma + 0x1000 + td_last_slot[idx] * 0x20;
	u32 tok = readl(&td->token);
	u32 rem = (tok >> 16) & 0x7fffU;
	u32 rx = rem <= 64 ? 64 - rem : 0;
	char in[68], out[192];

	if (rx)
		memcpy_fromio(in, u_dma + OFF_BUF_EP1_OUT, rx);
	in[rx] = '\0';
	memset_io(u_dma + OFF_BUF_EP1_OUT, 0, 64);
	while (rx && (in[rx - 1] == '\r' || in[rx - 1] == '\n'))
		in[--rx] = '\0';
	if (!rx)
		return 0;
	pr_info("e171-usb: RX [%s]\n", in);
	if (!strcmp(in, "PING")) {
		snprintf(out, sizeof(out), "PONG Linux %s %s jiffies=%lu\r\n",
			 init_uts_ns.name.release, init_uts_ns.name.machine, jiffies);
	} else if (!strcmp(in, "UNAME")) {
		snprintf(out, sizeof(out), "%s %s %s\r\n",
			 init_uts_ns.name.sysname, init_uts_ns.name.release,
			 init_uts_ns.name.machine);
	} else if (!strncmp(in, "ECHO ", 5)) {
		snprintf(out, sizeof(out), "ECHO_OK %s\r\n", in + 5);
	} else if (!strcmp(in, "QUIT")) {
		snprintf(out, sizeof(out), "BYE_WDT_RESET\r\n");
		*quit = 1;
	} else {
		snprintf(out, sizeof(out), "OK cmd=[%s] (try PING|UNAME|ECHO|QUIT)\r\n", in);
	}
	ci_send_reply(out);
	return 1;
}

static int __init e171_hsusb_live_init(void)
{
	unsigned long deadline;
	int configured = 0, wait_lc = 0, quit = 0, resets = 0, cmds = 0;
	u32 orig_portsc, loop = 0;

	u_reg = ioremap(HSUSB0_PHYS, 0x1000);
	u_dma = ioremap(USB_DMA_PHYS, USB_DMA_SIZE);
	if (!u_reg || !u_dma) {
		pr_err("e171-usb: ioremap failed\n");
		return -ENOMEM;
	}
	orig_portsc = readl(u_reg + CI_PORTSC1);
	pr_info("e171-usb: starting ChipIdea CDC-ACM 0525:a4a7 (ID=0x%08x PORTSC1=0x%08x)\n",
		readl(u_reg + 0x000), orig_portsc);

	/* Soft disconnect & controller reset */
	writel(0, u_reg + CI_USBINTR);
	writel(0, u_reg + CI_USBCMD);
	mdelay(50);
	writel(2U, u_reg + CI_USBCMD);
	deadline = jiffies + msecs_to_jiffies(200);
	while ((readl(u_reg + CI_USBCMD) & 2U) && time_before(jiffies, deadline))
		cpu_relax();

	memset_io(u_dma, 0, USB_DMA_SIZE);
	writel(0x1aU, u_reg + CI_USBMODE); /* Device, SLOM=1, SDIS=1 */
	writel(USB_DMA_PHYS, u_reg + CI_EPLISTADDR);
	writel(0xffffffffU, u_reg + CI_USBSTS);
	ci_reset_eps();

	/* Preserve ULPI PTS bits (0xc0000000) and force Full-Speed (PFSC=bit 24) */
	writel((orig_portsc & 0xc0000000U) | (1U << 24), u_reg + CI_PORTSC1);
	mdelay(150);
	writel(1U, u_reg + CI_USBCMD); /* RS=1 */
	pr_info("e171-usb: attached PORTSC1=0x%08x, polling 45s...\n",
		readl(u_reg + CI_PORTSC1));

	deadline = jiffies + msecs_to_jiffies(45000);
	while (time_before(jiffies, deadline) && !quit) {
		u32 sts = readl(u_reg + CI_USBSTS);
		if (sts & (1U << 6)) { /* URI: USB bus reset */
			writel(1U << 6, u_reg + CI_USBSTS);
			configured = 0;
			wait_lc = 0;
			ci_reset_eps();
			resets++;
		}
		if (readl(u_reg + CI_EPSETUPSTAT) & 1U)
			ci_handle_setup(&configured, &wait_lc);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(0)) {
			writel(EP_BIT_OUT(0), u_reg + CI_EPCOMPLETE);
			if (wait_lc) {
				memcpy_fromio(line_coding, u_dma + OFF_BUF_EP0_OUT, 7);
				wait_lc = 0;
				ep0_send(NULL, 0, 0);
			}
		}
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(0))
			writel(EP_BIT_IN(0), u_reg + CI_EPCOMPLETE);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_IN(1))
			writel(EP_BIT_IN(1), u_reg + CI_EPCOMPLETE);
		if (readl(u_reg + CI_EPCOMPLETE) & EP_BIT_OUT(1)) {
			writel(EP_BIT_OUT(1), u_reg + CI_EPCOMPLETE);
			cmds += ci_handle_ep1_out(&quit);
			if (!quit)
				ci_prime(1, 0, OFF_BUF_EP1_OUT, 64);
		}
		udelay(100);
		if (!(++loop & 63))
			cond_resched();
	}
	if (quit)
		msleep(150); /* let BYE_WDT_RESET reach host */
	pr_info("e171-usb: done resets=%d cmds=%d quit=%d -> WDT reset to 12d1:1436\n",
		resets, cmds, quit);

	/* Clean detach + stop petting WDT -> OEMSBL hardware reboot to 12d1:1436 */
	writel(0, u_reg + CI_USBCMD);
	local_irq_disable();
	for (;;)
		cpu_relax();
	return 0;
}
late_initcall(e171_hsusb_live_init);
