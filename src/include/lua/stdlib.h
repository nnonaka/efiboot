#ifndef _EFIBOOT_LUA_STDLIB_H
#define _EFIBOOT_LUA_STDLIB_H

#include <sys/types.h>
#include <lib/libsa/stand.h>

/*
 * Lua's own allocation goes through lua_Alloc (src/lua_efiboot.c), but
 * lauxlib's default allocator and FreeBSD's lstd.c still call malloc/free,
 * and libsa has alloc()/dealloc(), which need the size back.  The wrappers
 * in src/lua_efiboot.c keep it in a header ahead of the block.
 *
 * The rest is number parsing and the two exits.  strtoll is libsa's; this
 * build has no floating point, so FreeBSD's luaconf.local.h points
 * lua_str2number at strtoll and strtod never appears.
 */
void	*malloc(size_t);
void	*realloc(void *, size_t);
void	 free(void *);

long long	 strtoll(const char *, char **, int);
/* lcode.c needs abs(); libkern has it as a static inline. */
static __inline int abs(int n) { return n < 0 ? -n : n; }
unsigned long long strtoull(const char *, char **, int);

#define strtol(p, e, b)		((long)strtoll((p), (e), (b)))
#define strtoul(p, e, b)	((unsigned long)strtoull((p), (e), (b)))
/*
 * Not panic() directly: FreeBSD's luaconf.local.h renames that to
 * lua_panic, which is lauxlib.c's own static function.
 */
void	lua_efi_abort(const char *) __attribute__((__noreturn__));

#define abort()			lua_efi_abort("lua: abort")
#define exit(n)			lua_efi_abort("lua: exit")

#endif
