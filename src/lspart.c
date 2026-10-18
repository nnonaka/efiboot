/*
 * "lspart": the partitions this loader can boot from, one line each.
 *
 *	> lspart
 *	device label            type            ostype
 *	hd1a   -                4.2BSD          NetBSD
 *	hd1b   "Minix-root"     minix-mfs       MINIX
 *
 * "device" is the name the boot command takes, so a line here is something
 * that can be typed at the prompt.  "type" is what the partitioning says:
 * the GPT type (a short name for the type GUID, or the GUID itself when it
 * is not one this loader knows), the file system type byte of a BSD
 * disklabel, or ISO9660.  "ostype" is what was actually found on the
 * partition -- see osprobe[] below -- and is the one column that costs
 * anything, since it opens a file per candidate.
 *
 * The partitions listed are the ones efiblock.c enumerated, which are
 * exactly the ones "boot" can reach, less the EFI system partitions: an ESP
 * holds loaders, not a system to boot, and the one this loader came from is
 * reached as fs0: anyway.  A partition whose file system none of the readers
 * understands still appears: it has a type, just nothing this loader can read
 * in it, and seeing it is more use than hiding it.
 */

#define FSTYPENAMES		/* for fstypenames[], as efiblock.c does */

#include <sys/param.h>
#include <sys/uuid.h>

#include "efiboot.h"
#include "efiblock.h"
#include "lspart.h"

#include <lib/libsa/stand.h>

/*
 * What a file in the root says about the system installed there.  First
 * match wins.
 *
 * These are fixed names: there is no way to match "vmlinuz-*" here, since a
 * file system reader in libsa can list a directory to the console but cannot
 * hand the names back.  A Linux /boot holding only a versioned kernel and no
 * boot loader configuration therefore says "-", which is the honest answer:
 * nothing here knows what it is.
 */
static const struct {
	const char	*path;
	const char	*ostype;
} osprobe[] = {
	{ "/netbsd",				"NetBSD" },
	{ "/onetbsd",				"NetBSD" },
	{ "/boot/kernel/kernel",		"FreeBSD" },
	{ "/bsd",				"OpenBSD" },
	{ "/boot/minix_default/kernel",		"MINIX" },
	{ "/vmlinuz",				"Linux" },
	{ "/boot/vmlinuz",			"Linux" },
	{ "/etc/os-release",			"Linux" },
	{ "/boot/grub/grub.cfg",		"Linux" },
	{ "/grub/grub.cfg",			"Linux" },
	{ "/boot/grub2/grub.cfg",		"Linux" },
};

static const struct {
	struct uuid	guid;
	const char	*name;
} gpt_type_name[] = {
	{ GPT_ENT_TYPE_NETBSD_FFS,		"netbsd-ffs" },
	{ GPT_ENT_TYPE_NETBSD_LFS,		"netbsd-lfs" },
	{ GPT_ENT_TYPE_NETBSD_RAIDFRAME,	"netbsd-raid" },
	{ GPT_ENT_TYPE_NETBSD_CCD,		"netbsd-ccd" },
	{ GPT_ENT_TYPE_NETBSD_CGD,		"netbsd-cgd" },
	{ GPT_ENT_TYPE_NETBSD_SWAP,		"netbsd-swap" },
	{ GPT_ENT_TYPE_FREEBSD,			"freebsd" },
	{ GPT_ENT_TYPE_FREEBSD_UFS,		"freebsd-ufs" },
	{ GPT_ENT_TYPE_FREEBSD_SWAP,		"freebsd-swap" },
	{ GPT_ENT_TYPE_FREEBSD_ZFS,		"freebsd-zfs" },
	{ GPT_ENT_TYPE_MINIX_MFS,		"minix-mfs" },
	{ GPT_ENT_TYPE_LINUX_DATA,		"linux-data" },
	{ GPT_ENT_TYPE_LINUX_SWAP,		"linux-swap" },
	{ GPT_ENT_TYPE_LINUX_LVM,		"linux-lvm" },
	{ GPT_ENT_TYPE_LINUX_RAID,		"linux-raid" },
	{ GPT_ENT_TYPE_MS_BASIC_DATA,		"ms-basic-data" },
	{ GPT_ENT_TYPE_MS_RESERVED,		"ms-reserved" },
	{ GPT_ENT_TYPE_BIOS,			"bios-boot" },
};

static void
gpt_type(const struct gpt_ent *ent, char *buf, size_t buflen)
{
	const uint8_t *g = ent->ent_type;
	size_t n;

	for (n = 0; n < __arraycount(gpt_type_name); n++)
		if (memcmp(ent->ent_type, &gpt_type_name[n].guid,
		    sizeof(ent->ent_type)) == 0) {
			strlcpy(buf, gpt_type_name[n].name, buflen);
			return;
		}

	/* Not one we know: the GUID itself, in the usual mixed-endian form. */
	snprintf(buf, buflen,
	    "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
	    g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6], g[8], g[9],
	    g[10], g[11], g[12], g[13], g[14], g[15]);
}

/*
 * The GPT partition name, or the pack name out of a BSD disklabel.  Both are
 * fixed-size and need not be terminated.
 */
static void
part_label(struct efi_block_part *bpart, char *buf, size_t buflen)
{
	CHAR16 name[__arraycount(((struct gpt_ent *)0)->ent_name) + 1];
	char *label, *p;
	size_t n;

	buf[0] = '\0';

	switch (bpart->type) {
	case EFI_BLOCK_PART_GPT:
		memcpy(name, bpart->gpt.ent.ent_name,
		    sizeof(bpart->gpt.ent.ent_name));
		name[__arraycount(name) - 1] = 0x0000;
		if (name[0] == 0x0000)
			return;
		label = NULL;
		if (ucs2_to_utf8(name, &label) == 0) {
			snprintf(buf, buflen, "\"%s\"", label);
			FreePool(label);
		}
		return;

	case EFI_BLOCK_PART_DISKLABEL:
		for (n = 0; n < sizeof(bpart->disklabel.label.packname); n++)
			if (bpart->disklabel.label.packname[n] == '\0')
				break;
		while (n > 0 && bpart->disklabel.label.packname[n - 1] == ' ')
			n--;
		if (n == 0 || n + 3 > buflen)
			return;
		buf[0] = '"';
		memcpy(buf + 1, bpart->disklabel.label.packname, n);
		buf[n + 1] = '"';
		buf[n + 2] = '\0';
		for (p = buf; *p != '\0'; p++)
			if (*p < ' ' || *p > '~')
				*p = '?';
		return;

	default:
		return;
	}
}

/*
 * What is installed here, by looking for the file that says so.
 */
static const char *
part_ostype(const char *devname)
{
	char path[PATH_MAX];
	size_t n;
	int fd;

	for (n = 0; n < __arraycount(osprobe); n++) {
		if ((size_t)snprintf(path, sizeof(path), "%s:%s", devname,
		    osprobe[n].path) >= sizeof(path))
			continue;
		fd = open(path, 0);
		if (fd < 0)
			continue;
		(void)close(fd);
		return osprobe[n].ostype;
	}

	return "-";
}

/*
 * An EFI system partition is where loaders live, not a system to boot, so it
 * is left out of the list.
 */
static bool
part_is_esp(struct efi_block_part *bpart)
{
	static const struct uuid efi = GPT_ENT_TYPE_EFI;

	return bpart->type == EFI_BLOCK_PART_GPT &&
	    memcmp(bpart->gpt.ent.ent_type, &efi,
	    sizeof(bpart->gpt.ent.ent_type)) == 0;
}

static void
lspart_one(struct efi_block_dev *bdev, struct efi_block_part *bpart,
    void *arg)
{
	char devname[16], label[48], type[48];
	int *nfound = arg;

	if (part_is_esp(bpart))
		return;

	snprintf(devname, sizeof(devname), "hd%u%c", bdev->index,
	    bpart->index + 'a');

	part_label(bpart, label, sizeof(label));

	switch (bpart->type) {
	case EFI_BLOCK_PART_GPT:
		gpt_type(&bpart->gpt.ent, type, sizeof(type));
		break;
	case EFI_BLOCK_PART_DISKLABEL:
		strlcpy(type, fstypenames[bpart->disklabel.part.p_fstype],
		    sizeof(type));
		break;
	case EFI_BLOCK_PART_CD9660:
		strlcpy(type, fstypenames[FS_ISO9660], sizeof(type));
		break;
	default:
		strlcpy(type, "-", sizeof(type));
		break;
	}

	printf("%-6s %-16s %-15s %s\n", devname,
	    label[0] != '\0' ? label : "-", type, part_ostype(devname));
	(*nfound)++;
}

void
command_lspart(char *arg)
{
	int nfound = 0;

	printf("%-6s %-16s %-15s %s\n", "device", "label", "type", "ostype");
	efi_block_foreach_part(lspart_one, &nfound);

	if (nfound == 0)
		printf("no partitions found\n");
}
