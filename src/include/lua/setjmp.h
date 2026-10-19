#ifndef _EFIBOOT_LUA_SETJMP_H
#define _EFIBOOT_LUA_SETJMP_H

/*
 * ldo.c wants setjmp() for the error path (luaD_rawrunprotected).  libsa has
 * none; gnu-efi does, in lib/<arch>/setjmp.S, already linked into
 * libgnuefi.a, and efisetjmp.h is what declares it.  efi.h comes first
 * because the declaration is in UEFI types.
 */
#include <efi.h>
#include <efisetjmp.h>

#endif
