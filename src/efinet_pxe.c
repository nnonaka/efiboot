/*
 * UEFI native network support for efiboot.
 *
 * This replaces sys/stand/efiboot/{efinet.c,dev_net.c,efipxe.c} and libsa's
 * IP stack: DHCP and TFTP are left to the firmware, through
 * EFI_PXE_BASE_CODE.Dhcp() and EFI_PXE_BASE_CODE.Mtftp(), instead of being
 * spoken by libsa over the Simple Network Protocol.
 *
 * The efi_net_* entry points keep the signatures and the behaviour the rest
 * of efiboot expects (efiboot.c probes, boot.c's "dev" command lists, efifdt.c
 * asks for the booted MAC address), so no file under sys/ changes.
 *
 * The TFTP file system is derived from OpenBSD's efipxe.c:
 *	Copyright (c) 2017 Patrick Wildt <patrick@blueri.se>
 * The device path matching and interface probing follow NetBSD's efinet.c and
 * efipxe.c:
 *	Copyright (c) 2018 Jared McNeill <jmcneill@invisible.ca>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS.  IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#include <sys/param.h>
#include <sys/stat.h>

#include "efiboot.h"

#include <netinet/in.h>
#include <netinet/in_systm.h>

#include <lib/libsa/net.h>		/* myip, rootip, netmask, bootfile */
#include <lib/libsa/saerrno.h>

#include "devopen.h"
#include "efinet_pxe.h"

struct efinetpxe {
	EFI_PXE_BASE_CODE	*pxe;
	EFI_SIMPLE_NETWORK	*net;		/* for the MAC address only */
	EFI_MAC_ADDRESS		mac;
	UINT32			addrsz;
	EFI_IP_ADDRESS		servip;
	bool			bootdev;
	bool			configured;
};

static struct efinetpxe	*efinetpxes;
static int		 nefinetpxes;

/* The file system layer talks to the interface the device layer opened. */
struct efitftpfile {
	UINT8			*buf;
	size_t			 bufsize;
	off_t			 off;
	struct efinetpxe	*ep;
};

static const EFI_MAC_ADDRESS *
efinet_hwaddr(EFI_SIMPLE_NETWORK_MODE *mode)
{
	UINT32 i;

	/*
	 * Some firmware leaves PermanentAddress zeroed; fall back to the
	 * address the interface is actually using.  Same logic as efinet.c.
	 */
	for (i = 0; i < mode->HwAddressSize; i++)
		if (mode->PermanentAddress.Addr[i] != 0)
			return &mode->PermanentAddress;

	return &mode->CurrentAddress;
}

static bool
efinet_is_bootdev(EFI_DEVICE_PATH *dp)
{
	int depth;

	if (efi_bootdp == NULL || dp == NULL)
		return false;

	/*
	 * Either Hardware or Messaging Device Paths can be used here, see
	 * Sec 10.4.4 of UEFI Spec 2.10.  Try both.
	 */
	depth = efi_device_path_depth(efi_bootdp, HARDWARE_DEVICE_PATH);
	if (depth == -1)
		depth = efi_device_path_depth(efi_bootdp,
		    MESSAGING_DEVICE_PATH);
	if (depth == -1)
		return false;

	return efi_device_path_ncmp(efi_bootdp, dp, depth) == 0;
}

/*
 * Find the interfaces that offer EFI_PXE_BASE_CODE, one entry per MAC
 * address, and remember which one this image was loaded from.  Unlike the
 * libsa backend we do not require the firmware to have completed a DHCP
 * handshake already: if it has not, efi_net_dev_open() asks it to.
 */
void
efi_pxe_probe(void)
{
	EFI_PXE_BASE_CODE *pxe;
	EFI_SIMPLE_NETWORK *net;
	EFI_DEVICE_PATH *dp;
	EFI_HANDLE *handles;
	EFI_STATUS status;
	UINTN i, nhandles;
	struct efinetpxe *ep;
	int n;

	status = LibLocateHandle(ByProtocol, &PxeBaseCodeProtocol, NULL,
	    &nhandles, &handles);
	if (EFI_ERROR(status) || nhandles == 0)
		return;

	efinetpxes = alloc(nhandles * sizeof(*efinetpxes));
	if (efinetpxes == NULL)
		return;
	memset(efinetpxes, 0, nhandles * sizeof(*efinetpxes));

	for (i = 0; i < nhandles; i++) {
		status = uefi_call_wrapper(BS->HandleProtocol, 3, handles[i],
		    &PxeBaseCodeProtocol, (void **)&pxe);
		if (EFI_ERROR(status) || pxe->Mode == NULL)
			continue;

		status = uefi_call_wrapper(BS->HandleProtocol, 3, handles[i],
		    &SimpleNetworkProtocol, (void **)&net);
		if (EFI_ERROR(status) || net->Mode == NULL)
			continue;

		/* One entry per interface. */
		for (n = 0; n < nefinetpxes; n++) {
			ep = &efinetpxes[n];
			if (ep->addrsz == net->Mode->HwAddressSize &&
			    memcmp(ep->mac.Addr, efinet_hwaddr(net->Mode)->Addr,
			      ep->addrsz) == 0)
				break;
		}
		if (n < nefinetpxes)
			continue;

		ep = &efinetpxes[nefinetpxes++];
		ep->pxe = pxe;
		ep->net = net;
		ep->addrsz = net->Mode->HwAddressSize;
		memcpy(ep->mac.Addr, efinet_hwaddr(net->Mode)->Addr,
		    ep->addrsz);

		status = uefi_call_wrapper(BS->HandleProtocol, 3, handles[i],
		    &DevicePathProtocol, (void **)&dp);
		if (!EFI_ERROR(status))
			ep->bootdev = efinet_is_bootdev(dp);

		/*
		 * If this image came off the network, boot from it by
		 * default, so that a bare kernel name means netN:<kernel>.
		 * efinet.c does the same for the libsa backend.
		 */
		if (ep->bootdev) {
			char devname[9];

			snprintf(devname, sizeof(devname), "net%u",
			    (u_int)(nefinetpxes - 1));
			set_default_device(devname);
		}
	}
}

bool
efi_pxe_match_booted_interface(const EFI_MAC_ADDRESS *mac, UINT32 addrsz)
{
	const struct efinetpxe *ep;
	int n;

	for (n = 0; n < nefinetpxes; n++) {
		ep = &efinetpxes[n];
		if (ep->bootdev && ep->addrsz == addrsz &&
		    memcmp(ep->mac.Addr, mac->Addr, addrsz) == 0)
			return true;
	}
	return false;
}

void
efi_net_probe(void)
{
	/* Interfaces are discovered by efi_pxe_probe(), called just before. */
#ifdef EFIBOOT_DEBUG
	printf("%s: %d interface%s\n", __func__, nefinetpxes,
	    nefinetpxes == 1 ? "" : "s");
#endif
}

void
efi_net_show(void)
{
	const struct efinetpxe *ep;
	UINT32 x;
	int n;

	for (n = 0; n < nefinetpxes; n++) {
		ep = &efinetpxes[n];

		printf("net%d", n);
		for (x = 0; x < ep->addrsz; x++)
			printf("%c%02x", x == 0 ? ' ' : ':', ep->mac.Addr[x]);
		if (ep->bootdev)
			printf(" pxeboot");
		if (ep->pxe->Mode->DhcpAckReceived ||
		    ep->pxe->Mode->PxeReplyReceived)
			printf(" dhcp");
		printf("\n");
	}
}

int
efi_net_get_booted_interface_unit(void)
{
	int n;

	for (n = 0; n < nefinetpxes; n++)
		if (efinetpxes[n].bootdev)
			return n;

	return -1;
}

int
efi_net_get_booted_macaddr(uint8_t *mac)
{
	const struct efinetpxe *ep;
	int n;

	for (n = 0; n < nefinetpxes; n++) {
		ep = &efinetpxes[n];
		if (ep->bootdev && ep->addrsz == 6) {
			memcpy(mac, ep->mac.Addr, 6);
			return 0;
		}
	}

	return -1;
}

static void
efinet_print_addr(const char *what, const UINT8 *addr)
{
	printf("boot: %s: %u.%u.%u.%u\n", what,
	    addr[0], addr[1], addr[2], addr[3]);
}

/*
 * Let the firmware bring the interface up and run DHCP, then publish what it
 * learned where the rest of the bootloader looks for it.  rootpath is left
 * empty on purpose: there is no NFS client in this configuration, so
 * devopen() has to fall through to TFTP.
 */
static int
efinet_configure(struct efinetpxe *ep)
{
	EFI_PXE_BASE_CODE *pxe = ep->pxe;
	EFI_PXE_BASE_CODE_DHCPV4_PACKET *ack;
	EFI_STATUS status;

	if (ep->configured)
		return 0;

	if (!pxe->Mode->Started) {
		status = uefi_call_wrapper(pxe->Start, 2, pxe, FALSE);
		if (EFI_ERROR(status) && status != EFI_ALREADY_STARTED) {
			printf("net: cannot start PXE base code: %d\n",
			    (int)(status & ~EFI_ERROR_MASK));
			return EIO;
		}
	}

	if (!pxe->Mode->DhcpAckReceived && !pxe->Mode->PxeReplyReceived) {
		status = uefi_call_wrapper(pxe->Dhcp, 2, pxe, FALSE);
		if (EFI_ERROR(status)) {
			printf("net: DHCP failed: %d\n",
			    (int)(status & ~EFI_ERROR_MASK));
			return EIO;
		}
	}

	ack = &pxe->Mode->DhcpAck.Dhcpv4;

	memcpy(&myip, pxe->Mode->StationIp.v4.Addr, sizeof(myip));
	if (myip.s_addr == INADDR_ANY)
		memcpy(&myip, ack->BootpYiAddr, sizeof(myip));
	memcpy(&netmask, pxe->Mode->SubnetMask.v4.Addr, sizeof(netmask));

	memset(&ep->servip, 0, sizeof(ep->servip));
	memcpy(ep->servip.v4.Addr, ack->BootpSiAddr, 4);
	if (ep->servip.v4.Addr[0] == 0 && pxe->Mode->ProxyOfferReceived)
		memcpy(ep->servip.v4.Addr,
		    pxe->Mode->ProxyOffer.Dhcpv4.BootpSiAddr, 4);
	memcpy(&rootip, ep->servip.v4.Addr, sizeof(rootip));

	if (ack->BootpBootFile[0] != '\0' && bootfile[0] == '\0')
		strlcpy(bootfile, (const char *)ack->BootpBootFile,
		    sizeof(bootfile));

	efinet_print_addr("client ip", pxe->Mode->StationIp.v4.Addr);
	efinet_print_addr("server ip", ep->servip.v4.Addr);
	if (bootfile[0] != '\0')
		printf("boot: file name: %s\n", bootfile);

	ep->configured = true;

	return 0;
}

/*
 * devsw entry.  efi_net_open() has already picked the interface.
 */
int
efi_net_dev_open(struct open_file *f, ...)
{
	struct efinetpxe *ep;
	struct devdesc *desc;
	va_list ap;
	int error, unit;

	va_start(ap, f);
	desc = va_arg(ap, struct devdesc *);
	va_end(ap);

	unit = desc->d_unit;
	if (unit < 0 || unit >= nefinetpxes)
		return ENXIO;
	ep = &efinetpxes[unit];

	error = efinet_configure(ep);
	if (error != 0)
		return error;

	f->f_devdata = ep;

	return 0;
}

int
efi_net_dev_close(struct open_file *f)
{
	f->f_devdata = NULL;

	return 0;
}

int
efi_net_dev_strategy(void *devdata, int rw, daddr_t dblk, size_t size,
    void *buf, size_t *rsize)
{
	/* No block access over the network; everything goes through TFTP. */
	return EIO;
}

/*
 * "netN:path", or "path" when net is the default device.  Mirrors the
 * libsa backend's efi_net_open() so that boot.c and devopen.c do not care.
 */
int
efi_net_open(struct open_file *f, ...)
{
	char **file, pathbuf[PATH_MAX], *default_device, *path, *ep;
	const char *fname, *full_path;
	struct devdesc desc;
	intmax_t dev;
	va_list ap;
	int n, error;

	va_start(ap, f);
	fname = va_arg(ap, const char *);
	file = va_arg(ap, char **);
	va_end(ap);

	if (nefinetpxes == 0)
		return ENXIO;

	default_device = get_default_device();
	if (strchr(fname, ':') == NULL) {
		if (strlen(default_device) == 0)
			return EINVAL;
		snprintf(pathbuf, sizeof(pathbuf), "%s:%s", default_device,
		    fname);
		full_path = pathbuf;
		path = __UNCONST(fname);
	} else {
		full_path = fname;
		path = strchr(fname, ':') + 1;
	}

	if (strncmp(full_path, "net", 3) != 0)
		return EINVAL;
	dev = strtoimax(full_path + 3, &ep, 10);
	if (*ep != ':' || dev < 0 || dev >= nefinetpxes)
		return ENXIO;

	for (n = 0; n < ndevs; n++)
		if (strcmp(DEV_NAME(&devsw[n]), "net") == 0) {
			f->f_dev = &devsw[n];
			break;
		}
	if (n == ndevs)
		return ENXIO;

	*file = path;

	memset(&desc, 0, sizeof(desc));
	strlcpy(desc.d_name, "net", sizeof(desc.d_name));
	desc.d_unit = dev;

	error = DEV_OPEN(f->f_dev)(f, &desc);
	if (error != 0)
		return error;

	return 0;
}

/*
 * TFTP file system.  EFI_PXE_BASE_CODE.Mtftp() has no notion of a file
 * offset, so a file is fetched in one go and read()/seek() work out of that
 * buffer.  The buffer comes from AllocatePages() rather than the libsa heap
 * because a kernel is far bigger than the heap efiboot sets up.
 */
static int
efi_tftp_mtftp(struct efinetpxe *ep, EFI_PXE_BASE_CODE_TFTP_OPCODE op,
    void *buf, UINT64 *size, const char *path)
{
	EFI_STATUS status;

	status = uefi_call_wrapper(ep->pxe->Mtftp, 10, ep->pxe, op, buf,
	    FALSE, size, NULL, &ep->servip, __UNCONST(path), NULL, FALSE);

	return EFI_ERROR(status) ? (int)(status & ~EFI_ERROR_MASK) : 0;
}

__compactcall int
efi_tftp_open(const char *path, struct open_file *f)
{
	EFI_PHYSICAL_ADDRESS addr;
	EFI_STATUS status;
	struct efitftpfile *tf;
	struct efinetpxe *ep;
	UINT64 size;

	if (f->f_dev == NULL || strcmp(DEV_NAME(f->f_dev), "net") != 0)
		return EINVAL;

	ep = f->f_devdata;
	if (ep == NULL || !ep->configured)
		return ENXIO;

	if (*path == '/')
		path++;

	size = 0;
	if (efi_tftp_mtftp(ep, EFI_PXE_BASE_CODE_TFTP_GET_FILE_SIZE, NULL,
	    &size, path) != 0)
		return ENOENT;

	tf = alloc(sizeof(*tf));
	if (tf == NULL)
		return ENOMEM;
	memset(tf, 0, sizeof(*tf));
	tf->ep = ep;
	tf->bufsize = size;

	if (size != 0) {
		status = uefi_call_wrapper(BS->AllocatePages, 4,
		    AllocateAnyPages, EfiLoaderData,
		    EFI_SIZE_TO_PAGES(tf->bufsize), &addr);
		if (EFI_ERROR(status)) {
			dealloc(tf, sizeof(*tf));
			return ENOMEM;
		}
		tf->buf = (UINT8 *)(uintptr_t)addr;

		if (efi_tftp_mtftp(ep, EFI_PXE_BASE_CODE_TFTP_READ_FILE,
		    tf->buf, &size, path) != 0) {
			uefi_call_wrapper(BS->FreePages, 2, addr,
			    EFI_SIZE_TO_PAGES(tf->bufsize));
			dealloc(tf, sizeof(*tf));
			return EIO;
		}
		tf->bufsize = size;
	}

	f->f_fsdata = tf;

	return 0;
}

__compactcall int
efi_tftp_close(struct open_file *f)
{
	struct efitftpfile *tf = f->f_fsdata;

	if (tf == NULL)
		return 0;

	if (tf->buf != NULL)
		uefi_call_wrapper(BS->FreePages, 2,
		    (EFI_PHYSICAL_ADDRESS)(uintptr_t)tf->buf,
		    EFI_SIZE_TO_PAGES(tf->bufsize));
	dealloc(tf, sizeof(*tf));
	f->f_fsdata = NULL;

	return 0;
}

__compactcall int
efi_tftp_read(struct open_file *f, void *buf, size_t size, size_t *resid)
{
	struct efitftpfile *tf = f->f_fsdata;
	size_t toread;

	if ((size_t)tf->off >= tf->bufsize)
		toread = 0;
	else if (size > tf->bufsize - (size_t)tf->off)
		toread = tf->bufsize - (size_t)tf->off;
	else
		toread = size;

	if (toread != 0) {
		memcpy(buf, tf->buf + tf->off, toread);
		tf->off += toread;
	}

	if (resid != NULL)
		*resid = size - toread;

	return 0;
}

__compactcall int
efi_tftp_write(struct open_file *f, void *buf, size_t size, size_t *resid)
{
	return EROFS;
}

__compactcall off_t
efi_tftp_seek(struct open_file *f, off_t offset, int where)
{
	struct efitftpfile *tf = f->f_fsdata;
	off_t off;

	switch (where) {
	case SEEK_SET:
		off = offset;
		break;
	case SEEK_CUR:
		off = tf->off + offset;
		break;
	case SEEK_END:
		off = (off_t)tf->bufsize + offset;
		break;
	default:
		errno = EINVAL;
		return -1;
	}

	if (off < 0 || off > (off_t)tf->bufsize) {
		errno = EOFFSET;
		return -1;
	}
	tf->off = off;

	return tf->off;
}

__compactcall int
efi_tftp_stat(struct open_file *f, struct stat *sb)
{
	struct efitftpfile *tf = f->f_fsdata;

	memset(sb, 0, sizeof(*sb));
	sb->st_mode = S_IFREG | 0444;
	sb->st_nlink = 1;
	sb->st_size = tf->bufsize;

	return 0;
}

__compactcall void
efi_tftp_ls(struct open_file *f, const char *pattern)
{
	/* TFTP cannot enumerate; EFI_PXE_BASE_CODE_TFTP_READ_DIRECTORY
	 * needs a server that implements the PXE directory extension. */
	printf("tftp: cannot list directories\n");
}
