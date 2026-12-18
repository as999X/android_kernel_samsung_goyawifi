// SPDX-License-Identifier: MIT
/*
 * v8emu core: emulates the ARMv7VE / ARMv8-AArch32 user instructions that a
 * Cortex-A9 (Marvell PXA986) does not have, so that 32-bit libraries built for
 * Cortex-A53 (Samsung One UI firmware) run on it.
 *
 *   SDIV, UDIV                                   (ARM + Thumb-2)
 *   VFMA, VFMS, VFNMA, VFNMS  .F32/.F64 scalar    (VFPv4)
 *   VFMA, VFMS .F32 D/Q vector                    (Advanced SIMDv2)
 *   VRINT{A,N,P,M,Z,R,X}, VCVT{A,N,P,M}, VSEL, VMAXNM, VMINNM  scalar (FP-ARMv8)
 *   VRINT{N,X,A,Z,M,P}, VCVT{A,N,P,M}, VMAXNM, VMINNM  .F32 vector  (NEON-ARMv8)
 *
 * Not emulated (the scanner in oneui-goya reports them): LDA/STL(EX), CRC32,
 * AES/SHA, VMULL.P64, half-precision v8.2.
 *
 * The same file builds in the kernel (arch/arm/kernel/v8emu/) and in user space
 * (test harness, SIGILL handler) so the logic can be tested against real ARMv8.
 * Rounding is done by Berkeley SoftFloat 3e (BSD-3-Clause), ARM-VFPv2 flavour.
 *
 * Copyright (c) 2026 as999 (github.com/as999X)
 */

#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/percpu.h>
typedef u8 uint_least8_t;
typedef u16 uint_least16_t;
typedef u32 uint_least32_t;
typedef u64 uint_least64_t;
typedef unsigned int uint_fast8_t;
typedef unsigned int uint_fast16_t;
typedef unsigned int uint_fast32_t;
typedef u64 uint_fast64_t;
typedef int int_fast8_t;
typedef int int_fast16_t;
typedef int int_fast32_t;
typedef s64 int_fast64_t;
#ifndef INT64_C
#define INT64_C(x) x##LL
#define UINT64_C(x) x##ULL
#endif
#define INT32_C(x) x
#define UINT32_C(x) x##U
struct v8sf_state { uint_fast8_t rm, flags; };
static DEFINE_PER_CPU(struct v8sf_state, v8sf_st);
/* callers run with preemption disabled */
#define softfloat_roundingMode   (this_cpu_ptr(&v8sf_st)->rm)
#define softfloat_exceptionFlags (this_cpu_ptr(&v8sf_st)->flags)
#else
#include <stdint.h>
#include <stdbool.h>
static uint_fast8_t v8sf_rm, v8sf_flags;
#define softfloat_roundingMode   v8sf_rm
#define softfloat_exceptionFlags v8sf_flags
#endif
#define softfloat_detectTininess softfloat_tininess_beforeRounding

#include "v8emu_softfloat.inc"

#include "v8emu_core.h"

/* ---------------------------------------------------------------- regs */

static inline uint32_t gs(const struct v8emu_regs *st, unsigned int s)
{
	return (uint32_t)(st->d[s >> 1] >> ((s & 1) * 32));
}

static inline void ss(struct v8emu_regs *st, unsigned int s, uint32_t v)
{
	uint64_t m = 0xffffffffULL << ((s & 1) * 32);

	st->d[s >> 1] = (st->d[s >> 1] & ~m) | ((uint64_t)v << ((s & 1) * 32));
}

#define REG_SD(i) ((((i) >> 11) & 0x1e) | (((i) >> 22) & 1))
#define REG_SN(i) ((((i) >> 15) & 0x1e) | (((i) >> 7) & 1))
#define REG_SM(i) ((((i) << 1) & 0x1e) | (((i) >> 5) & 1))
#define REG_DD(i) ((((i) >> 18) & 0x10) | (((i) >> 12) & 0xf))
#define REG_DN(i) ((((i) >> 3) & 0x10) | (((i) >> 16) & 0xf))
#define REG_DM(i) ((((i) >> 1) & 0x10) | ((i) & 0xf))

/* ------------------------------------------------------------ fp state */

#define FPSCR_IOC (1u << 0)
#define FPSCR_DZC (1u << 1)
#define FPSCR_OFC (1u << 2)
#define FPSCR_UFC (1u << 3)
#define FPSCR_IXC (1u << 4)
#define FPSCR_IDC (1u << 7)
#define FPSCR_FZ  (1u << 24)
#define FPSCR_DN  (1u << 25)

struct fpc {
	uint32_t fz, dn;
	uint_fast8_t rm;	/* softfloat rounding mode */
	uint32_t flags;		/* FPSCR cumulative bits to OR in */
};

static const uint_fast8_t rmode_to_sf[4] = {
	softfloat_round_near_even, softfloat_round_max,
	softfloat_round_min, softfloat_round_minMag
};
/* RM field of VRINT{A,N,P,M} / VCVT{A,N,P,M}: 00 A, 01 N, 10 P, 11 M */
static const uint_fast8_t rm_anpm[4] = {
	softfloat_round_near_maxMag, softfloat_round_near_even,
	softfloat_round_max, softfloat_round_min
};

static void fpc_scalar(struct fpc *c, uint32_t fpscr)
{
	c->fz = fpscr & FPSCR_FZ;
	c->dn = fpscr & FPSCR_DN;
	c->rm = rmode_to_sf[(fpscr >> 22) & 3];
	c->flags = 0;
}

static void fpc_neon(struct fpc *c)	/* StandardFPSCRValue() */
{
	c->fz = 1;
	c->dn = 1;
	c->rm = softfloat_round_near_even;
	c->flags = 0;
}

static void sf_begin(uint_fast8_t rm)
{
	softfloat_roundingMode = rm;
	softfloat_exceptionFlags = 0;
}

static uint32_t sf_flags(void)
{
	uint32_t f = softfloat_exceptionFlags, r = 0;

	if (f & softfloat_flag_inexact)   r |= FPSCR_IXC;
	if (f & softfloat_flag_underflow) r |= FPSCR_UFC;
	if (f & softfloat_flag_overflow)  r |= FPSCR_OFC;
	if (f & softfloat_flag_infinite)  r |= FPSCR_DZC;
	if (f & softfloat_flag_invalid)   r |= FPSCR_IOC;
	return r;
}

/* ------------------------------------------------------- float32 helpers */

#define S32 0x80000000u
#define DNAN32 0x7fc00000u
static inline int n32(uint32_t a)  { return (a & 0x7fffffff) > 0x7f800000; }
static inline int sn32(uint32_t a) { return n32(a) && !(a & 0x00400000); }
static inline int qn32(uint32_t a) { return n32(a) && (a & 0x00400000); }
static inline int z32(uint32_t a)  { return !(a & 0x7fffffff); }
static inline int i32(uint32_t a)  { return (a & 0x7fffffff) == 0x7f800000; }
static inline int dn32(uint32_t a) { return !(a & 0x7f800000) && (a & 0x007fffff); }

#define S64 0x8000000000000000ULL
#define DNAN64 0x7ff8000000000000ULL
static inline int n64(uint64_t a)  { return (a & ~S64) > 0x7ff0000000000000ULL; }
static inline int sn64(uint64_t a) { return n64(a) && !(a & 0x0008000000000000ULL); }
static inline int qn64(uint64_t a) { return n64(a) && (a & 0x0008000000000000ULL); }
static inline int z64(uint64_t a)  { return !(a & ~S64); }
static inline int i64(uint64_t a)  { return (a & ~S64) == 0x7ff0000000000000ULL; }
static inline int dn64(uint64_t a)
{
	return !(a & 0x7ff0000000000000ULL) && (a & 0x000fffffffffffffULL);
}

/* FPUnpack with flush-to-zero of denormal inputs */
static uint32_t in32(struct fpc *c, uint32_t a)
{
	if (c->fz && dn32(a)) {
		c->flags |= FPSCR_IDC;
		return a & S32;
	}
	return a;
}

static uint64_t in64(struct fpc *c, uint64_t a)
{
	if (c->fz && dn64(a)) {
		c->flags |= FPSCR_IDC;
		return a & S64;
	}
	return a;
}

/* FPProcessNaN */
static uint32_t pn32(struct fpc *c, uint32_t a)
{
	if (sn32(a)) {
		c->flags |= FPSCR_IOC;
		a |= 0x00400000;
	}
	return c->dn ? DNAN32 : a;
}

static uint64_t pn64(struct fpc *c, uint64_t a)
{
	if (sn64(a)) {
		c->flags |= FPSCR_IOC;
		a |= 0x0008000000000000ULL;
	}
	return c->dn ? DNAN64 : a;
}

/* results of a softfloat operation: flags, FZ output flush, DN */
static uint32_t out32(struct fpc *c, uint32_t r)
{
	uint32_t f = sf_flags();

	if (c->fz && (dn32(r) || (f & FPSCR_UFC))) {
		r &= S32;
		f = (f & ~(FPSCR_IXC | FPSCR_UFC)) | FPSCR_UFC;
	}
	if (c->dn && n32(r))
		r = DNAN32;
	c->flags |= f;
	return r;
}

static uint64_t out64(struct fpc *c, uint64_t r)
{
	uint32_t f = sf_flags();

	if (c->fz && (dn64(r) || (f & FPSCR_UFC))) {
		r &= S64;
		f = (f & ~(FPSCR_IXC | FPSCR_UFC)) | FPSCR_UFC;
	}
	if (c->dn && n64(r))
		r = DNAN64;
	c->flags |= f;
	return r;
}

/* FPMulAdd(addend, op1, op2) = addend + op1 * op2, fused */
static uint32_t fma32(struct fpc *c, uint32_t a, uint32_t x, uint32_t y)
{
	float32_t fx, fy, fa, fr;

	a = in32(c, a);
	x = in32(c, x);
	y = in32(c, y);
	if (n32(a) || n32(x) || n32(y)) {
		uint32_t r;

		if (sn32(a))      r = pn32(c, a);
		else if (sn32(x)) r = pn32(c, x);
		else if (sn32(y)) r = pn32(c, y);
		else if (qn32(a)) r = pn32(c, a);
		else if (qn32(x)) r = pn32(c, x);
		else              r = pn32(c, y);
		if (qn32(a) && ((i32(x) && z32(y)) || (z32(x) && i32(y)))) {
			c->flags |= FPSCR_IOC;
			r = DNAN32;
		}
		return r;
	}
	fx.v = x; fy.v = y; fa.v = a;
	sf_begin(c->rm);
	fr = v8sf_f32_mulAdd(fx, fy, fa);
	return out32(c, fr.v);
}

static uint64_t fma64(struct fpc *c, uint64_t a, uint64_t x, uint64_t y)
{
	float64_t fx, fy, fa, fr;

	a = in64(c, a);
	x = in64(c, x);
	y = in64(c, y);
	if (n64(a) || n64(x) || n64(y)) {
		uint64_t r;

		if (sn64(a))      r = pn64(c, a);
		else if (sn64(x)) r = pn64(c, x);
		else if (sn64(y)) r = pn64(c, y);
		else if (qn64(a)) r = pn64(c, a);
		else if (qn64(x)) r = pn64(c, x);
		else              r = pn64(c, y);
		if (qn64(a) && ((i64(x) && z64(y)) || (z64(x) && i64(y)))) {
			c->flags |= FPSCR_IOC;
			r = DNAN64;
		}
		return r;
	}
	fx.v = x; fy.v = y; fa.v = a;
	sf_begin(c->rm);
	fr = v8sf_f64_mulAdd(fx, fy, fa);
	return out64(c, fr.v);
}

/* FPRoundInt */
static uint32_t rint32(struct fpc *c, uint32_t a, uint_fast8_t rm, int exact)
{
	float32_t fa, fr;

	a = in32(c, a);
	if (n32(a))
		return pn32(c, a);
	if (i32(a) || z32(a))
		return a;
	fa.v = a;
	sf_begin(rm);
	fr = v8sf_f32_roundToInt(fa, rm, exact);
	return out32(c, fr.v);
}

static uint64_t rint64(struct fpc *c, uint64_t a, uint_fast8_t rm, int exact)
{
	float64_t fa, fr;

	a = in64(c, a);
	if (n64(a))
		return pn64(c, a);
	if (i64(a) || z64(a))
		return a;
	fa.v = a;
	sf_begin(rm);
	fr = v8sf_f64_roundToInt(fa, rm, exact);
	return out64(c, fr.v);
}

/* FPToFixed(op, 0, unsigned, rounding) to 32 bits */
static uint32_t cvt32(struct fpc *c, uint32_t a, uint_fast8_t rm, int uns)
{
	float32_t fa;
	uint32_t r;

	a = in32(c, a);
	fa.v = a;
	sf_begin(rm);
	r = uns ? v8sf_f32_to_ui32(fa, rm, true) : (uint32_t)v8sf_f32_to_i32(fa, rm, true);
	c->flags |= sf_flags();
	return r;
}

static uint32_t cvt64(struct fpc *c, uint64_t a, uint_fast8_t rm, int uns)
{
	float64_t fa;
	uint32_t r;

	a = in64(c, a);
	fa.v = a;
	sf_begin(rm);
	r = uns ? v8sf_f64_to_ui32(fa, rm, true) : (uint32_t)v8sf_f64_to_i32(fa, rm, true);
	c->flags |= sf_flags();
	return r;
}

/* ordering on sign-magnitude bit patterns (no NaNs, not both zero) */
static inline int gt32(uint32_t a, uint32_t b)
{
	int32_t ka = (a & S32) ? -(int32_t)(a & ~S32) : (int32_t)a;
	int32_t kb = (b & S32) ? -(int32_t)(b & ~S32) : (int32_t)b;

	return ka > kb;
}

static inline int gt64(uint64_t a, uint64_t b)
{
	int64_t ka = (a & S64) ? -(int64_t)(a & ~S64) : (int64_t)a;
	int64_t kb = (b & S64) ? -(int64_t)(b & ~S64) : (int64_t)b;

	return ka > kb;
}

/* FPMaxNum / FPMinNum */
static uint32_t maxnm32(struct fpc *c, uint32_t a, uint32_t b, int min)
{
	uint32_t inf = min ? 0x7f800000u : 0xff800000u;

	a = in32(c, a);
	b = in32(c, b);
	if (qn32(a) && !qn32(b))
		a = inf;
	else if (!qn32(a) && qn32(b))
		b = inf;
	if (n32(a) || n32(b)) {
		if (sn32(a)) return pn32(c, a);
		if (sn32(b)) return pn32(c, b);
		if (qn32(a)) return pn32(c, a);
		return pn32(c, b);
	}
	if (z32(a) && z32(b))
		return min ? ((a | b) & S32) : (a & b & S32);
	if (min)
		return gt32(a, b) ? b : a;
	return gt32(a, b) ? a : b;
}

static uint64_t maxnm64(struct fpc *c, uint64_t a, uint64_t b, int min)
{
	uint64_t inf = min ? 0x7ff0000000000000ULL : 0xfff0000000000000ULL;

	a = in64(c, a);
	b = in64(c, b);
	if (qn64(a) && !qn64(b))
		a = inf;
	else if (!qn64(a) && qn64(b))
		b = inf;
	if (n64(a) || n64(b)) {
		if (sn64(a)) return pn64(c, a);
		if (sn64(b)) return pn64(c, b);
		if (qn64(a)) return pn64(c, a);
		return pn64(c, b);
	}
	if (z64(a) && z64(b))
		return min ? ((a | b) & S64) : (a & b & S64);
	if (min)
		return gt64(a, b) ? b : a;
	return gt64(a, b) ? a : b;
}

/* ------------------------------------------------------ conditions, IT */

static int cond_pass(uint32_t cond, uint32_t psr)
{
	int n = (psr >> 31) & 1, z = (psr >> 30) & 1;
	int cf = (psr >> 29) & 1, v = (psr >> 28) & 1, r;

	switch (cond >> 1) {
	case 0: r = z; break;
	case 1: r = cf; break;
	case 2: r = n; break;
	case 3: r = v; break;
	case 4: r = cf && !z; break;
	case 5: r = n == v; break;
	case 6: r = n == v && !z; break;
	default: return 1;		/* AL, and 0xF (unconditional) */
	}
	return (cond & 1) ? !r : r;
}

static uint32_t itstate(uint32_t psr)
{
	return ((psr >> 8) & 0xfc) | ((psr >> 25) & 3);
}

/* same as it_advance() in arch/arm/probes/decode.h */
static uint32_t v8e_it_advance(uint32_t cpsr)
{
	if ((cpsr & 0x06000400) == 0) {
		cpsr &= ~0x0600fc00u;
	} else {
		const uint32_t mask = 0x06001c00;
		uint32_t it = cpsr & mask;

		it <<= 1;
		it |= it >> (27 - 10);
		it &= mask;
		cpsr &= ~mask;
		cpsr |= it;
	}
	return cpsr;
}

/* ------------------------------------------------------- classification */

/* Thumb-2 Advanced SIMD data processing (111U 1111 ...) -> ARM (1111 001U ...) */
static uint32_t t2a(uint32_t t)
{
	if ((t & 0xef000000) == 0xef000000)
		return 0xf2000000 | ((t >> 4) & 0x01000000) | (t & 0x00ffffff);
	return t;
}

static int is_vrint_neon_op(uint32_t a)
{
	uint32_t op = (a >> 7) & 7;

	return op != 4 && op != 6;
}

int v8emu_classify(uint32_t insn, int thumb)
{
	uint32_t a, cond;

	if (thumb) {
		if ((insn & 0xfff0f0f0) == 0xfb90f0f0) return V8E_SDIV;
		if ((insn & 0xfff0f0f0) == 0xfbb0f0f0) return V8E_UDIV;
		if ((insn & 0xf0000000) != 0xe0000000 && (insn & 0xf0000000) != 0xf0000000)
			return V8E_NONE;
		a = t2a(insn);
	} else {
		a = insn;
		cond = a >> 28;
		if (cond != 0xf) {
			if ((a & 0x0ff0f0f0) == 0x0710f010) return V8E_SDIV;
			if ((a & 0x0ff0f0f0) == 0x0730f010) return V8E_UDIV;
		}
	}
	cond = a >> 28;
	if (cond != 0xf) {
		if ((a & 0x0fb00e10) == 0x0ea00a00 || (a & 0x0fb00e10) == 0x0e900a00)
			return V8E_VFMA;
		if ((a & 0x0fbf0e50) == 0x0eb60a40 || (a & 0x0fbf0ed0) == 0x0eb70a40)
			return V8E_VRINT;
		return V8E_NONE;
	}
	if ((a & 0xff800e50) == 0xfe000a00) return V8E_VSEL;
	if ((a & 0xffb00e10) == 0xfe800a00) return V8E_VMAXNM;
	if ((a & 0xffbc0ed0) == 0xfeb80a40) return V8E_VRINT;
	if ((a & 0xffbc0e50) == 0xfebc0a40) return V8E_VCVT;
	if ((a & 0xff900f10) == 0xf2000c10) return V8E_VFMA_NEON;
	if ((a & 0xff900f10) == 0xf3000f10) return V8E_VMAXNM_NEON;
	if ((a & 0xffbf0c10) == 0xf3ba0400 && is_vrint_neon_op(a)) return V8E_VRINT_NEON;
	if ((a & 0xffbf0c10) == 0xf3bb0000) return V8E_VCVT_NEON;
	return V8E_NONE;
}

/* ------------------------------------------------------------- execute */

static int q_regs_ok(uint32_t a, int three)
{
	if (!(a & (1u << 6)))			/* Q == 0 */
		return 1;
	if ((a >> 12) & 1) return 0;		/* Vd<0> */
	if (a & 1) return 0;			/* Vm<0> */
	if (three && ((a >> 16) & 1)) return 0;	/* Vn<0> */
	return 1;
}

static int exec_fp(struct v8emu_regs *st, uint32_t a, int cls)
{
	struct fpc c;
	int dbl = (a >> 8) & 1, i, lanes;

	switch (cls) {
	case V8E_VFMA: {
		int op = (a >> 6) & 1, fused_neg = ((a >> 20) & 3) == 1;
		/* 1D10: op0 VFMA, op1 VFMS.  1D01: op1 VFNMA, op0 VFNMS */
		int neg_n = op, neg_d = fused_neg;

		fpc_scalar(&c, *st->fpscr);
		if (dbl) {
			uint64_t d = st->d[REG_DD(a)], n = st->d[REG_DN(a)], m = st->d[REG_DM(a)];

			if (neg_n) n ^= S64;
			if (neg_d) d ^= S64;
			st->d[REG_DD(a)] = fma64(&c, d, n, m);
		} else {
			uint32_t d = gs(st, REG_SD(a)), n = gs(st, REG_SN(a)), m = gs(st, REG_SM(a));

			if (neg_n) n ^= S32;
			if (neg_d) d ^= S32;
			ss(st, REG_SD(a), fma32(&c, d, n, m));
		}
		break;
	}
	case V8E_VRINT: {
		uint_fast8_t rm;
		int exact = 0;

		fpc_scalar(&c, *st->fpscr);
		if ((a >> 28) == 0xf) {
			rm = rm_anpm[(a >> 16) & 3];
		} else if (((a >> 16) & 0xf) == 7) {		/* VRINTX */
			rm = c.rm;
			exact = 1;
		} else {
			rm = ((a >> 7) & 1) ? softfloat_round_minMag : c.rm; /* Z : R */
		}
		if (dbl)
			st->d[REG_DD(a)] = rint64(&c, st->d[REG_DM(a)], rm, exact);
		else
			ss(st, REG_SD(a), rint32(&c, gs(st, REG_SM(a)), rm, exact));
		break;
	}
	case V8E_VCVT: {
		uint_fast8_t rm = rm_anpm[(a >> 16) & 3];
		int uns = !((a >> 7) & 1);

		fpc_scalar(&c, *st->fpscr);
		if (dbl)
			ss(st, REG_SD(a), cvt64(&c, st->d[REG_DM(a)], rm, uns));
		else
			ss(st, REG_SD(a), cvt32(&c, gs(st, REG_SM(a)), rm, uns));
		break;
	}
	case V8E_VSEL: {
		static const uint8_t cc2cond[4] = { 0x0, 0x6, 0xa, 0xc }; /* EQ VS GE GT */
		int t = cond_pass(cc2cond[(a >> 20) & 3], *st->cpsr);

		c.flags = 0;
		if (dbl)
			st->d[REG_DD(a)] = t ? st->d[REG_DN(a)] : st->d[REG_DM(a)];
		else
			ss(st, REG_SD(a), t ? gs(st, REG_SN(a)) : gs(st, REG_SM(a)));
		break;
	}
	case V8E_VMAXNM: {
		int min = (a >> 6) & 1;

		fpc_scalar(&c, *st->fpscr);
		if (dbl)
			st->d[REG_DD(a)] = maxnm64(&c, st->d[REG_DN(a)], st->d[REG_DM(a)], min);
		else
			ss(st, REG_SD(a), maxnm32(&c, gs(st, REG_SN(a)), gs(st, REG_SM(a)), min));
		break;
	}
	case V8E_VFMA_NEON:
	case V8E_VMAXNM_NEON: {
		uint32_t n[4], m[4], d[4];
		unsigned int sd = REG_DD(a) * 2, sn = REG_DN(a) * 2, sm = REG_DM(a) * 2;
		int op = (a >> 21) & 1;

		if (!q_regs_ok(a, 1))
			return 0;
		lanes = (a & (1u << 6)) ? 4 : 2;
		fpc_neon(&c);
		for (i = 0; i < lanes; i++) {
			n[i] = gs(st, sn + i);
			m[i] = gs(st, sm + i);
			d[i] = gs(st, sd + i);
		}
		for (i = 0; i < lanes; i++) {
			if (cls == V8E_VFMA_NEON)
				d[i] = fma32(&c, d[i], op ? n[i] ^ S32 : n[i], m[i]);
			else
				d[i] = maxnm32(&c, n[i], m[i], op);
		}
		for (i = 0; i < lanes; i++)
			ss(st, sd + i, d[i]);
		break;
	}
	case V8E_VRINT_NEON:
	case V8E_VCVT_NEON: {
		static const uint_fast8_t vr_rm[8] = {
			softfloat_round_near_even, softfloat_round_near_even,
			softfloat_round_near_maxMag, softfloat_round_minMag,
			0, softfloat_round_min, 0, softfloat_round_max
		};
		uint32_t m[4];
		unsigned int sd = REG_DD(a) * 2, sm = REG_DM(a) * 2;

		if (!q_regs_ok(a, 0))
			return 0;
		lanes = (a & (1u << 6)) ? 4 : 2;
		fpc_neon(&c);
		for (i = 0; i < lanes; i++)
			m[i] = gs(st, sm + i);
		for (i = 0; i < lanes; i++) {
			if (cls == V8E_VRINT_NEON) {
				uint32_t op = (a >> 7) & 7;

				m[i] = rint32(&c, m[i], vr_rm[op], op == 1);
			} else {
				m[i] = cvt32(&c, m[i], rm_anpm[(a >> 8) & 3], (a >> 7) & 1);
			}
		}
		for (i = 0; i < lanes; i++)
			ss(st, sd + i, m[i]);
		break;
	}
	default:
		return 0;
	}
	*st->fpscr |= c.flags;
	return 1;
}

static int exec_div(struct v8emu_regs *st, uint32_t insn, int thumb, int cls)
{
	unsigned int rd, rn, rm;
	uint32_t n, m, r;

	if (thumb) {
		rn = (insn >> 16) & 15; rd = (insn >> 8) & 15; rm = insn & 15;
	} else {
		rd = (insn >> 16) & 15; rm = (insn >> 8) & 15; rn = insn & 15;
	}
	if (rd == 15 || rn == 15 || rm == 15)
		return 0;
	n = st->r[rn];
	m = st->r[rm];
	if (m == 0)
		r = 0;
	else if (cls == V8E_UDIV)
		r = n / m;
	else if (n == 0x80000000u && m == 0xffffffffu)
		r = 0x80000000u;
	else
		r = (uint32_t)((int32_t)n / (int32_t)m);
	st->r[rd] = r;
	return 1;
}

int v8emu_exec(struct v8emu_regs *st, uint32_t insn, int thumb)
{
	int cls = v8emu_classify(insn, thumb);
	uint32_t cond, a = thumb ? t2a(insn) : insn;

	if (cls == V8E_NONE)
		return V8E_NONE;
	if (thumb) {
		uint32_t it = itstate(*st->cpsr);

		cond = (it & 0xf) ? (it >> 4) : 0xe;
	} else {
		cond = insn >> 28;
	}
	if (cond_pass(cond, *st->cpsr)) {
		int ok;

		if (cls == V8E_SDIV || cls == V8E_UDIV)
			ok = exec_div(st, insn, thumb, cls);
		else if (!st->d)
			ok = 0;
		else
			ok = exec_fp(st, a, cls);
		if (!ok)
			return V8E_NONE;
	}
	st->r[15] += 4;
	if (thumb)
		*st->cpsr = v8e_it_advance(*st->cpsr);
	return cls;
}
