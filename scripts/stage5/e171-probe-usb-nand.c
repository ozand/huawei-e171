// SPDX-License-Identifier: GPL-2.0-only
/*
 * Read-only MMIO probe for Huawei E171 (MSM6290):
 *  - Issue #9: ChipIdea/tdi_4x HSUSB0 (0x80002000) & HSUSB1 (0x80003000)
 *  - Issue #11: EBI2 NAND controller (0x60000300..0x6000033c)
 *
 * Strictly read-only (zero writes). Safe to run inside RAM-only Linux 6.1.
 */
#include <linux/init.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/printk.h>

static void dump_hsusb(const char *tag, unsigned long phys)
{
	static const unsigned int offs[] = {
		0x000, 0x004, 0x008, 0x00c, 0x100, 0x104, 0x108, 0x140,
		0x144, 0x148, 0x154, 0x158, 0x170, 0x184, 0x1a4, 0x1a8,
		0x1b4, 0x1b8, 0x1bc, 0x1c0
	};
	void __iomem *base = ioremap(phys, 0x1000);
	int i;

	if (!base) {
		pr_info("e171-probe: %s ioremap(0x%08lx) failed\n", tag, phys);
		return;
	}
	pr_info("e171-probe: %s @ 0x%08lx (RO)\n", tag, phys);
	for (i = 0; i < (int)ARRAY_SIZE(offs); i += 4) {
		pr_info("  %s +%03x: %08x %08x %08x %08x\n", tag, offs[i],
			readl(base + offs[i]),
			readl(base + offs[i + 1]),
			readl(base + offs[i + 2]),
			readl(base + offs[i + 3]));
	}
	iounmap(base);
}

static void dump_nand_ro(void)
{
	void __iomem *base = ioremap(0x60000000UL, 0x1000);
	unsigned int off;

	if (!base) {
		pr_info("e171-probe: NAND ioremap(0x60000000) failed\n");
		return;
	}
	pr_info("e171-probe: NAND @ 0x60000300 (RO)\n");
	for (off = 0x300; off < 0x340; off += 0x10) {
		pr_info("  NAND +%03x: %08x %08x %08x %08x\n", off,
			readl(base + off),
			readl(base + off + 4),
			readl(base + off + 8),
			readl(base + off + 12));
	}
	iounmap(base);
}

static int __init e171_probe_usb_nand_init(void)
{
	dump_hsusb("HSUSB0", 0x80002000UL);
	dump_hsusb("HSUSB1", 0x80003000UL);
	dump_nand_ro();
	return 0;
}
device_initcall(e171_probe_usb_nand_init);
