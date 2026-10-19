#ifndef _EFIBOOT_LUA_TIME_H
#define _EFIBOOT_LUA_TIME_H

#include <sys/types.h>

/*
 * lstate.c seeds its string hash with time() and an address.  getsecs() is
 * what this loader has -- seconds since it started, which is not an epoch
 * but is exactly as much entropy as time() would give a machine whose clock
 * the firmware has just handed over.
 */
unsigned int getsecs(void);		/* efigetsecs.c */

#define time(p)		((time_t)getsecs())

#endif
