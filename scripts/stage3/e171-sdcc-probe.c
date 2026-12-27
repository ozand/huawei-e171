// SPDX-License-Identifier: GPL-2.0-only
/*
 * Read-only MSM6290 SDCC0 (PL180) probe for Huawei E171 Stage 3 (Issue #5).
 * Initializes an inserted microSD card in 1-bit polling mode and reads
 * sector 2 (byte offset 0x400, ext2/ext3/ext4 superblock) without writing.
 */
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>

#define SDCC_BASE		0x50000000UL
#define CLK_BASE		0x80000000UL
#define CLK_GATES		0x004U
#define SDCC0_MD		0x0f4U
#define SDCC0_NS		0x0f8U
#define TLMM_PIN		0x920U
#define TLMM_CFG		0x924U
#define TLMM_PULL_24_31		0xab8U
#define TLMM_PULL_32_39		0xabcU
#define TLMM_PULL_96_103	0xadcU
#define WDT_PET			0x8000540cUL

#define MCI_POWER		0x000U
#define MCI_CLOCK		0x004U
#define MCI_ARGUMENT		0x008U
#define MCI_COMMAND		0x00cU
#define MCI_RESP0		0x014U
#define MCI_DATATIMER		0x024U
#define MCI_DATALENGTH		0x028U
#define MCI_DATACTRL		0x02cU
#define MCI_STATUS		0x034U
#define MCI_CLEAR		0x038U
#define MCI_FIFO		0x080U

#define MCI_CLK_EN		(BIT(8) | BIT(12) | BIT(15))
#define MCI_CMD_RESP		BIT(6)
#define MCI_CMD_LONG		BIT(7)
#define MCI_CMD_EN		BIT(10)
#define MCI_CMD_DATA		BIT(12)
#define MCI_STAT_CRC		BIT(0)
#define MCI_STAT_TMO		BIT(2)
#define MCI_STAT_RESP_END	BIT(6)
#define MCI_STAT_SENT		BIT(7)
#define MCI_STAT_DATA_END	BIT(8)
#define MCI_STAT_RX_AVAIL	BIT(21)
#define MCI_DATA_ERRS		(BIT(1) | BIT(3) | BIT(4) | BIT(5) | BIT(9))
#define MCI_CLEAR_ALL		0x7ffU

static void __iomem *g_sd, *g_clk, *g_wdt;

static inline void pet(void)
{
	if (g_wdt)
		writel_relaxed(1, g_wdt);
}

static void tlmm_mux(u32 gpio, u32 fn)
{
	writel_relaxed(gpio, g_clk + TLMM_PIN);
	wmb();
	writel_relaxed(fn << 2, g_clk + TLMM_CFG);
	wmb();
}

static void tlmm_pull(u32 off, u32 mask, u32 val)
{
	u32 v = (readl_relaxed(g_clk + off) & ~mask) | val;
	writel_relaxed(v, g_clk + off);
	wmb();
}

static int sd_cmd(u32 op, u32 arg, int rtype, u32 *r0, u32 *st_out)
{
	unsigned long dl = jiffies + msecs_to_jiffies(250);
	u32 c = (op & 0x3fU) | MCI_CMD_EN, want = MCI_STAT_SENT, st = 0;

	if (rtype) {
		c |= MCI_CMD_RESP;
		want = MCI_STAT_RESP_END;
		if (rtype == 2)
			c |= MCI_CMD_LONG;
		if (rtype == 3)
			c |= MCI_CMD_DATA;
	}
	writel_relaxed(0, g_sd + MCI_COMMAND);
	writel_relaxed(MCI_CLEAR_ALL, g_sd + MCI_CLEAR);
	writel_relaxed(arg, g_sd + MCI_ARGUMENT);
	wmb();
	writel_relaxed(c, g_sd + MCI_COMMAND);
	wmb();
	do {
		st = readl_relaxed(g_sd + MCI_STATUS);
		if (st & (MCI_STAT_TMO | MCI_STAT_CRC))
			break;
		if (st & want)
			break;
		pet();
		cpu_relax();
	} while (!time_after(jiffies, dl));
	if (r0)
		*r0 = readl_relaxed(g_sd + MCI_RESP0);
	if (st_out)
		*st_out = st;
	writel_relaxed(st & (MCI_STAT_CRC | MCI_STAT_TMO |
			     MCI_STAT_RESP_END | MCI_STAT_SENT),
		       g_sd + MCI_CLEAR);
	if (st & MCI_STAT_TMO)
		return -ETIMEDOUT;
	if ((st & MCI_STAT_CRC) && rtype != 41)
		return -EILSEQ;
	return ((st & want) || (rtype == 41 && (st & MCI_STAT_CRC))) ? 0 : -ETIMEDOUT;
}

static int sd_read_sec(u32 addr, u8 *buf)
{
	unsigned long dl = jiffies + msecs_to_jiffies(1000);
	u32 got = 0, st = 0, r0 = 0;
	int err;

	writel_relaxed(0, g_sd + MCI_DATACTRL);
	writel_relaxed(MCI_CLEAR_ALL, g_sd + MCI_CLEAR);
	writel_relaxed(0xffffffffU, g_sd + MCI_DATATIMER);
	writel_relaxed(512, g_sd + MCI_DATALENGTH);
	wmb();
	writel_relaxed((512U << 4) | BIT(1) | BIT(0), g_sd + MCI_DATACTRL);
	wmb();
	err = sd_cmd(17, addr, 3, &r0, &st);
	if (err) {
		pr_info("e171-sd: CMD17 addr=0x%x err=%d st=0x%x\n", addr, err, st);
		goto out;
	}
	while (got < 512 && !time_after(jiffies, dl)) {
		st = readl_relaxed(g_sd + MCI_STATUS);
		if (st & MCI_DATA_ERRS) {
			err = -EIO;
			break;
		}
		if (st & MCI_STAT_RX_AVAIL) {
			u32 w = readl_relaxed(g_sd + MCI_FIFO);
			buf[got++] = w & 0xff;
			buf[got++] = (w >> 8) & 0xff;
			buf[got++] = (w >> 16) & 0xff;
			buf[got++] = (w >> 24) & 0xff;
		} else {
			pet();
			cpu_relax();
		}
	}
	if (!err && got != 512)
		err = -ETIMEDOUT;
	if (!err) {
		dl = jiffies + msecs_to_jiffies(250);
		do {
			st = readl_relaxed(g_sd + MCI_STATUS);
			if (st & (MCI_STAT_DATA_END | MCI_DATA_ERRS))
				break;
			pet();
			cpu_relax();
		} while (!time_after(jiffies, dl));
	}
	if (err)
		pr_info("e171-sd: read fail err=%d got=%u st=0x%x\n", err, got, st);
out:
	writel_relaxed(0, g_sd + MCI_DATACTRL);
	writel_relaxed(MCI_CLEAR_ALL, g_sd + MCI_CLEAR);
	return err;
}

static int __init e171_sdcc_probe_init(void)
{
	static u8 sb[512];
	u32 gates, orig_p24, orig_p32, orig_p96, orig_out4, orig_oe4;
	u32 r0 = 0, st = 0, rca = 0, ccs = 0, i;
	int err;

	g_sd = ioremap(SDCC_BASE, 0x1000);
	g_clk = ioremap(CLK_BASE, 0x1000);
	g_wdt = ioremap(WDT_PET, 4);
	if (!g_sd || !g_clk)
		return -ENOMEM;

	orig_p24 = readl_relaxed(g_clk + TLMM_PULL_24_31);
	orig_p32 = readl_relaxed(g_clk + TLMM_PULL_32_39);
	orig_p96 = readl_relaxed(g_clk + TLMM_PULL_96_103);
	orig_out4 = readl_relaxed(g_clk + 0x908);
	orig_oe4 = readl_relaxed(g_clk + 0x918);
	gates = readl_relaxed(g_clk + CLK_GATES);

	pr_info("e171-sd: orig p24=%08x p32=%08x p96=%08x out4=%08x oe4=%08x\n",
		orig_p24, orig_p32, orig_p96, orig_out4, orig_oe4);
	pr_info("e171-sd: pre-pwr in0=%08x in1=%08x in4=%08x in5=%08x g=%08x\n",
		readl_relaxed(g_clk + 0x934), readl_relaxed(g_clk + 0x938),
		readl_relaxed(g_clk + 0x93c), readl_relaxed(g_clk + 0x940), gates);

	/* AMSS GROUP 0xb (SDCC0): g31=fn3/p1, g30,32=fn3/p7, g99..101=fn1/p7 */
	tlmm_pull(TLMM_PULL_24_31, GENMASK(31, 24), 0x17000000U);
	tlmm_pull(TLMM_PULL_32_39, GENMASK(3, 0), 0x00000007U);
	tlmm_pull(TLMM_PULL_96_103, GENMASK(23, 12), 0x00777000U);
	tlmm_mux(31, 3); tlmm_mux(30, 3); tlmm_mux(32, 3);
	tlmm_mux(99, 1); tlmm_mux(100, 1); tlmm_mux(101, 1);

	/* AMSS VREG_MMC (0x12) -> signal 0x15b -> GPIO 83 (bank 4 bit 16) HIGH */
	tlmm_mux(83, 0);
	writel_relaxed(orig_out4 | BIT(16), g_clk + 0x908);
	writel_relaxed(orig_oe4 | BIT(16), g_clk + 0x918);
	wmb();
	mdelay(25);
	pr_info("e171-sd: vreg-on out4=%08x oe4=%08x in0=%08x in1=%08x in4=%08x in5=%08x\n",
		readl_relaxed(g_clk + 0x908), readl_relaxed(g_clk + 0x918),
		readl_relaxed(g_clk + 0x934), readl_relaxed(g_clk + 0x938),
		readl_relaxed(g_clk + 0x93c), readl_relaxed(g_clk + 0x940));

	/* AMSS sdc1_clk[5]: 16 MHz -> div=19 gives 400 kHz */
	writel_relaxed(0x0002fff0U, g_clk + SDCC0_MD);
	writel_relaxed(0xfff20114U, g_clk + SDCC0_NS);
	writel_relaxed(gates & ~(BIT(7) | BIT(8)), g_clk + CLK_GATES);
	wmb();
	writel_relaxed(0, g_sd + MCI_COMMAND);
	writel_relaxed(0, g_sd + MCI_DATACTRL);
	writel_relaxed(MCI_CLEAR_ALL, g_sd + MCI_CLEAR);
	writel_relaxed(0x02, g_sd + MCI_POWER); /* PWR_UP */
	writel_relaxed(19 | MCI_CLK_EN, g_sd + MCI_CLOCK); /* 400 kHz */
	wmb();
	mdelay(4);
	writel_relaxed(0x03 | BIT(7), g_sd + MCI_POWER); /* PWR_ON | ROD */
	wmb();
	mdelay(10);

	pr_info("e171-sd: ctrl pwr=0x%x ck=0x%x st=0x%x md=0x%x ns=0x%x g=0x%x\n",
		readl_relaxed(g_sd + MCI_POWER), readl_relaxed(g_sd + MCI_CLOCK),
		readl_relaxed(g_sd + MCI_STATUS), readl_relaxed(g_clk + SDCC0_MD),
		readl_relaxed(g_clk + SDCC0_NS), readl_relaxed(g_clk + CLK_GATES));
	sd_cmd(0, 0, 0, NULL, &st);
	pr_info("e171-sd: CMD0 st=0x%x\n", st);
	mdelay(5);
	err = sd_cmd(8, 0x000001aaU, 1, &r0, &st);
	pr_info("e171-sd: CMD8(ROD=1) err=%d rc=%u r0=0x%x st=0x%x\n",
		err, readl_relaxed(g_sd + 0x10), r0, st);
	writel_relaxed(0x03, g_sd + MCI_POWER);
	wmb();
	mdelay(5);
	sd_cmd(0, 0, 0, NULL, &st);
	mdelay(5);
	err = sd_cmd(8, 0x000001aaU, 1, &r0, &st);
	pr_info("e171-sd: CMD8(ROD=0) err=%d rc=%u r0=0x%x st=0x%x\n",
		err, readl_relaxed(g_sd + 0x10), r0, st);
	err = sd_cmd(55, 0, 1, &r0, &st);
	pr_info("e171-sd: CMD55 err=%d rc=%u r0=0x%x st=0x%x\n",
		err, readl_relaxed(g_sd + 0x10), r0, st);
	for (i = 0; i < 40; i++) {
		sd_cmd(55, 0, 1, &r0, &st);
		err = sd_cmd(41, 0x40ff8000U, 41, &r0, &st);
		if (!err && (r0 & BIT(31))) {
			ccs = !!(r0 & BIT(30));
			break;
		}
		pet();
		mdelay(25);
	}
	pr_info("e171-sd: ACMD41 tries=%u err=%d ocr=0x%x ccs=%u\n", i, err, r0, ccs);
	if (err || !(r0 & BIT(31)))
		goto done;
	err = sd_cmd(2, 0, 2, &r0, &st);
	pr_info("e171-sd: CMD2 err=%d cid0=0x%x r1=0x%x r2=0x%x r3=0x%x\n",
		err, r0, readl_relaxed(g_sd + 0x18),
		readl_relaxed(g_sd + 0x1c), readl_relaxed(g_sd + 0x20));
	err = sd_cmd(3, 0, 1, &r0, &st);
	rca = r0 >> 16;
	pr_info("e171-sd: CMD3 err=%d rca=0x%x\n", err, rca);
	err = sd_cmd(7, rca << 16, 1, &r0, &st);
	pr_info("e171-sd: CMD7 err=%d r0=0x%x st=0x%x\n", err, r0, st);
	err = sd_cmd(16, 512, 1, &r0, &st);
	pr_info("e171-sd: CMD16 err=%d r0=0x%x st=0x%x\n", err, r0, st);
	writel_relaxed(0x03, g_sd + MCI_POWER); /* push-pull */
	writel_relaxed(1 | MCI_CLK_EN, g_sd + MCI_CLOCK); /* 4 MHz */
	wmb();
	mdelay(2);
	err = sd_read_sec(ccs ? 2U : 1024U, sb);
	if (!err) {
		u16 magic = sb[0x38] | ((u16)sb[0x39] << 8);
		u32 blks = sb[0x04] | ((u32)sb[0x05] << 8) |
			   ((u32)sb[0x06] << 16) | ((u32)sb[0x07] << 24);
		pr_info("e171-sd: EXT3_SB magic=0x%04x blocks=%u uuid=%16phN\n",
			magic, blks, &sb[0x68]);
	}
	err = sd_read_sec(0U, sb);
	if (!err)
		pr_info("e171-sd: MBR_SIG=%02x%02x p0=%*phN\n",
			sb[510], sb[511], 16, &sb[446]);
done:
	writel_relaxed(0, g_sd + MCI_POWER);
	writel_relaxed(0, g_sd + MCI_CLOCK);
	writel_relaxed(gates, g_clk + CLK_GATES);
	writel_relaxed(orig_out4, g_clk + 0x908);
	writel_relaxed(orig_oe4, g_clk + 0x918);
	writel_relaxed(orig_p24, g_clk + TLMM_PULL_24_31);
	writel_relaxed(orig_p32, g_clk + TLMM_PULL_32_39);
	writel_relaxed(orig_p96, g_clk + TLMM_PULL_96_103);
	return 0;
}
late_initcall(e171_sdcc_probe_init);
