// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal read-only polling PL180 MMC host for Huawei E171 (MSM6290 SDCC0).
 * Uses AMSS-verified GPIO 83 (VREG_MMC), GROUP 0xb TLMM mux, and sdc1_clk[5].
 * Rejects all writes with -EROFS so Stage 3 cannot modify the microSD card.
 */
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/mmc/host.h>
#include <linux/mmc/mmc.h>
#include <linux/platform_device.h>
#include <linux/scatterlist.h>
#include <linux/string.h>

#define E171_SDCC_BASE		0x50000000UL
#define E171_CLK_BASE		0x80000000UL
#define E171_WDT_PET		0x8000540cUL
#define E171_CLK_GATES		0x004U
#define E171_SDCC0_MD		0x0f4U
#define E171_SDCC0_NS		0x0f8U
#define E171_GPIO_OUT4		0x908U
#define E171_GPIO_OE4		0x918U
#define E171_TLMM_PIN		0x920U
#define E171_TLMM_CFG		0x924U
#define E171_TLMM_P24		0xab8U
#define E171_TLMM_P32		0xabcU
#define E171_TLMM_P96		0xadcU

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
#define MCI_STAT_CMD_CRC	BIT(0)
#define MCI_STAT_CMD_TMO	BIT(2)
#define MCI_STAT_RESP_END	BIT(6)
#define MCI_STAT_CMD_SENT	BIT(7)
#define MCI_STAT_DATA_END	BIT(8)
#define MCI_STAT_RX_AVAIL	BIT(21)
#define MCI_DATA_ERRS		(BIT(1) | BIT(3) | BIT(4) | BIT(5) | BIT(9))
#define MCI_CLEAR_ALL		0x7ffU

struct e171_mmc {
	void __iomem *base;
	void __iomem *clk;
	void __iomem *wdt;
	u32 orig_gates, orig_p24, orig_p32, orig_p96, orig_out4, orig_oe4;
	u32 bounce[128];
	bool hw_restored;
};

static struct e171_mmc *g_e171_mmc;

static inline void e171_wdt(struct e171_mmc *h)
{
	if (h->wdt)
		writel_relaxed(1, h->wdt);
}

static void e171_tlmm_mux(struct e171_mmc *h, u32 gpio, u32 fn)
{
	writel_relaxed(gpio, h->clk + E171_TLMM_PIN);
	wmb();
	writel_relaxed(fn << 2, h->clk + E171_TLMM_CFG);
	wmb();
}

static void e171_tlmm_pull(struct e171_mmc *h, u32 off, u32 mask, u32 val)
{
	u32 v = (readl_relaxed(h->clk + off) & ~mask) | val;
	writel_relaxed(v, h->clk + off);
	wmb();
}

static void e171_mmc_hw_restore(struct e171_mmc *h)
{
	if (!h || h->hw_restored)
		return;
	writel_relaxed(0, h->base + MCI_POWER);
	writel_relaxed(0, h->base + MCI_CLOCK);
	writel_relaxed(h->orig_gates, h->clk + E171_CLK_GATES);
	writel_relaxed(h->orig_out4, h->clk + E171_GPIO_OUT4);
	writel_relaxed(h->orig_oe4, h->clk + E171_GPIO_OE4);
	writel_relaxed(h->orig_p24, h->clk + E171_TLMM_P24);
	writel_relaxed(h->orig_p32, h->clk + E171_TLMM_P32);
	writel_relaxed(h->orig_p96, h->clk + E171_TLMM_P96);
	wmb();
	h->hw_restored = true;
}

static int e171_mmc_send_cmd(struct e171_mmc *h, struct mmc_command *cmd,
			     bool has_data)
{
	unsigned long dl = jiffies + msecs_to_jiffies(250);
	u32 c = (cmd->opcode & 0x3fU) | MCI_CMD_EN;
	u32 want = MCI_STAT_CMD_SENT, st = 0;
	int err = 0;

	if (cmd->flags & MMC_RSP_PRESENT) {
		c |= MCI_CMD_RESP;
		want = MCI_STAT_RESP_END;
		if (cmd->flags & MMC_RSP_136)
			c |= MCI_CMD_LONG;
	}
	if (has_data)
		c |= MCI_CMD_DATA;
	writel_relaxed(0, h->base + MCI_COMMAND);
	writel_relaxed(MCI_CLEAR_ALL, h->base + MCI_CLEAR);
	writel_relaxed(cmd->arg, h->base + MCI_ARGUMENT);
	wmb();
	writel_relaxed(c, h->base + MCI_COMMAND);
	wmb();
	do {
		st = readl_relaxed(h->base + MCI_STATUS);
		if (st & (MCI_STAT_CMD_TMO | MCI_STAT_CMD_CRC | want))
			break;
		e171_wdt(h);
		cpu_relax();
	} while (!time_after(jiffies, dl));
	if (st & MCI_STAT_CMD_TMO)
		err = -ETIMEDOUT;
	else if ((st & MCI_STAT_CMD_CRC) && (cmd->flags & MMC_RSP_CRC))
		err = -EILSEQ;
	else if (!(st & (want | MCI_STAT_CMD_CRC)))
		err = -ETIMEDOUT;
	if (!err && (cmd->flags & MMC_RSP_PRESENT)) {
		cmd->resp[0] = readl_relaxed(h->base + MCI_RESP0);
		cmd->resp[1] = readl_relaxed(h->base + MCI_RESP0 + 4);
		cmd->resp[2] = readl_relaxed(h->base + MCI_RESP0 + 8);
		cmd->resp[3] = readl_relaxed(h->base + MCI_RESP0 + 12);
	}
	writel_relaxed(st & (MCI_STAT_CMD_CRC | MCI_STAT_CMD_TMO |
			     MCI_STAT_RESP_END | MCI_STAT_CMD_SENT),
		       h->base + MCI_CLEAR);
	cmd->error = err;
	return err;
}

static int e171_mmc_read_data(struct e171_mmc *h, struct mmc_data *data)
{
	unsigned long dl = jiffies + msecs_to_jiffies(1000);
	u32 size = data->blksz * data->blocks, got = 0, st = 0;
	int err = 0;

	while (got < size && !time_after(jiffies, dl)) {
		st = readl_relaxed(h->base + MCI_STATUS);
		if (st & MCI_DATA_ERRS) {
			err = (st & BIT(3)) ? -ETIMEDOUT : -EIO;
			break;
		}
		if (st & MCI_STAT_RX_AVAIL) {
			h->bounce[got >> 2] = readl_relaxed(h->base + MCI_FIFO);
			got += 4;
		} else {
			e171_wdt(h);
			cpu_relax();
		}
	}
	if (!err && got != size)
		err = -ETIMEDOUT;
	if (!err) {
		dl = jiffies + msecs_to_jiffies(250);
		do {
			st = readl_relaxed(h->base + MCI_STATUS);
			if (st & (MCI_STAT_DATA_END | MCI_DATA_ERRS))
				break;
			e171_wdt(h);
			cpu_relax();
		} while (!time_after(jiffies, dl));
		if (st & MCI_DATA_ERRS)
			err = -EIO;
	}
	writel_relaxed(0, h->base + MCI_DATACTRL);
	writel_relaxed(MCI_CLEAR_ALL, h->base + MCI_CLEAR);
	if (!err) {
		size_t n = sg_copy_from_buffer(data->sg, data->sg_len,
					       h->bounce, size);
		if (n != size)
			err = -EFAULT;
		else
			data->bytes_xfered = size;
	}
	data->error = err;
	return err;
}

static void e171_mmc_request(struct mmc_host *mmc, struct mmc_request *mrq)
{
	struct e171_mmc *h = mmc_priv(mmc);
	struct mmc_data *data = mrq->data;
	int err;

	if (data) {
		u32 size = data->blksz * data->blocks;
		if (data->flags & MMC_DATA_WRITE) {
			data->error = -EROFS;
			mrq->cmd->error = -EROFS;
			goto done;
		}
		if (!is_power_of_2(data->blksz) || data->blocks != 1 ||
		    size > sizeof(h->bounce)) {
			data->error = -EINVAL;
			mrq->cmd->error = -EINVAL;
			goto done;
		}
		writel_relaxed(0, h->base + MCI_DATACTRL);
		writel_relaxed(MCI_CLEAR_ALL, h->base + MCI_CLEAR);
		writel_relaxed(0xffffffffU, h->base + MCI_DATATIMER);
		writel_relaxed(size, h->base + MCI_DATALENGTH);
		wmb();
		writel_relaxed((data->blksz << 4) | BIT(1) | BIT(0),
			       h->base + MCI_DATACTRL);
		wmb();
	}
	err = e171_mmc_send_cmd(h, mrq->cmd, !!data);
	if (!err && data)
		err = e171_mmc_read_data(h, data);
	else if (err && data) {
		data->error = err;
		writel_relaxed(0, h->base + MCI_DATACTRL);
		writel_relaxed(MCI_CLEAR_ALL, h->base + MCI_CLEAR);
	}
	if (!err && mrq->stop)
		e171_mmc_send_cmd(h, mrq->stop, false);
done:
	mmc_request_done(mmc, mrq);
}

static void e171_mmc_set_ios(struct mmc_host *mmc, struct mmc_ios *ios)
{
	struct e171_mmc *h = mmc_priv(mmc);
	u32 pwr = 0, clk = 0;

	if (ios->power_mode == MMC_POWER_UP)
		pwr = 0x02;
	else if (ios->power_mode == MMC_POWER_ON)
		pwr = 0x03;
	if (ios->bus_mode == MMC_BUSMODE_OPENDRAIN)
		pwr |= BIT(7);
	if (ios->clock) {
		u32 target = min_t(u32, ios->clock, 4000000U);
		u32 div = DIV_ROUND_UP(16000000U, 2U * target);
		div = div ? min_t(u32, div - 1, 0x7fU) : 0;
		clk = div | MCI_CLK_EN;
	}
	writel_relaxed(pwr, h->base + MCI_POWER);
	writel_relaxed(clk, h->base + MCI_CLOCK);
	wmb();
	if (ios->power_mode != MMC_POWER_OFF)
		mdelay(2);
}

static int e171_mmc_get_ro(struct mmc_host *mmc)
{
	return 1;
}

static const struct mmc_host_ops e171_mmc_ops = {
	.request = e171_mmc_request,
	.set_ios = e171_mmc_set_ios,
	.get_ro  = e171_mmc_get_ro,
};

void e171_mmc_quiesce(void)
{
	e171_mmc_hw_restore(g_e171_mmc);
}

static int __init e171_mmc_init(void)
{
	struct platform_device *pdev;
	struct mmc_host *mmc;
	struct e171_mmc *h;
	int err;

	pdev = platform_device_register_simple("e171-sdcc0", -1, NULL, 0);
	if (IS_ERR(pdev))
		return PTR_ERR(pdev);
	mmc = mmc_alloc_host(sizeof(*h), &pdev->dev);
	if (!mmc)
		return -ENOMEM;
	h = mmc_priv(mmc);
	h->base = ioremap(E171_SDCC_BASE, 0x1000);
	h->clk = ioremap(E171_CLK_BASE, 0x1000);
	h->wdt = ioremap(E171_WDT_PET, 4);
	if (!h->base || !h->clk)
		return -ENOMEM;

	h->orig_gates = readl_relaxed(h->clk + E171_CLK_GATES);
	h->orig_p24 = readl_relaxed(h->clk + E171_TLMM_P24);
	h->orig_p32 = readl_relaxed(h->clk + E171_TLMM_P32);
	h->orig_p96 = readl_relaxed(h->clk + E171_TLMM_P96);
	h->orig_out4 = readl_relaxed(h->clk + E171_GPIO_OUT4);
	h->orig_oe4 = readl_relaxed(h->clk + E171_GPIO_OE4);

	/* AMSS GROUP 0xb (SDCC0) + VREG_MMC (GPIO 83 HIGH) + sdc1_clk[5] */
	e171_tlmm_pull(h, E171_TLMM_P24, GENMASK(31, 24), 0x17000000U);
	e171_tlmm_pull(h, E171_TLMM_P32, GENMASK(3, 0), 0x00000007U);
	e171_tlmm_pull(h, E171_TLMM_P96, GENMASK(23, 12), 0x00777000U);
	e171_tlmm_mux(h, 31, 3); e171_tlmm_mux(h, 30, 3); e171_tlmm_mux(h, 32, 3);
	e171_tlmm_mux(h, 99, 1); e171_tlmm_mux(h, 100, 1); e171_tlmm_mux(h, 101, 1);
	e171_tlmm_mux(h, 83, 0);
	writel_relaxed(h->orig_out4 | BIT(16), h->clk + E171_GPIO_OUT4);
	writel_relaxed(h->orig_oe4 | BIT(16), h->clk + E171_GPIO_OE4);
	wmb();
	mdelay(25);
	writel_relaxed(0x0002fff0U, h->clk + E171_SDCC0_MD);
	writel_relaxed(0xfff20114U, h->clk + E171_SDCC0_NS);
	writel_relaxed(h->orig_gates & ~(BIT(7) | BIT(8)), h->clk + E171_CLK_GATES);
	writel_relaxed(0, h->base + MCI_COMMAND);
	writel_relaxed(0, h->base + MCI_DATACTRL);
	writel_relaxed(MCI_CLEAR_ALL, h->base + MCI_CLEAR);
	wmb();

	mmc->ops = &e171_mmc_ops;
	mmc->f_min = 400000;
	mmc->f_max = 4000000;
	mmc->ocr_avail = MMC_VDD_29_30 | MMC_VDD_30_31 | MMC_VDD_32_33 | MMC_VDD_33_34;
	mmc->caps = MMC_CAP_NONREMOVABLE;
	mmc->max_segs = 1;
	mmc->max_blk_size = 512;
	mmc->max_blk_count = 1;
	mmc->max_seg_size = 512;
	mmc->max_req_size = 512;
	g_e171_mmc = h;
	err = mmc_add_host(mmc);
	if (err) {
		e171_mmc_hw_restore(h);
		mmc_free_host(mmc);
		return err;
	}
	pr_info("e171-mmc: MSM6290 SDCC0 RO host registered (GPIO 83 VREG_MMC)\n");
	return 0;
}
late_initcall(e171_mmc_init);
