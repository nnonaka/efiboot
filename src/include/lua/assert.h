#ifndef _EFIBOOT_LUA_ASSERT_H
#define _EFIBOOT_LUA_ASSERT_H

/* Lua only uses this under LUAI_ASSERT, which this build does not set. */
#define assert(e)	((void)0)

#endif
