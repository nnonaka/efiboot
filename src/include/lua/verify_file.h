#ifndef _EFIBOOT_LUA_VERIFY_FILE_H
#define _EFIBOOT_LUA_VERIFY_FILE_H

/*
 * FreeBSD's lstd.c calls verify_file() when it opens one, which on FreeBSD
 * is the loader's signature checking (stand/libsa/verify_file.c, built only
 * with LOADER_VERIEXEC).  This loader has no such thing -- nothing here
 * verifies a kernel either -- so files open unverified, which is what
 * FreeBSD's own build does without LOADER_VERIEXEC.
 *
 * If signature checking ever arrives here, this is where it hooks in.
 */
#define VE_GUESS	0

static __inline int
verify_file(int fd __unused, const char *path __unused, size_t len __unused,
    int severity __unused, const char *func __unused)
{

	return 0;		/* VE_UNVERIFIED_OK */
}

#endif
