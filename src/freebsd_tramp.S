/*
 * Trampoline into a FreeBSD/amd64 kernel.
 *
 * Reimplementation of amd64_tramp from FreeBSD's
 * stand/efi/loader/arch/amd64/amd64_tramp.S, without the staging copy step
 * (this loader puts the kernel at its final physical address directly).
 *
 * The code is copied into a page below 4GB before use, so that it stays
 * mapped by the 1:1 mapping of both the firmware's page tables and the ones
 * built for the kernel.  It must therefore be position independent.
 *
 * freebsd_tramp(stack, kernend, modulep, pt4, entry):
 *	%rdi	temporary stack
 *	%rsi	kernend	    (loader space, kernel reads it at 8(%rbp))
 *	%rdx	modulep	    (loader space, kernel reads it at 4(%rbp))
 *	%rcx	pt4	    physical address of the PML4
 *	%r8	entry	    kernel entry point (virtual)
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
	pushq	%rsi			/* kernend */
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
