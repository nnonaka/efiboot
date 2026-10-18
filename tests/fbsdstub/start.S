/*
 * Entry point, mimicking sys/amd64/amd64/locore.S:btext.
 */
	.text
	.globl	btext
btext:
	pushq	$0x002			/* PSL_KERNEL-ish: IF off, reserved */
	popfq
	movq	%rsp,%rbp		/* the loader's stack */
	movq	$bootstack,%rsp
	movl	4(%rbp),%edi		/* modulep */
	movl	8(%rbp),%esi		/* kernend */
	xorq	%rbp,%rbp
	call	stub_main
0:	hlt
	jmp	0b

/* A FreeBSD ABI note, the other thing exec_freebsd_probe() looks for. */
	.section .note.tag,"a",%note
	.p2align 2
	.long	8			/* namesz: "FreeBSD\0" */
	.long	4			/* descsz */
	.long	1			/* NT_FREEBSD_ABI_TAG */
	.asciz	"FreeBSD"
	.long	1400097			/* __FreeBSD_version */

	.bss
	.p2align 12
	.space	0x4000
bootstack:
