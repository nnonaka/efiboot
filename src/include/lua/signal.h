#ifndef _EFIBOOT_LUA_SIGNAL_H
#define _EFIBOOT_LUA_SIGNAL_H

/*
 * lstate.h wants sig_atomic_t for l_signalT, the type of the VM's hook
 * flag.  There are no signals here; the type is all Lua uses.
 */
typedef int	sig_atomic_t;

#endif
