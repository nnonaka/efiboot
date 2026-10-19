#ifndef _EFIBOOT_LUA_MACHINE_INTTYPES_H
#define _EFIBOOT_LUA_MACHINE_INTTYPES_H

/*
 * FreeBSD's luaconf.local.h includes this for PRId64, which it uses as
 * LUA_NUMBER_FMT.  NetBSD keeps those macros in <machine/int_fmtio.h>.
 */
#include <machine/int_fmtio.h>

#endif
