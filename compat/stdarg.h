/*
 * Stand-in for the <stdarg.h> the NetBSD sysroot would provide.
 *
 * gnu-efi is built with -DGNU_EFI_USE_EXTERNAL_STDARG so that it shares
 * NetBSD's va_list with libsa instead of defining its own (which would
 * redefine the va_* macros that <sys/stdarg.h> already set up).  In that mode
 * gnu-efi expects <stdarg.h> to also provide the ms_va_* flavour its x86_64
 * printf entry points use, so define those here the same way
 * inc/efistdarg.h would.
 */

#ifndef _EFIBOOT_COMPAT_STDARG_H
#define _EFIBOOT_COMPAT_STDARG_H

#include <sys/stdarg.h>

#ifndef ms_va_start
#if defined(__x86_64__)
typedef __builtin_ms_va_list ms_va_list;
#define ms_va_start(v,l)	__builtin_ms_va_start(v,l)
#define ms_va_end(v)		__builtin_ms_va_end(v)
#define ms_va_arg(v,l)		__builtin_va_arg(v,l)	/* no ms variant */
#define ms_va_copy(d,s)		__builtin_ms_va_copy(d,s)
#else
typedef __builtin_va_list ms_va_list;
#define ms_va_start(v,l)	__builtin_va_start(v,l)
#define ms_va_end(v)		__builtin_va_end(v)
#define ms_va_arg(v,l)		__builtin_va_arg(v,l)
#define ms_va_copy(d,s)		__builtin_va_copy(d,s)
#endif
#endif /* !ms_va_start */

#endif /* !_EFIBOOT_COMPAT_STDARG_H */
