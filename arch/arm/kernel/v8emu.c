// SPDX-License-Identifier: GPL-2.0
/*
 * v8emu: undefined-instruction hooks that emulate the ARMv7VE / ARMv8-AArch32
 * user instructions missing on Cortex-A9 (see v8emu_core.c for the list).
 * Needed to run 32-bit libraries built for Cortex-A53 (Samsung One UI 1/2)
 * on the Marvell PXA986 (Galaxy Tab 3 Lite, goyawifi).
 *
 * /proc/v8emu shows how many instructions of each kind were emulated.
 * Boot with "v8emu=off" to disable.
 *
 * Copyright (c) 2026 as999 (github.com/as999X)
 */
#define pr_fmt(fmt) "v8emu: " fmt

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/sched.h>
#include <linux/percpu.h>
#include <linux/preempt.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/string.h>
#include <asm/ptrace.h>
#include <asm/traps.h>
#include <asm/thread_info.h>

#include "v8emu_core.c"

static const char *const v8emu_name[V8E_NCLASS] = {
	"none", "sdiv", "udiv", "vfma", "vrint", "vcvt", "vsel", "vmaxnm",
	"neon.vfma", "neon.vmaxnm", "neon.vrint", "neon.vcvt",
};

static DEFINE_PER_CPU(unsigned long [V8E_NCLASS], v8emu_cnt);
static unsigned long v8emu_seen;	/* bit per class: first use logged */
static bool v8emu_enabled = true;

static int __init v8emu_setup(char *s)
{
	if (s && !strcmp(s, "off"))
		v8emu_enabled = false;
	return 1;
}
__setup("v8emu=", v8emu_setup);

static int v8emu_hook(struct pt_regs *regs, unsigned int instr)
{
	int thumb = !!(regs->ARM_cpsr & PSR_T_BIT);
	int cls = v8emu_classify(instr, thumb);
	struct thread_info *ti = current_thread_info();
	struct v8emu_regs st;
	u32 cpsr = regs->ARM_cpsr, fpscr = 0;

	if (cls == V8E_NONE)
		return 1;

	st.r = (u32 *)regs->uregs;
	st.cpsr = &cpsr;
	st.d = NULL;
	st.fpscr = &fpscr;
	if (V8E_IS_FP(cls)) {
		/*
		 * Move this thread's VFP registers to memory and drop the hardware
		 * ownership, so the next VFP instruction reloads what we write.
		 */
		vfp_sync_hwstate(ti);
		vfp_flush_hwstate(ti);
		st.d = (u64 *)ti->vfpstate.hard.fpregs;
		st.fpscr = &ti->vfpstate.hard.fpscr;
	}

	preempt_disable();		/* SoftFloat state is per CPU */
	cls = v8emu_exec(&st, instr, thumb);
	if (cls != V8E_NONE)
		this_cpu_inc(v8emu_cnt[cls]);
	preempt_enable();

	if (cls == V8E_NONE)
		return 1;
	regs->ARM_cpsr = cpsr;		/* ITSTATE advanced for Thumb */

	if (!test_and_set_bit(cls, &v8emu_seen))
		pr_info("emulating %s (first use by %s[%d])\n",
			v8emu_name[cls], current->comm, task_pid_nr(current));
	return 0;
}

#define HOOK(m, v, cpsr) { .instr_mask = (m), .instr_val = (v), \
	.cpsr_mask = PSR_T_BIT | MODE_MASK, .cpsr_val = (cpsr), .fn = v8emu_hook }

static struct undef_hook v8emu_hooks[] = {
	/* ARM */
	HOOK(0x0ff0f0f0, 0x0710f010, USR_MODE),	/* SDIV */
	HOOK(0x0ff0f0f0, 0x0730f010, USR_MODE),	/* UDIV */
	HOOK(0x0fb00e10, 0x0ea00a00, USR_MODE),	/* VFMA/VFMS */
	HOOK(0x0fb00e10, 0x0e900a00, USR_MODE),	/* VFNMA/VFNMS */
	HOOK(0x0fbe0e50, 0x0eb60a40, USR_MODE),	/* VRINTZ/R/X */
	HOOK(0xff800e50, 0xfe000a00, USR_MODE),	/* VSEL */
	HOOK(0xffb00e10, 0xfe800a00, USR_MODE),	/* VMAXNM/VMINNM */
	HOOK(0xffbc0e50, 0xfeb80a40, USR_MODE),	/* VRINT{A,N,P,M} */
	HOOK(0xffbc0e50, 0xfebc0a40, USR_MODE),	/* VCVT{A,N,P,M} */
	HOOK(0xff900f10, 0xf2000c10, USR_MODE),	/* NEON VFMA/VFMS */
	HOOK(0xff900f10, 0xf3000f10, USR_MODE),	/* NEON VMAXNM/VMINNM */
	HOOK(0xffbf0c10, 0xf3ba0400, USR_MODE),	/* NEON VRINT */
	HOOK(0xffbf0c10, 0xf3bb0000, USR_MODE),	/* NEON VCVT{A,N,P,M} */
	/* Thumb-2 (hw1 << 16 | hw2) */
	HOOK(0xfff0f0f0, 0xfb90f0f0, PSR_T_BIT | USR_MODE),
	HOOK(0xfff0f0f0, 0xfbb0f0f0, PSR_T_BIT | USR_MODE),
	HOOK(0xffb00e10, 0xeea00a00, PSR_T_BIT | USR_MODE),
	HOOK(0xffb00e10, 0xee900a00, PSR_T_BIT | USR_MODE),
	HOOK(0xffbe0e50, 0xeeb60a40, PSR_T_BIT | USR_MODE),
	HOOK(0xff800e50, 0xfe000a00, PSR_T_BIT | USR_MODE),
	HOOK(0xffb00e10, 0xfe800a00, PSR_T_BIT | USR_MODE),
	HOOK(0xffbc0e50, 0xfeb80a40, PSR_T_BIT | USR_MODE),
	HOOK(0xffbc0e50, 0xfebc0a40, PSR_T_BIT | USR_MODE),
	HOOK(0xff900f10, 0xef000c10, PSR_T_BIT | USR_MODE),
	HOOK(0xff900f10, 0xff000f10, PSR_T_BIT | USR_MODE),
	HOOK(0xffbf0c10, 0xffba0400, PSR_T_BIT | USR_MODE),
	HOOK(0xffbf0c10, 0xffbb0000, PSR_T_BIT | USR_MODE),
};

static int v8emu_proc_show(struct seq_file *m, void *v)
{
	int c, cpu;

	seq_printf(m, "enabled: %d\n", v8emu_enabled);
	for (c = 1; c < V8E_NCLASS; c++) {
		unsigned long n = 0;

		for_each_possible_cpu(cpu)
			n += per_cpu(v8emu_cnt, cpu)[c];
		seq_printf(m, "%-12s %lu\n", v8emu_name[c], n);
	}
	return 0;
}

static int v8emu_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, v8emu_proc_show, NULL);
}

static const struct file_operations v8emu_proc_fops = {
	.open		= v8emu_proc_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static int __init v8emu_init(void)
{
	int i;

	proc_create("v8emu", 0444, NULL, &v8emu_proc_fops);
	if (!v8emu_enabled) {
		pr_info("disabled on the command line\n");
		return 0;
	}
	for (i = 0; i < ARRAY_SIZE(v8emu_hooks); i++)
		register_undef_hook(&v8emu_hooks[i]);
	pr_info("SDIV/UDIV, VFPv4 FMA and FP/NEON-ARMv8 user instructions are emulated\n");
	return 0;
}
late_initcall(v8emu_init);
