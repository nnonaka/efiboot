/*
 * The other half of FreeBSD's gptboot: writing the boot attributes back.
 *
 * src/psmenu.c picks its default entry by gptboot's rule, which reads
 * bootme/bootonce/bootfailed.  gptboot also writes them, and that is what
 * makes "bootonce" mean once:
 *
 *	1. before booting a partition that has bootonce, clear its bootme.
 *	   A boot that never comes back therefore leaves bootonce alone,
 *	   where step 2 will find it;
 *	2. at the start of the next boot, a partition with bootonce and
 *	   neither bootme nor bootfailed is one that was tried and did not
 *	   come back: clear bootonce, set bootfailed.  (gptbootconv() in
 *	   stand/libsa/gpt.c);
 *	3. when loading the kernel from the chosen partition fails outright,
 *	   set bootfailed and clear bootonce there and then
 *	   (gptbootfailed()).
 *
 * After a boot that did come up, exactly one partition has bootonce and not
 * bootme, which is how FreeBSD's /etc/rc.d/gptboot knows which one it was;
 * it clears the bits and reports a failed attempt.  All three steps are
 * here, in psmenu_writeback() and psmenu_bootfailed() over in src/psmenu.c.
 *
 * Writing a partition table is not something a bootloader casually does, so:
 *
 *	- only the two sectors that have to change are written, per GPT:
 *	  the one block of the entry array holding the entry, and the header
 *	  block whose two CRCs cover it.  Both copies, primary and backup;
 *	- before anything is written the GPT is verified the way gptboot
 *	  verifies it -- signature, revision, hdr_lba_self, entry size, the
 *	  header CRC and the entry array CRC.  A GPT that does not already
 *	  check out is left alone, and so is a read-only or absent medium;
 *	- the entry is found by its own GUID rather than by index, and its
 *	  type GUID has to match too, so a table that moved under us cannot
 *	  have the wrong entry rewritten;
 *	- "gpt-writeback off" turns all of it off, as a command or a
 *	  boot.cfg line.  Then this loader behaves as it did before: it
 *	  reads the attributes and shows them, and a bootonce stays set.
 *
 * No other part of this loader writes to a disk.  See
 * doc/support-freebsd.md.
 */

#include <sys/param.h>

#include "efiboot.h"
#include "efiblock.h"
#include "lspart.h"

#include <lib/libsa/stand.h>

/*
 * libkern's, which is zlib's crc32 with NetBSD types: same polynomial and
 * the same pre/post inversion, so crc32(0, p, n) is the CRC32 the GPT wants.
 * Declared here rather than including <lib/libkern/libkern.h>, which brings
 * a second set of string and printf prototypes into a libsa source.
 */
uint32_t	crc32(uint32_t, const uint8_t *, size_t);

#define GPT_MAXENTRIES	512	/* a sanity cap; the spec's minimum is 128 */

static bool	gpt_writeback = true;		/* gpt-writeback */

/*
 * Applied to every entry of the array; true when it changed the entry.
 */
typedef bool (*gpt_entfn)(struct gpt_ent *, void *);

static EFI_STATUS
gpt_write_blocks(struct efi_block_dev *bdev, uint64_t lba, const void *buf,
    uint32_t len)
{
	EFI_STATUS status;
	void *aligned, *abuf;
	uint32_t alloc;

	if (bdev->dio != NULL) {
		return uefi_call_wrapper(bdev->dio->WriteDisk, 5, bdev->dio,
		    bdev->media_id, lba * bdev->bio->Media->BlockSize,
		    len, __UNCONST(buf));
	}

	/*
	 * EFI_BLOCK_IO_PROTOCOL writes whole blocks out of a buffer with the
	 * medium's alignment, as efi_block_do_read_blockio() reads them.
	 */
	alloc = len;
	if (bdev->bio->Media->IoAlign > 1)
		alloc += bdev->bio->Media->IoAlign;
	abuf = AllocatePool(alloc);
	if (abuf == NULL)
		return EFI_OUT_OF_RESOURCES;
	aligned = bdev->bio->Media->IoAlign > 1 ?
	    (void *)roundup2((intptr_t)abuf, bdev->bio->Media->IoAlign) : abuf;
	memcpy(aligned, buf, len);

	status = uefi_call_wrapper(bdev->bio->WriteBlocks, 5, bdev->bio,
	    bdev->media_id, lba, len, aligned);

	FreePool(abuf);

	return status;
}

/*
 * One of the two GPTs: verify it, let fn() change what it wants to, write
 * back the blocks that changed and the header that covers them.  Returns the
 * number of entries changed, or -1 if the table was left alone.
 */
static int
gpt_update(struct efi_block_dev *bdev, const char *which, uint64_t hdrlba,
    gpt_entfn fn, void *arg)
{
	struct gpt_hdr hdr;
	uint8_t *table = NULL, *orig = NULL, *hdrblk = NULL;
	uint32_t bsize = bdev->bio->Media->BlockSize;
	uint32_t entsz, entries, tblsz, nblk, i, blk;
	EFI_STATUS status;
	int nchanged = 0, rv = -1;

	status = efi_block_read(bdev, hdrlba * bsize, &hdr, sizeof(hdr));
	if (EFI_ERROR(status)) {
		printf("gpt: %s GPT header unreadable\n", which);
		return -1;
	}

	entsz = le32toh(hdr.hdr_entsz);
	entries = le32toh(hdr.hdr_entries);

	if (memcmp(hdr.hdr_sig, GPT_HDR_SIG, sizeof(hdr.hdr_sig)) != 0 ||
	    le64toh(hdr.hdr_lba_self) != hdrlba ||
	    le32toh(hdr.hdr_revision) < GPT_HDR_REVISION ||
	    le32toh(hdr.hdr_size) < GPT_HDR_SIZE ||
	    le32toh(hdr.hdr_size) > bsize ||
	    entsz < sizeof(struct gpt_ent) || entsz > bsize ||
	    bsize % entsz != 0 ||
	    entries == 0 || entries > GPT_MAXENTRIES) {
		printf("gpt: %s GPT header not valid, left alone\n", which);
		return -1;
	}

	/* The header CRC, over the header with the field itself zeroed. */
	hdrblk = AllocatePool(bsize);
	if (hdrblk == NULL)
		return -1;
	memset(hdrblk, 0, bsize);
	memcpy(hdrblk, &hdr, sizeof(hdr));
	((struct gpt_hdr *)hdrblk)->hdr_crc_self = 0;
	if (crc32(0, hdrblk, le32toh(hdr.hdr_size)) !=
	    le32toh(hdr.hdr_crc_self)) {
		printf("gpt: %s GPT header checksum mismatch, left alone\n",
		    which);
		goto out;
	}

	tblsz = entries * entsz;
	nblk = (tblsz + bsize - 1) / bsize;

	table = AllocatePool(nblk * bsize);
	orig = AllocatePool(nblk * bsize);
	if (table == NULL || orig == NULL)
		goto out;

	status = efi_block_read(bdev, le64toh(hdr.hdr_lba_table) * bsize,
	    table, nblk * bsize);
	if (EFI_ERROR(status)) {
		printf("gpt: %s GPT entries unreadable\n", which);
		goto out;
	}

	if (crc32(0, table, tblsz) != le32toh(hdr.hdr_crc_table)) {
		printf("gpt: %s GPT entries checksum mismatch, left alone\n",
		    which);
		goto out;
	}

	memcpy(orig, table, nblk * bsize);

	for (i = 0; i < entries; i++)
		if ((*fn)((struct gpt_ent *)(table + (size_t)i * entsz), arg))
			nchanged++;

	if (nchanged == 0) {
		rv = 0;
		goto out;
	}

	/* The two CRCs the changed entries invalidate. */
	hdr.hdr_crc_table = htole32(crc32(0, table, tblsz));
	memset(hdrblk, 0, bsize);
	memcpy(hdrblk, &hdr, sizeof(hdr));
	((struct gpt_hdr *)hdrblk)->hdr_crc_self = 0;
	((struct gpt_hdr *)hdrblk)->hdr_crc_self =
	    htole32(crc32(0, hdrblk, le32toh(hdr.hdr_size)));

	for (blk = 0; blk < nblk; blk++) {
		if (memcmp(table + (size_t)blk * bsize,
		    orig + (size_t)blk * bsize, bsize) == 0)
			continue;
		status = gpt_write_blocks(bdev,
		    le64toh(hdr.hdr_lba_table) + blk,
		    table + (size_t)blk * bsize, bsize);
		if (EFI_ERROR(status)) {
			printf("gpt: %s GPT entries not written\n", which);
			goto out;
		}
	}

	status = gpt_write_blocks(bdev, hdrlba, hdrblk, bsize);
	if (EFI_ERROR(status)) {
		/*
		 * The entries are written and the header is not, so its CRCs
		 * no longer cover them.  Say so loudly: the other GPT is
		 * still good and "gpart recover" repairs this one.
		 */
		printf("gpt: %s GPT header not written -- that copy of the "
		    "table is now inconsistent\n", which);
		goto out;
	}

	if (bdev->bio->FlushBlocks != NULL)
		(void)uefi_call_wrapper(bdev->bio->FlushBlocks, 1, bdev->bio);

	efi_block_readahead_flush();

	rv = nchanged;
out:
	if (hdrblk != NULL)
		FreePool(hdrblk);
	if (table != NULL)
		FreePool(table);
	if (orig != NULL)
		FreePool(orig);

	return rv;
}

/*
 * Both GPTs: the primary at LBA 1 and the backup where it says the other one
 * is.  A failure on one is reported and the other still tried, as gptboot
 * does -- a disk with one good GPT is better than one with none.
 */
static int
gpt_update_both(struct efi_block_dev *bdev, gpt_entfn fn, void *arg)
{
	struct gpt_hdr hdr;
	uint32_t bsize = bdev->bio->Media->BlockSize;
	EFI_STATUS status;
	int nprimary, nbackup = -1;

	if (bdev->bio->Media->ReadOnly) {
		printf("gpt: hd%u is read-only\n", bdev->index);
		return -1;
	}
	if (!bdev->bio->Media->MediaPresent) {
		printf("gpt: hd%u has no medium\n", bdev->index);
		return -1;
	}

	nprimary = gpt_update(bdev, "primary", GPT_HDR_BLKNO, fn, arg);

	status = efi_block_read(bdev, (uint64_t)GPT_HDR_BLKNO * bsize, &hdr,
	    sizeof(hdr));
	if (!EFI_ERROR(status) &&
	    memcmp(hdr.hdr_sig, GPT_HDR_SIG, sizeof(hdr.hdr_sig)) == 0 &&
	    le64toh(hdr.hdr_lba_alt) != 0)
		nbackup = gpt_update(bdev, "backup", le64toh(hdr.hdr_lba_alt),
		    fn, arg);
	else
		printf("gpt: hd%u: no backup GPT to update\n", bdev->index);

	return MAX(nprimary, nbackup);
}

/*
 * Step 1 and 3: change the attributes of one partition's entry.  The entry
 * is matched by its own GUID, with its type GUID checked as well; the LBAs
 * are deliberately not compared, since efiblock.c moves ent_lba_start on a
 * RAID partition and the in-memory copy no longer matches the disk.
 */
struct gpt_setattr {
	const struct gpt_ent	*want;
	uint64_t		set;
	uint64_t		clear;
};

static bool
gpt_setattr_one(struct gpt_ent *ent, void *arg)
{
	struct gpt_setattr *sa = arg;
	uint64_t attr, nattr;

	if (memcmp(ent->ent_guid, sa->want->ent_guid,
	    sizeof(ent->ent_guid)) != 0 ||
	    memcmp(ent->ent_type, sa->want->ent_type,
	    sizeof(ent->ent_type)) != 0)
		return false;

	attr = le64toh(ent->ent_attr);
	nattr = (attr & ~sa->clear) | sa->set;
	if (nattr == attr)
		return false;

	ent->ent_attr = htole64(nattr);

	return true;
}

int
gpt_bootattr_set(struct efi_block_part *bpart, uint64_t set, uint64_t clear)
{
	struct gpt_setattr sa;
	uint64_t attr;
	int rv;

	if (!gpt_writeback || bpart->type != EFI_BLOCK_PART_GPT)
		return -1;

	sa.want = &bpart->gpt.ent;
	sa.set = set;
	sa.clear = clear;

	rv = gpt_update_both(bpart->bdev, gpt_setattr_one, &sa);
	if (rv <= 0)
		return rv;

	/* Keep the copy this loader is showing in step with the disk. */
	attr = le64toh(bpart->gpt.ent.ent_attr);
	bpart->gpt.ent.ent_attr = htole64((attr & ~clear) | set);

	return rv;
}

/*
 * Step 2: a bootonce with neither bootme nor bootfailed was tried and did
 * not come back.  Exactly gptbootconv()'s predicate, over every entry of the
 * disk rather than only the ones this loader made devices of.
 */
static bool
gpt_conv_one(struct gpt_ent *ent, void *arg __unused)
{
	const uint64_t bits = GPT_ENT_ATTR_BOOTME | GPT_ENT_ATTR_BOOTONCE |
	    GPT_ENT_ATTR_BOOTFAILED;
	uint64_t attr = le64toh(ent->ent_attr);

	if ((attr & bits) != GPT_ENT_ATTR_BOOTONCE)
		return false;

	attr &= ~GPT_ENT_ATTR_BOOTONCE;
	attr |= GPT_ENT_ATTR_BOOTFAILED;
	ent->ent_attr = htole64(attr);

	return true;
}

int
gpt_bootonce_conv(struct efi_block_dev *bdev)
{
	struct efi_block_part *bpart;
	const uint64_t bits = GPT_ENT_ATTR_BOOTME | GPT_ENT_ATTR_BOOTONCE |
	    GPT_ENT_ATTR_BOOTFAILED;
	uint64_t attr;
	int rv;

	if (!gpt_writeback)
		return -1;

	rv = gpt_update_both(bdev, gpt_conv_one, NULL);
	if (rv <= 0)
		return rv;

	/* The same predicate over the in-memory copies. */
	TAILQ_FOREACH(bpart, &bdev->partitions, entries) {
		if (bpart->type != EFI_BLOCK_PART_GPT)
			continue;
		attr = le64toh(bpart->gpt.ent.ent_attr);
		if ((attr & bits) != GPT_ENT_ATTR_BOOTONCE)
			continue;
		attr &= ~GPT_ENT_ATTR_BOOTONCE;
		attr |= GPT_ENT_ATTR_BOOTFAILED;
		bpart->gpt.ent.ent_attr = htole64(attr);
	}

	return rv;
}

bool
gpt_writeback_enabled(void)
{

	return gpt_writeback;
}

/*
 * gpt-writeback {on|off}, as a command or a boot.cfg line.  With no argument
 * it says which it is.
 */
void
command_gptwriteback(char *arg)
{

	while (*arg == ' ' || *arg == '\t')
		arg++;

	if (strcmp(arg, "on") == 0 || strcmp(arg, "yes") == 0 ||
	    strcmp(arg, "1") == 0)
		gpt_writeback = true;
	else if (strcmp(arg, "off") == 0 || strcmp(arg, "no") == 0 ||
	    strcmp(arg, "0") == 0)
		gpt_writeback = false;
	else if (*arg != '\0') {
		printf("gpt-writeback: %s: want on or off\n", arg);
		return;
	}

	if (*arg == '\0')
		printf("gpt-writeback is %s\n", gpt_writeback ? "on" : "off");
}
