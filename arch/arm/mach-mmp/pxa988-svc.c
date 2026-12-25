// SPDX-License-Identifier: GPL-2.0
/*
 * PXA986/PXA988 supply voltage by chip quality ("SVC").
 *
 * Every chip has a profile burnt into its fuses that says how much VCC_MAIN
 * (BUCK1) it needs. The device tree holds one set of voltages, which is too
 * low for the slower profiles: by the vendor's table (dvfs-pxa988.c) profile 6
 * needs 1.200 V at 1066 MHz and 1.2875 V at 1205 MHz, not 1.175 and 1.275.
 * Raise the operating points to the chip's own values before any driver reads
 * them. A value is never lowered.
 *
 * Level 2 is the floor of the rail: the modem side and the GPU at 624 MHz need
 * it, so nobody has to vote for the GPU. Level 3 is for the CPU at 1205 MHz
 * and the DDR at 533 MHz.
 */
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/soc/mmp/pxa988-svc.h>

#define CIU_CHIP_ID	0xd4282c00
#define APMU_GEU	0xd4282868	/* clock of the fuse block */
#define FUSE_224_255	0xd4201420

/* microvolts, in the 12.5 mV steps of the regulator; profile 0..8 */
static const u32 svc_uv[9][2] __initconst = {
	{ 1275000, 1350000 }, { 1100000, 1187500 }, { 1112500, 1200000 },
	{ 1137500, 1212500 }, { 1150000, 1237500 }, { 1175000, 1262500 },
	{ 1200000, 1287500 }, { 1225000, 1312500 }, { 1275000, 1350000 },
};

/* chips without the SVC fuse */
static const u32 nosvc_uv[9][2] __initconst = {
	{ 1350000, 1400000 }, { 1300000, 1300000 }, { 1300000, 1300000 },
	{ 1325000, 1325000 }, { 1325000, 1350000 }, { 1325000, 1375000 },
	{ 1325000, 1400000 }, { 1325000, 1400000 }, { 1350000, 1400000 },
};

static bool gpu_full_speed __ro_after_init;

bool pxa988_gpu_full_speed(void)
{
	return gpu_full_speed;
}
EXPORT_SYMBOL_GPL(pxa988_gpu_full_speed);

/* raise the first @n cells of a voltage property to at least @uv */
static int __init raise_uv(struct device_node *np, const char *name, int n,
			   u32 uv)
{
	struct property *old = of_find_property(np, name, NULL), *p;
	__be32 *v;
	int i;

	if (!old || old->length < n * 4)
		return -EINVAL;

	p = kzalloc(sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->name = kstrdup(name, GFP_KERNEL);
	p->length = old->length;
	p->value = kmemdup(old->value, old->length, GFP_KERNEL);
	if (!p->name || !p->value)
		return -ENOMEM;

	v = p->value;
	for (i = 0; i < n; i++)
		if (be32_to_cpu(v[i]) < uv)
			v[i] = cpu_to_be32(uv);
	return of_update_property(np, p);
}

static int __init raise_table(const char *path, u64 fast, const u32 *uv)
{
	struct device_node *tbl = of_find_node_by_path(path), *np;
	int ret = 0;

	if (!tbl)
		return -ENODEV;
	for_each_child_of_node(tbl, np) {
		u64 hz;

		if (of_property_read_u64(np, "opp-hz", &hz))
			continue;
		ret |= raise_uv(np, "opp-microvolt", 2, uv[hz >= fast]);
	}
	of_node_put(tbl);
	return ret;
}

static int __init pxa988_svc_init(void)
{
	void __iomem *ciu, *geu, *fuse;
	unsigned int profile = 0, i, want = 3;
	struct device_node *np;
	const u32 *uv;
	u32 id, blk, old;
	bool svc;
	int ret;

	if (!of_machine_is_compatible("samsung,goyawifi"))
		return 0;

	ciu = ioremap(CIU_CHIP_ID, 4);
	geu = ioremap(APMU_GEU, 4);
	fuse = ioremap(FUSE_224_255, 4);
	if (!ciu || !geu || !fuse)
		return -ENOMEM;

	id = readl(ciu) & 0xffffff;
	old = readl(geu);
	if (!(old & 0x08)) {
		writel(old | 0x09, geu);
		udelay(10);
	}
	blk = readl(fuse);
	writel(old, geu);
	iounmap(ciu);
	iounmap(geu);
	iounmap(fuse);

	if (id != 0xa0c926 && id != 0xa0c928) {
		pr_info("pxa988-svc: chip %06x: voltages of the device tree\n", id);
		return 0;
	}

	/* bits 16..31: profile n has the lowest 2n bits set */
	for (i = 1; i <= 8; i++) {
		want |= 3 << (i * 2 - 2);
		if ((blk >> 16) == want)
			profile = i;
	}
	svc = ((blk >> 14) & 3) == 3;
	uv = svc ? svc_uv[profile] : nosvc_uv[profile];

	np = of_find_node_by_name(NULL, "buck1");
	ret = np ? raise_uv(np, "regulator-min-microvolt", 1, uv[0]) : -ENODEV;
	of_node_put(np);
	ret |= raise_table("/opp-table-cpu", 1100000000, uv);
	ret |= raise_table("/opp-table-ddr", 500000000, uv);

	gpu_full_speed = !ret;
	pr_info("pxa988-svc: chip %06x svc %d profile %u: %u/%u mV%s\n", id,
		svc, profile, uv[0] / 1000, uv[1] / 1000,
		ret ? " (NOT applied)" : "");
	return 0;
}
arch_initcall(pxa988_svc_init);
