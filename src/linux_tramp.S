/*
 * Hand over to a Linux/x86-64 kernel.
 *
 * Documentation/arch/x86/boot.rst, "64-bit BOOT PROTOCOL": the kernel is
 * entered with a GDT holding flat descriptors at __BOOT_CS (0x10) and
 * __BOOT_DS (0x18), CS/DS/ES/SS set from them, interrupts off, the direction
 * flag clear, and %rsi pointing at the zero page.  Paging stays as the
 * firmware left it, which identity maps everything we loaded.
 *
 * Same shape as Limine's linux_spinup64 in
 * common/protos/linux_64.asm_uefi_x86_64 (BSD-2-Clause, Copyright (C)
 * 2019-2026 Mintsuki and contributors).
 *
 * linux_tramp(entry, boot_params): %rdi = entry, %rsi = zero page.
 */

	.data
	.p2align 4
linux_gdt:
	.quad	0			/* null */
	.quad	0			/* unused, so that CS lands on 0x10 */
	.word	0xffff, 0x0000		/* 0x10: flat 64-bit code */
	.byte	0x00, 0x9b, 0xaf, 0x00
	.word	0xffff, 0x0000		/* 0x18: flat data */
	.byte	0x00, 0x93, 0x8f, 0x00
linux_gdt_end:

	.p2align 4
linux_gdt_ptr:
	.word	linux_gdt_end - linux_gdt - 1
	.quad	linux_gdt

	.text
	.globl	linux_tramp
	.type	linux_tramp,%function
linux_tramp:
	cli
	cld

	lgdt	linux_gdt_ptr(%rip)

	/* Reload CS with a far return; %rsi (the zero page) is untouched. */
	leaq	1f(%rip),%rax
	pushq	$0x10
	pushq	%rax
	lretq
1:
	movl	$0x18,%eax
	movl	%eax,%ds
	movl	%eax,%es
	movl	%eax,%fs
	movl	%eax,%gs
	movl	%eax,%ss

	movq	%rdi,%rax		/* entry */
	xorl	%ebp,%ebp
	xorl	%edi,%edi
	xorl	%ebx,%ebx

	jmp	*%rax

#if defined(__ELF__) && defined(__linux__)
	.section .note.GNU-stack,"",%progbits
#endif
