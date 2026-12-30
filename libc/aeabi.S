/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * What the compiler calls on an ARM without a division of its own: three
 * instructions for each bit of the result, and only for those it has. */
	.syntax unified
	.arm
	.text

#define FUNCTION(name) .section .text.name,"ax",%progbits; .global name; \
	.type name,%function; .p2align 2; name

/* r0 / r1 -> r0, the rest in r1. Changes r2, r3 and the flags. */
FUNCTION(__aeabi_uidivmod):
	cmp	r1, #0
	beq	9f
	clz	r2, r0
	clz	r3, r1
	subs	r3, r3, r2
	movmi	r1, r0
	movmi	r0, #0
	bxmi	lr
	rsb	r3, r3, #31
	mov	r2, #0
	add	r3, r3, r3, lsl #1
	add	pc, pc, r3, lsl #2
	nop
	.set	bit, 31
	.rept	32
	cmp	r0, r1, lsl #bit
	adc	r2, r2, r2
	subcs	r0, r0, r1, lsl #bit
	.set	bit, bit - 1
	.endr
	mov	r1, r0
	mov	r0, r2
	bx	lr
9:	mov	r1, r0
	mov	r0, #0
	bx	lr

FUNCTION(__aeabi_uidiv):
	b	__aeabi_uidivmod
FUNCTION(__udivsi3):
	b	__aeabi_uidivmod
FUNCTION(__umodsi3):
	push	{r4, lr}
	bl	__aeabi_uidivmod
	mov	r0, r1
	pop	{r4, pc}

FUNCTION(__aeabi_idivmod):
	push	{r4, lr}
	eor	r4, r0, r1
	bic	r4, r4, #1
	orr	r4, r4, r0, lsr #31	/* bit 31: the result's sign, 0: the rest's */
	cmp	r0, #0
	rsbmi	r0, r0, #0
	cmp	r1, #0
	rsbmi	r1, r1, #0
	bl	__aeabi_uidivmod
	cmp	r4, #0
	rsbmi	r0, r0, #0
	tst	r4, #1
	rsbne	r1, r1, #0
	pop	{r4, pc}

FUNCTION(__aeabi_idiv):
	b	__aeabi_idivmod
FUNCTION(__divsi3):
	b	__aeabi_idivmod
FUNCTION(__modsi3):
	push	{r4, lr}
	bl	__aeabi_idivmod
	mov	r0, r1
	pop	{r4, pc}

/* r0:r1 / r2:r3 -> r0:r1, the rest in r2:r3. */
FUNCTION(__aeabi_uldivmod):
	push	{r4, lr}
	sub	sp, sp, #16
	add	r4, sp, #8
	str	r4, [sp]
	bl	__udivmoddi4
	ldrd	r2, r3, [sp, #8]
	add	sp, sp, #16
	pop	{r4, pc}

FUNCTION(__aeabi_ldivmod):
	push	{r4, r5, r6, lr}
	sub	sp, sp, #16
	mov	r4, r1			/* the rest has the first number's sign */
	eor	r5, r1, r3
	cmp	r1, #0
	bge	1f
	rsbs	r0, r0, #0
	rsc	r1, r1, #0
1:	cmp	r3, #0
	bge	2f
	rsbs	r2, r2, #0
	rsc	r3, r3, #0
2:	add	r6, sp, #8
	str	r6, [sp]
	bl	__udivmoddi4
	ldrd	r2, r3, [sp, #8]
	cmp	r5, #0
	bge	3f
	rsbs	r0, r0, #0
	rsc	r1, r1, #0
3:	cmp	r4, #0
	bge	4f
	rsbs	r2, r2, #0
	rsc	r3, r3, #0
4:	add	sp, sp, #16
	pop	{r4, r5, r6, pc}

FUNCTION(__aeabi_idiv0):
	bx	lr
FUNCTION(__aeabi_ldiv0):
	bx	lr

#define ALIAS(name, target) FUNCTION(name): b target
ALIAS(__aeabi_memcpy, memcpy)
ALIAS(__aeabi_memcpy4, memcpy)
ALIAS(__aeabi_memcpy8, memcpy)
ALIAS(__aeabi_memmove, memmove)
ALIAS(__aeabi_memmove4, memmove)
ALIAS(__aeabi_memmove8, memmove)
/* (place, size, byte): the last two the other way round than memset. */
FUNCTION(__aeabi_memset):
	mov	r3, r1
	mov	r1, r2
	mov	r2, r3
	b	memset
FUNCTION(__aeabi_memset4):
	b	__aeabi_memset
FUNCTION(__aeabi_memset8):
	b	__aeabi_memset
FUNCTION(__aeabi_memclr):
	mov	r2, r1
	mov	r1, #0
	b	memset
FUNCTION(__aeabi_memclr4):
	b	__aeabi_memclr
FUNCTION(__aeabi_memclr8):
	b	__aeabi_memclr

/* Comparisons for code that has them called (Rust's core). */
	.fpu	vfpv2
#define COMPARE_D(name, yes) FUNCTION(__aeabi_dcmp##name): vmov d0, r0, r1; \
	vmov d1, r2, r3; vcmp.f64 d0, d1; vmrs APSR_nzcv, fpscr; mov r0, #0; mov##yes r0, #1; bx lr
#define COMPARE_F(name, yes) FUNCTION(__aeabi_fcmp##name): vmov s0, r0; \
	vmov s1, r1; vcmp.f32 s0, s1; vmrs APSR_nzcv, fpscr; mov r0, #0; mov##yes r0, #1; bx lr
COMPARE_D(eq, eq)
COMPARE_D(lt, mi)
COMPARE_D(le, ls)
COMPARE_D(ge, ge)
COMPARE_D(gt, gt)
COMPARE_F(eq, eq)
COMPARE_F(lt, mi)
COMPARE_F(le, ls)
COMPARE_F(ge, ge)
COMPARE_F(gt, gt)

	.section .note.GNU-stack,"",%progbits
