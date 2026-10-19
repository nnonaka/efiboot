#ifndef _EFIBOOT_LUA_FCNTL_H
#define _EFIBOOT_LUA_FCNTL_H

/*
 * FreeBSD's lstd.c takes these from its own <stand.h>; libsa's does not have
 * them, and <sys/fcntl.h> cannot simply be included here because it also
 * declares open(3), which libsa declares differently.  So: just the five
 * flags lstd.c names, with the values <sys/fcntl.h> gives them.
 *
 * libsa's open() looks at the low two bits only, so the create and truncate
 * flags go the same way there as a write ever does: nowhere.  Nothing in
 * this loader opens a file for writing.
 */
#define O_RDONLY	0x00000000
#define O_WRONLY	0x00000001
#define O_RDWR		0x00000002
#define O_CREAT		0x00000200
#define O_TRUNC		0x00000400

#endif
