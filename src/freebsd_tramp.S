/*
 * Trampoline into a FreeBSD/amd64 kernel.
 *
 * Reimplementation of amd64_tramp from FreeBSD's
 * stand/efi/loader/arch/amd64/amd64_tramp.S, with the staging copy inlined the
 * way 12.x's amd64_tramp_inline does it: a kernel that has to run at a fixed
 * physical address is loaded somewhere the firmware was willing to give us and
 * copied down here, once nothing is left that could care.
 *
 * The code is copied into a page below 4GB before use, so that it stays
 * mapped by the 1:1 mapping of both the firmware's page tables and the ones
 * built for the kernel.  It must therefore be position independent.
 *
 * freebsd_tramp(stack, kernend, modulep, pt4, entry, copy):
 *	%rdi	temporary stack
 *	%rsi	kernend	    (loader space, kernel reads it at 8(%rbp))
 *	%rdx	modulep	    (loader space, kernel reads it at 4(%rbp))
 *	%rcx	pt4	    physical address of the PML4
 *	%r8	entry	    kernel entry point (virtual)
 *	%r9	copy	    struct fbsd_copy *, or NULL for no copy
 *
 * sys/amd64/amd64/locore.S:btext does
 *	movq %rsp,%rbp ; movl 4(%rbp),%edi ; movl 8(%rbp),%esi
 * so modulep has to be the upper half of the first quadword on the stack and
 * kernend the lower half of the second -- hence the shift below.
 */

	.text
	.globl	freebsd_tramp
	.type	freebsd_tramp,%function
freebsd_tramp:
	cli				/* no interrupts from here on */
	movq	%rdi,%rsp		/* switch to the temporary stack */

	/*
	 * The copy descriptor is read out before the first store, because it
	 * may well be inside the range about to be overwritten -- that range
	 * holds whatever the firmware had in low memory, including, possibly,
	 * this loader's own image and heap.  Nothing below touches memory
	 * again except through the registers loaded here.
	 */
	testq	%r9,%r9
	jz	2f
	movq	0(%r9),%r10		/* dst */
	movq	8(%r9),%r11		/* src */
	movq	16(%r9),%rax		/* len, a multiple of 8 */
	addq	%r11,%rax		/* src end */
	subq	%r11,%r10		/* dst - src, dst being the lower */
	cmpq	%rax,%r11
	jnb	2f
1:	movq	(%r11),%r9
	movq	%r9,(%r11,%r10)
	addq	$8,%r11
	cmpq	%rax,%r11
	jb	1b

2:	pushq	%rsi			/* kernend */
	salq	$32,%rdx		/* modulep goes in the upper half */
	pushq	%rdx
	pushq	%r8			/* kernel entry */
	movq	%rcx,%cr3		/* switch page tables */
	ret				/* "return" into the kernel */
freebsd_tramp_end:

	.data
	.globl	freebsd_tramp_size
freebsd_tramp_size:
	.long	freebsd_tramp_end - freebsd_tramp
