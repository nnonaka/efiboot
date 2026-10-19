#ifndef _EFIBOOT_LUA_STDIO_H
#define _EFIBOOT_LUA_STDIO_H

#include <sys/types.h>
#include <lib/libsa/stand.h>	/* printf, snprintf, vsnprintf */

/*
 * FreeBSD's lstd.h defines the FILE and DIR shims Lua's file handling needs
 * and is pulled in by luaconf.local.h, so this header only has to cover the
 * printf family.  BUFSIZ and EOF come from lstd.h as well.
 */
#define sprintf(b, ...)	snprintf((b), 1024, __VA_ARGS__)

#endif
