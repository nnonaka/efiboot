/*
 * The libsa globals that are still used, replacing lib/libsa/globals.c.
 *
 * The vendored file defines these with the types from <netinet/in.h> and
 * <net/if_ether.h>, which is one of the two reasons the networking header
 * trees had to be vendored (the other is <lib/libsa/net.h> itself; see
 * src/include/lib/libsa/net.h).  bootfile and rootpath are what boot.c and
 * devopen() use; the addresses are what src/efinet_pxe.c publishes after the
 * firmware's DHCP, for the "dev" command and BTINFO_NETIF to pick up.
 *
 * Dropped, with no user left in a built source: bcea (the broadcast ethernet
 * address) and gateip.
 */

#include <sys/param.h>

#include <lib/libsa/stand.h>
#include <lib/libsa/net.h>

char	rootpath[FNAME_SIZE];		/* root mount path */
char	bootfile[FNAME_SIZE];		/* what DHCP said to boot */
char	hostname[FNAME_SIZE];		/* our hostname */
struct	in_addr myip;			/* my ip address */
struct	in_addr rootip;			/* next-server ip address */
n_long	netmask = 0xffffff00;		/* subnet mask */
