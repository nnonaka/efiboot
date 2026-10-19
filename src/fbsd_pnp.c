/*
 * "pnpautoload": load the modules a devicetree asks for, as FreeBSD's
 * loader does it.
 *
 *	> dtb hd0a:/boot/dtb/board.dtb
 *	> pnpautoload
 *	pnp: simplebus compat=vendor,widget -> if_widget.ko
 *	pnpautoload: 1 module will be loaded at the next boot
 *	> boot hd0a:/boot/kernel/kernel
 *	boot: module hd0a:/boot/kernel/if_widget.ko at 0x... (... bytes)
 *
 * The loading waits for the boot because a module goes into the kernel's
 * staging area, which does not exist until there is a kernel; FreeBSD's
 * loader keeps a preload list it can add to at any time.  What "pnpautoload"
 * does here is decide what to load, and that is the part worth having.
 *
 * A module says which devices it drives in its MDT_PNP_INFO metadata, which
 * kldxref(8) copies into /boot/kernel/linker.hints: a bus name, a format
 * string describing the columns, and a table of rows.  A devicetree says
 * what the machine has, in each node's "compatible" property.  Matching one
 * against the other is what FreeBSD's loader calls pnpautoload
 * (stand/common/module.c: pnpautoload_fdt_bus(), devmatch_search_hints()),
 * and this is that, on the four buses it knows:
 *
 *	simplebus  ofwbus  iicbus  spibus
 *
 * Worth knowing before reaching for it: on FreeBSD this is a devicetree
 * feature and nothing else.  pnp_buses[] in their module.c is empty unless
 * the loader was built with LOADER_FDT_SUPPORT, and their EFI loader
 * defines no bus enumeration at all, so "pnpautoload" on an amd64
 * loader.efi does nothing whatever.  The same is true here: it needs
 * EFIBOOT_FDT=yes and a devicetree to walk, which an x86 machine does not
 * have unless one is loaded with "dtb".  See doc/support-freebsd.md.
 *
 * The format letters in a PNP table are FreeBSD's:
 *
 *	I  int, must be equal		Z  string, must be equal
 *	J  int, -1 means any		D  string, descriptive only
 *	G  int, table <= device		M  int, mask for the bits after it
 *	L  int, table >= device		T  key that must appear in the pnpinfo
 */

#include <sys/param.h>

#include "efiboot.h"
#include "efifdt.h"
#include "lspart.h"

#include <lib/libsa/stand.h>
#include <libfdt.h>

#include "efifreebsd.h"
#include "kenv.h"

#define MDT_DEPEND	1		/* sys/sys/module.h */
#define MDT_MODULE	2
#define MDT_VERSION	3
#define MDT_PNP_INFO	4

#define PNP_MAXSTR	256
#define PNP_HINTS_MAXSZ	(256 * 1024)

static bool	pnp_verbose;

/*
 * Reading a hints record: ints are int-aligned, strings are a length byte
 * and the bytes, as kldxref writes them.
 */
static int
pnp_getint(const uint8_t **pp)
{
	const uint8_t *p;
	int v;

	/*
	 * kldxref pads to a four byte boundary before every int
	 * (record_int() calls intalign()), and the reader has to do the
	 * same, as getint() in stand/common/module.c does.
	 */
	p = (const uint8_t *)roundup2((uintptr_t)*pp, sizeof(int));
	memcpy(&v, p, sizeof(v));
	*pp = p + sizeof(v);

	return v;
}

static void
pnp_getstr(const uint8_t **pp, char *buf, size_t buflen)
{
	size_t len = **pp, copy;

	copy = len < buflen ? len : buflen - 1;
	memcpy(buf, *pp + 1, copy);
	buf[copy] = '\0';
	*pp += len + 1;		/* the whole string, however much was taken */
}

/*
 * The value of one key in a pnpinfo string ("compat=vendor,widget"), as a
 * string or as a number.  FreeBSD's pnpval_as_str()/pnpval_as_int().
 */
static bool
pnp_value(const char *pnpinfo, const char *key, char *buf, size_t buflen)
{
	const char *p, *end;
	size_t keylen = strlen(key);

	for (p = pnpinfo; *p != '\0'; ) {
		while (*p == ' ')
			p++;
		if (strncmp(p, key, keylen) == 0 && p[keylen] == '=') {
			p += keylen + 1;
			end = strchr(p, ' ');
			if (end == NULL)
				end = p + strlen(p);
			if ((size_t)(end - p) >= buflen)
				return false;
			memcpy(buf, p, (size_t)(end - p));
			buf[end - p] = '\0';
			return true;
		}
		while (*p != '\0' && *p != ' ')
			p++;
	}

	return false;
}

static int
pnp_value_int(const char *pnpinfo, const char *key)
{
	char buf[PNP_MAXSTR];

	if (!pnp_value(pnpinfo, key, buf, sizeof(buf)))
		return 0;

	return (int)strtoll(buf, NULL, 0);
}

/*
 * One linker.hints: the module whose PNP table matches, or false.  This is
 * devmatch_search_hints(), with the field types it understands.
 */
static bool
pnp_hints_search(const char *dir, const char *bus, const char *pnpinfo,
    char *modname, size_t modlen)
{
	char path[PATH_MAX], lastmod[PNP_MAXSTR], tblbus[PNP_MAXSTR];
	char fmt[PNP_MAXSTR], val[PNP_MAXSTR], field[PNP_MAXSTR];
	struct stat st;
	uint8_t *hints = NULL;
	const uint8_t *p, *end, *rec;
	size_t size = 0;
	bool found = false;
	int fd, reclen, type, ents, i, ival, v, mask, bit, notme;
	char *cp, *semi;

	if ((size_t)snprintf(path, sizeof(path), "%s/linker.hints", dir) >=
	    sizeof(path))
		return false;

	fd = open(path, 0);
	if (fd < 0)
		return false;
	if (fstat(fd, &st) < 0 || st.st_size <= (off_t)sizeof(int) ||
	    st.st_size > PNP_HINTS_MAXSZ)
		goto out;
	size = (size_t)st.st_size;
	if ((hints = alloc(size)) == NULL)
		goto out;
	if (read(fd, hints, size) != (ssize_t)size)
		goto out;

	lastmod[0] = '\0';
	p = hints + sizeof(int);		/* past the format version */
	end = hints + size;

	while (p + 2 * sizeof(int) <= end && !found) {
		rec = p;
		reclen = pnp_getint(&p);
		type = pnp_getint(&p);
		if (reclen <= 0 || rec + sizeof(int) + reclen > end)
			break;

		switch (type) {
		case MDT_MODULE:
			pnp_getstr(&p, val, sizeof(val));	/* module name */
			pnp_getstr(&p, lastmod, sizeof(lastmod));  /* file */
			break;

		case MDT_PNP_INFO:
			if (strcmp(lastmod, "kernel") == 0)
				break;			/* already built in */
			pnp_getstr(&p, tblbus, sizeof(tblbus));
			pnp_getstr(&p, fmt, sizeof(fmt));
			ents = pnp_getint(&p);
			if (strcmp(tblbus, bus) != 0)
				break;

			for (i = 0; i < ents && !found; i++) {
				notme = 0;
				mask = -1;
				bit = -1;
				for (cp = fmt; cp != NULL && *cp != '\0'; ) {
					strlcpy(field, cp, sizeof(field));
					semi = strchr(field, ';');
					if (semi != NULL)
						*semi = '\0';

					switch (*cp) {
					case 'I':
					case 'J':
					case 'G':
					case 'L':
					case 'M':
						ival = pnp_getint(&p);
						if (bit >= 0 &&
						    ((1 << bit) & mask) == 0)
							break;
						v = pnp_value_int(pnpinfo,
						    field + 2);
						switch (*cp) {
						case 'J':
							if (ival == -1)
								break;
							/* FALLTHROUGH */
						case 'I':
							if (v != ival)
								notme++;
							break;
						case 'G':
							if (v < ival)
								notme++;
							break;
						case 'L':
							if (v > ival)
								notme++;
							break;
						case 'M':
							mask = ival;
							break;
						}
						break;

					case 'D':
					case 'Z':
						pnp_getstr(&p, val, sizeof(val));
						if (*cp == 'D')
							break;
						if (!pnp_value(pnpinfo,
						    field + 2, modname, modlen)
						    || strcmp(modname, val) != 0)
							notme++;
						break;

					case 'T':
						/* a key that must be present */
						if (strstr(pnpinfo, field + 2) ==
						    NULL)
							notme++;
						break;

					default:
						printf("pnp: unknown field "
						    "type %c\n", *cp);
						notme++;
						break;
					}

					bit++;
					cp = strchr(cp, ';');
					if (cp != NULL)
						cp++;
				}

				if (notme == 0 && lastmod[0] != '\0') {
					strlcpy(modname, lastmod, modlen);
					found = true;
				}
			}
			break;

		default:
			break;
		}

		p = rec + sizeof(int) + reclen;
	}

out:
	if (hints != NULL)
		dealloc(hints, size);
	close(fd);

	return found;
}

/*
 * The devicetree to walk: whatever the firmware handed over, else the file
 * named with "dtb".  An x86 machine has none of its own, which is why the
 * command says so rather than looking like it found nothing.
 */
static void *
pnp_fdt(void)
{
	static void *loaded;
	const char *path;
	struct stat st;
	void *buf;
	int fd;

	if (efi_fdt_data() != NULL)
		return efi_fdt_data();
	if (loaded != NULL)
		return loaded;

	path = get_dtb_path();
	if (path == NULL || *path == '\0')
		return NULL;

	fd = open(path, 0);
	if (fd < 0) {
		printf("pnp: %s: %s\n", path, strerror(errno));
		return NULL;
	}
	if (fstat(fd, &st) < 0 || st.st_size <= 0 ||
	    (buf = alloc((size_t)st.st_size)) == NULL) {
		close(fd);
		return NULL;
	}
	if (read(fd, buf, (size_t)st.st_size) != (ssize_t)st.st_size ||
	    fdt_check_header(buf) != 0) {
		printf("pnp: %s: not a devicetree\n", path);
		dealloc(buf, (size_t)st.st_size);
		close(fd);
		return NULL;
	}
	close(fd);
	loaded = buf;

	return loaded;
}

/*
 * Every enabled node's "compatible" property, one call at a time:
 * fdt_devmatch_next() in stand/fdt/fdt_loader_cmd.c.
 */
static const char *
pnp_fdt_next(void *fdt, int *tag, int *depth, int *len)
{
	const void *p;
	const char *status;
	int o, slen;

	o = *tag != 0 ? *tag : fdt_path_offset(fdt, "/");
	if (o < 0)
		return NULL;

	for (;;) {
		if (*depth < 0)
			return NULL;

		status = fdt_getprop(fdt, o, "status", &slen);
		if (status == NULL || slen <= 0 ||
		    strcmp(status, "disabled") != 0) {
			p = fdt_getprop(fdt, o, "compatible", len);
			if (p != NULL && *len > 0) {
				*tag = fdt_next_node(fdt, o, depth);
				return p;
			}
		}

		o = fdt_next_node(fdt, o, depth);
		if (o < 0)
			return NULL;
	}
}

/*
 * One bus: walk the tree, and for each "compatible" string ask every
 * directory in module_path whether something drives it.
 */
static int
pnp_autoload_bus(void *fdt, const char *bus)
{
	char dir[PATH_MAX], pnpinfo[PNP_MAXSTR], modname[PNP_MAXSTR];
	const char *compat;
	int tag = 0, depth = 0, len, off, n = 0, i;

	while ((compat = pnp_fdt_next(fdt, &tag, &depth, &len)) != NULL) {
		for (off = 0; off < len; off += (int)strlen(compat + off) + 1) {
			if (compat[off] == '\0')
				break;
			snprintf(pnpinfo, sizeof(pnpinfo), "compat=%s",
			    compat + off);

			for (i = 0; fbsd_modpath_nth(NULL, i, dir,
			    sizeof(dir)); i++) {
				if (!pnp_hints_search(dir, bus, pnpinfo,
				    modname, sizeof(modname)))
					continue;

				printf("pnp: %s %s -> %s\n", bus, pnpinfo,
				    modname);
				fbsd_module_request(modname);
				n++;
				break;
			}

			if (pnp_verbose && n == 0)
				printf("pnp: %s %s: no match\n", bus, pnpinfo);
		}
	}

	return n;
}

static const char * const pnp_buses[] = {
	"simplebus", "ofwbus", "iicbus", "spibus",
};

/*
 * pnpautoload [-v] [<bus>]
 */
void
command_pnpautoload(char *arg)
{
	void *fdt;
	size_t i;
	int n = 0;

	pnp_verbose = false;
	while (*arg == ' ' || *arg == '\t')
		arg++;
	if (strncmp(arg, "-v", 2) == 0) {
		pnp_verbose = true;
		arg += 2;
		while (*arg == ' ' || *arg == '\t')
			arg++;
	}

	fdt = pnp_fdt();
	if (fdt == NULL) {
		printf("pnpautoload: no devicetree (load one with \"dtb\")\n");
		return;
	}

	for (i = 0; i < __arraycount(pnp_buses); i++) {
		if (*arg != '\0' && strcmp(arg, pnp_buses[i]) != 0)
			continue;
		n += pnp_autoload_bus(fdt, pnp_buses[i]);
	}

	if (n == 0)
		printf("pnpautoload: nothing to load\n");
	else
		printf("pnpautoload: %d module%s will be loaded at the next "
		    "boot\n", n, n == 1 ? "" : "s");
}

/*
 * pnpmatch <bus> compat=<string> -- what would be loaded, without loading
 * it.  FreeBSD has this one too, and it is how a table is checked by hand.
 */
void
command_pnpmatch(char *arg)
{
	char dir[PATH_MAX], modname[PNP_MAXSTR];
	char *pnpinfo;
	int i;

	while (*arg == ' ' || *arg == '\t')
		arg++;
	pnpinfo = strchr(arg, ' ');
	if (pnpinfo == NULL) {
		printf("usage: pnpmatch <bus> compat=<string>\n");
		return;
	}
	*pnpinfo++ = '\0';
	while (*pnpinfo == ' ')
		pnpinfo++;

	for (i = 0; fbsd_modpath_nth(NULL, i, dir, sizeof(dir)); i++)
		if (pnp_hints_search(dir, arg, pnpinfo, modname,
		    sizeof(modname))) {
			printf("%s\n", modname);
			return;
		}

	printf("pnpmatch: %s %s: no match\n", arg, pnpinfo);
}
