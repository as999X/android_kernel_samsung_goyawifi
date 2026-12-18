/* SPDX-License-Identifier: MIT */
/* v8emu core interface. Copyright (c) 2026 as999 (github.com/as999X) */
#ifndef V8EMU_CORE_H
#define V8EMU_CORE_H

enum {
	V8E_NONE = 0,
	V8E_SDIV, V8E_UDIV,
	V8E_VFMA, V8E_VRINT, V8E_VCVT, V8E_VSEL, V8E_VMAXNM,
	V8E_VFMA_NEON, V8E_VMAXNM_NEON, V8E_VRINT_NEON, V8E_VCVT_NEON,
	V8E_NCLASS
};
#define V8E_IS_FP(c) ((c) >= V8E_VFMA)

struct v8emu_regs {
	uint32_t *r;		/* r0..r15, r[15] = address of the faulting insn */
	uint32_t *cpsr;
	uint64_t *d;		/* d0..d31 (NULL when the insn is not FP) */
	uint32_t *fpscr;
};

/* insn: ARM word, or Thumb-2 (hw1 << 16 | hw2) */
int v8emu_classify(uint32_t insn, int thumb);
/* returns the class if emulated (pc/IT advanced), V8E_NONE otherwise */
int v8emu_exec(struct v8emu_regs *st, uint32_t insn, int thumb);

#endif
