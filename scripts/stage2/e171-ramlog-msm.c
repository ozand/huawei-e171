// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal MSM6290 IRQ, 32.768 kHz timer, and RAM ring-buffer console
 * for Huawei E171 (CD1E153M). No ZTE ARMPRG / ttySHM0 dependencies.
 */
#include <linux/clockchips.h>
#include <linux/clocksource.h>
#include <linux/console.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip.h>
#include <linux/irqdomain.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/notifier.h>
#include <linux/panic_notifier.h>
#include <linux/sched_clock.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <asm/cacheflush.h>
#include <asm/exception.h>
#include <asm/system_misc.h>

#define E171_LOG_PHYS		0x01f10000UL
#define E171_LOG_SIZE		0x00010000UL
#define E171_LOG_HDR_SIZE	16U
#define E171_LOG_DATA_CAP	0x0000fe00U
#define E171_LOG_MAGIC		0x31474f4cU /* "LOG1" */
#define E171_TRAMP_PHYS		0x01f1ff00UL
#define E171_LOG_MAJOR		240
#define E171_IOCTL_RETURN	0x45310001UL

#define MSM_TIMER_RATE		32768U
#define MSM_TIMER_IRQ		0x22U
#define MSM_TIMER_VECTOR	0x1bU
#define MSM_TIMER_BIT		BIT(2)
#define MSM_SPURIOUS_VECTOR	0x3fU
#define MSM_IRQ_BANK0_MASK	0x30
#define MSM_IRQ_BANK0_CLEAR	0x00
#define MSM_IRQ_BANK1_RAW	0x78
#define MSM_IRQ_BANK1_MASK	0x34
#define MSM_IRQ_BANK1_CLEAR	0x04
#define MSM_TIMER_COUNT		0x08
#define MSM_WDT_PET		0x0c
#define MSM_TIMER_STATUS	0xc0
#define MSM_TIMER_MATCH		0xc4
#define MSM_TIMER_MIN_DELTA	6U

struct e171_log_hdr {
	u32 magic;
	u32 wpos;
	u32 total;
	u32 cap;
};

static void __iomem *e171_log_base;
static void __iomem *e171_irq_base;
static void __iomem *e171_tmr_base;
static struct irq_domain *e171_irq_domain;
static DEFINE_RAW_SPINLOCK(e171_log_lock);
static DEFINE_RAW_SPINLOCK(e171_irq_lock);
static bool e171_tmr_periodic;
static u32 e171_tmr_period;
static unsigned long e171_tmr_irqs;

static inline void e171_wdt_pet(void)
{
	if (e171_tmr_base)
		writel_relaxed(1, e171_tmr_base + MSM_WDT_PET);
}

static void e171_log_ensure(void)
{
	struct e171_log_hdr __iomem *h;

	if (e171_log_base)
		return;
	e171_log_base = ioremap_wc(E171_LOG_PHYS, E171_LOG_SIZE);
	if (!e171_log_base)
		return;
	h = e171_log_base;
	if (readl_relaxed(&h->magic) != E171_LOG_MAGIC) {
		writel_relaxed(E171_LOG_MAGIC, &h->magic);
		writel_relaxed(0, &h->wpos);
		writel_relaxed(0, &h->total);
		writel_relaxed(E171_LOG_DATA_CAP, &h->cap);
	}
}

static void e171_log_append(const char *s, unsigned int len)
{
	struct e171_log_hdr __iomem *h;
	u8 __iomem *buf;
	unsigned long flags;
	u32 wpos, total, i;

	if (!e171_log_base || !len)
		return;
	raw_spin_lock_irqsave(&e171_log_lock, flags);
	h = e171_log_base;
	buf = (u8 __iomem *)e171_log_base + E171_LOG_HDR_SIZE;
	wpos = readl_relaxed(&h->wpos) % E171_LOG_DATA_CAP;
	total = readl_relaxed(&h->total);
	for (i = 0; i < len; i++) {
		writeb_relaxed(s[i], buf + wpos);
		wpos = (wpos + 1) % E171_LOG_DATA_CAP;
		total++;
	}
	writel_relaxed(wpos, &h->wpos);
	writel_relaxed(total, &h->total);
	e171_wdt_pet();
	raw_spin_unlock_irqrestore(&e171_log_lock, flags);
}

static void e171_console_write(struct console *co, const char *s, unsigned int n)
{
	e171_log_append(s, n);
}

static struct console e171_console = {
	.name	= "e171log",
	.write	= e171_console_write,
	.flags	= CON_PRINTBUFFER | CON_ENABLED | CON_ANYTIME,
	.index	= -1,
};

static int e171_panic_cb(struct notifier_block *nb, unsigned long e, void *p)
{
	extern void e171_early_ret(unsigned int tag);
	extern void __weak e171_mmc_quiesce(void);
	if (e171_mmc_quiesce)
		e171_mmc_quiesce();
	e171_wdt_pet();
	local_irq_disable();
	local_fiq_disable();
	e171_early_ret(0x43494e50U); /* "PNIC" */
	return NOTIFY_DONE;
}

static struct notifier_block e171_panic_nb = { .notifier_call = e171_panic_cb };

static int __init e171_log_early_init(void)
{
	e171_log_ensure();
	register_console(&e171_console);
	panic_on_oops = 1;
	atomic_notifier_chain_register(&panic_notifier_list, &e171_panic_nb);
	pr_info("e171: ramlog console ready at 0x%08lx\n", E171_LOG_PHYS);
	return 0;
}
early_initcall(e171_log_early_init);

static u32 e171_tmr_read(void)
{
	u32 a = readl_relaxed(e171_tmr_base + MSM_TIMER_COUNT);
	u32 b;
	for (;;) {
		b = readl_relaxed(e171_tmr_base + MSM_TIMER_COUNT);
		if (a == b)
			return b;
		a = b;
	}
}

static void e171_irq_ack(struct irq_data *d)
{
	writel_relaxed(MSM_TIMER_BIT, e171_irq_base + MSM_IRQ_BANK1_CLEAR);
}

static void e171_irq_mask(struct irq_data *d)
{
	unsigned long f;
	u32 v;
	raw_spin_lock_irqsave(&e171_irq_lock, f);
	v = readl_relaxed(e171_irq_base + MSM_IRQ_BANK1_MASK) & ~MSM_TIMER_BIT;
	writel_relaxed(v, e171_irq_base + MSM_IRQ_BANK1_MASK);
	raw_spin_unlock_irqrestore(&e171_irq_lock, f);
}

static void e171_irq_unmask(struct irq_data *d)
{
	unsigned long f;
	u32 v;
	raw_spin_lock_irqsave(&e171_irq_lock, f);
	v = readl_relaxed(e171_irq_base + MSM_IRQ_BANK1_MASK) | MSM_TIMER_BIT;
	writel_relaxed(v, e171_irq_base + MSM_IRQ_BANK1_MASK);
	raw_spin_unlock_irqrestore(&e171_irq_lock, f);
}

static struct irq_chip e171_irq_chip = {
	.name = "e171-msm6290",
	.irq_ack = e171_irq_ack,
	.irq_mask = e171_irq_mask,
	.irq_unmask = e171_irq_unmask,
};

static int e171_irq_map(struct irq_domain *d, unsigned int irq, irq_hw_number_t hw)
{
	if (hw != MSM_TIMER_IRQ)
		return -EINVAL;
	irq_set_chip_and_handler(irq, &e171_irq_chip, handle_level_irq);
	irq_set_status_flags(irq, IRQ_LEVEL);
	irq_set_noprobe(irq);
	return 0;
}

static const struct irq_domain_ops e171_irq_ops = {
	.map = e171_irq_map,
	.xlate = irq_domain_xlate_onecell,
};

/*
 * Do NOT read MSM_IRQ_ACTIVE (0x8000049c) here: on MSM6290/HAL_PIC_V1 reading
 * 0x9c latches descriptor 0x1b in-service and blocks subsequent timer IRQs.
 */
static void __exception_irq_entry e171_handle_irq(struct pt_regs *regs)
{
	u32 raw = readl_relaxed(e171_irq_base + MSM_IRQ_BANK1_RAW);
	u32 mask = readl_relaxed(e171_irq_base + MSM_IRQ_BANK1_MASK);

	if ((raw & mask) & MSM_TIMER_BIT)
		generic_handle_domain_irq(e171_irq_domain, MSM_TIMER_IRQ);
}

static int __init e171_irq_init(struct device_node *np, struct device_node *parent)
{
	e171_irq_base = of_iomap(np, 0);
	if (!e171_irq_base)
		return -ENXIO;
	writel_relaxed(0, e171_irq_base + MSM_IRQ_BANK0_MASK);
	writel_relaxed(0, e171_irq_base + MSM_IRQ_BANK1_MASK);
	writel_relaxed(0xffffffffU, e171_irq_base + MSM_IRQ_BANK0_CLEAR);
	writel_relaxed(0xffffffffU, e171_irq_base + MSM_IRQ_BANK1_CLEAR);
	e171_irq_domain = irq_domain_add_linear(np, MSM_TIMER_IRQ + 1, &e171_irq_ops, NULL);
	if (!e171_irq_domain) {
		iounmap(e171_irq_base);
		return -ENOMEM;
	}
	irq_create_mapping(e171_irq_domain, MSM_TIMER_IRQ);
	set_handle_irq(e171_handle_irq);
	pr_info("e171: MSM6290 IRQ route registered\n");
	return 0;
}
IRQCHIP_DECLARE(e171_msm6290_irq, "qcom,msm6290-shadow-irq", e171_irq_init);

static u64 e171_cs_read(struct clocksource *cs) { return e171_tmr_read(); }
static u64 notrace e171_sched_read(void) { return e171_tmr_read(); }

static struct clocksource e171_cs = {
	.name = "e171-msm6290-counter",
	.rating = 200,
	.read = e171_cs_read,
	.mask = CLOCKSOURCE_MASK(32),
	.flags = CLOCK_SOURCE_IS_CONTINUOUS,
};

static int e171_tmr_prog(u32 delta)
{
	u32 guard;
	if (delta < MSM_TIMER_MIN_DELTA)
		delta = MSM_TIMER_MIN_DELTA;
	writel_relaxed(e171_tmr_read() + delta, e171_tmr_base + MSM_TIMER_MATCH);
	for (guard = 0; guard < 1024; guard++)
		if (readl_relaxed(e171_tmr_base + MSM_TIMER_STATUS) & BIT(0))
			return 0;
	return -ETIME;
}

static int e171_ce_off(struct clock_event_device *e) { e171_tmr_periodic = false; return 0; }
static int e171_ce_per(struct clock_event_device *e) { e171_tmr_periodic = true; return e171_tmr_prog(e171_tmr_period); }
static int e171_ce_one(struct clock_event_device *e) { e171_tmr_periodic = false; return 0; }
static int e171_ce_next(unsigned long d, struct clock_event_device *e) { return e171_tmr_prog((u32)d); }

static struct clock_event_device e171_ce = {
	.name = "e171-msm6290-event",
	.features = CLOCK_EVT_FEAT_PERIODIC | CLOCK_EVT_FEAT_ONESHOT,
	.rating = 200,
	.set_state_shutdown = e171_ce_off,
	.set_state_periodic = e171_ce_per,
	.set_state_oneshot = e171_ce_one,
	.tick_resume = e171_ce_off,
	.set_next_event = e171_ce_next,
};

static irqreturn_t e171_tmr_irq(int irq, void *dev)
{
	struct clock_event_device *ev = dev;
	e171_tmr_irqs++;
	e171_wdt_pet();
	if (e171_tmr_periodic)
		e171_tmr_prog(e171_tmr_period);
	ev->event_handler(ev);
	return IRQ_HANDLED;
}

static int __init e171_tmr_init(struct device_node *np)
{
	int irq, ret;
	e171_tmr_base = of_iomap(np, 0);
	if (!e171_tmr_base)
		return -ENXIO;
	e171_wdt_pet();
	irq = irq_of_parse_and_map(np, 0);
	if (irq <= 0)
		return -EINVAL;
	ret = clocksource_register_hz(&e171_cs, MSM_TIMER_RATE);
	if (ret)
		return ret;
	sched_clock_register(e171_sched_read, 32, MSM_TIMER_RATE);
	writel_relaxed(MSM_TIMER_BIT, e171_irq_base + MSM_IRQ_BANK1_CLEAR);
	ret = e171_tmr_prog(MSM_TIMER_RATE);
	if (ret)
		return ret;
	e171_ce.irq = irq;
	e171_ce.cpumask = cpu_possible_mask;
	e171_tmr_period = DIV_ROUND_CLOSEST(MSM_TIMER_RATE, HZ);
	ret = request_irq(irq, e171_tmr_irq, IRQF_TIMER | IRQF_IRQPOLL, "e171-timer", &e171_ce);
	if (ret)
		return ret;
	clockevents_config_and_register(&e171_ce, MSM_TIMER_RATE, MSM_TIMER_MIN_DELTA, 0x7fffffffU);
	pr_info("e171: 32768 Hz timer registered\n");
	return 0;
}
TIMER_OF_DECLARE(e171_msm6290_timer, "qcom,msm6290-shadow-timer", e171_tmr_init);

static ssize_t e171_dev_write(struct file *f, const char __user *ubuf, size_t len, loff_t *ppos)
{
	char tmp[128];
	size_t n = min_t(size_t, len, sizeof(tmp));
	if (copy_from_user(tmp, ubuf, n))
		return -EFAULT;
	e171_log_append(tmp, n);
	return n;
}

static long e171_dev_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	extern void e171_early_ret(unsigned int tag);
	extern void __weak e171_mmc_quiesce(void);

	if (cmd != E171_IOCTL_RETURN)
		return -ENOTTY;
	if (e171_mmc_quiesce)
		e171_mmc_quiesce();
	pr_info("e171: returning to OEMSBL trampoline (irqs=%lu)\n", e171_tmr_irqs);
	e171_wdt_pet();
	local_irq_disable();
	local_fiq_disable();
	e171_early_ret(0x454e4f44U); /* "DONE" */
	return 0;
}

static const struct file_operations e171_dev_fops = {
	.owner = THIS_MODULE,
	.write = e171_dev_write,
	.unlocked_ioctl = e171_dev_ioctl,
	.llseek = no_llseek,
};

static int __init e171_dev_init(void)
{
	e171_log_ensure();
	return register_chrdev(E171_LOG_MAJOR, "e171log", &e171_dev_fops);
}
device_initcall(e171_dev_init);
