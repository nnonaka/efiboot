/*
 * What is left of <lib/libsa/net.h> once libsa's IP stack is not built.
 *
 * sys/stand/efiboot/efiboot.h includes <net.h>, so every source in the
 * bootloader pulls this in, and the vendored header pulls in
 * <net/if_ether.h>, <netinet/in.h>, <netinet/in_systm.h> and
 * <lib/libsa/iodesc.h> with it -- which is why sys/{net,netinet,netinet6,altq}
 * had to be vendored at all.  Nothing reachable needs any of that any more:
 * DHCP and TFTP are the firmware's (src/efinet_pxe.c), so what remains of
 * net.h is the handful of names that the loader itself still uses.
 *
 * This file shadows the vendored header -- src/include comes first in the
 * include path -- rather than patching it, since sys/ is a verbatim
 * snapshot.  The symbols live in src/globals.c, which likewise replaces
 * lib/libsa/globals.c.
 *
 * What was dropped, with no user left in a built source: bcea, gateip,
 * MACPY/SAMENET/BA, the packet size and timeout constants, arp/rarp,
 * sendether/readether, sendip/readip, sendudp/readudp, tcp, sendrecv,
 * ether_sprintf, ip_cksum, and struct iodesc.
 */

#ifndef _EFIBOOT_LIBSA_NET_H
#define _EFIBOOT_LIBSA_NET_H

#include <sys/types.h>

/* <netinet/in.h> */
struct in_addr {
	uint32_t	s_addr;
};
#define	INADDR_ANY	((uint32_t)0x00000000)

/* <netinet/in_systm.h> */
typedef uint16_t	n_short;	/* short as received from the net */
typedef uint32_t	n_long;		/* long as received from the net */

/*
 * <lib/libsa/iodesc.h>, which defines these to avoid a 64 bit time_t in
 * libsa code.  Same spelling, so a source that still includes iodesc.h
 * itself sees identical typedefs.
 */
#ifdef _STANDALONE
typedef unsigned int	satime_t;
typedef int		saseconds_t;
#else
typedef time_t		satime_t;
typedef time_t		saseconds_t;
#endif

#define FNAME_SIZE	128

extern	char rootpath[FNAME_SIZE];	/* root mount path */
extern	char bootfile[FNAME_SIZE];	/* what DHCP said to boot */
extern	char hostname[FNAME_SIZE];	/* our hostname */
extern	struct in_addr myip;		/* my ip address */
extern	struct in_addr rootip;		/* next-server ip address */
extern	n_long netmask;			/* subnet mask */

satime_t	getsecs(void);		/* sys/stand/efiboot/efigetsecs.c */

#endif /* !_EFIBOOT_LIBSA_NET_H */
