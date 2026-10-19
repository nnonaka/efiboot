/*
 * Module dependency resolution, the way FreeBSD's loader does it.
 *
 * A FreeBSD module says what it provides and what it needs in a linker set,
 * "set_modmetadata_set", which is an array of pointers to
 *
 *	struct mod_metadata {
 *		int		md_version;
 *		int		md_type;	MDT_DEPEND, MDT_MODULE, ...
 *		const void	*md_data;
 *		const char	*md_cval;	the name
 *	};
 *
 * and /boot/kernel/linker.hints, built by kldxref(8), says which file
 * provides which module name.  Put together: loading "zfs" means reading
 * zfs.ko's metadata, finding it needs "opensolaris", looking that up in the
 * hints, and loading opensolaris.ko as well -- which is what FreeBSD's
 * loader does in stand/common/load_elf_obj.c (obj_parse_modmetadata) and
 * stand/common/module.c (mod_search_hints).  Before this, a module with
 * dependencies had to be named by hand, in order.
 *
 * Where to look is "module_path", the same semicolon-separated list
 * FreeBSD's loader keeps in its environment and defaults to
 * "/boot/kernel;/boot/modules".  Here the default is the directory the
 * kernel came from, then /boot/modules beside it, and an entry with no
 * "dev:" of its own is taken on the kernel's device -- a path list written
 * for a FreeBSD root ("/boot/kernel;/boot/modules;/usr/local/modules") says
 * what it means without having to name hd1a: three times.
 *
 * The awkward part is that a .ko is a relocatable object: the pointers in
 * that set and inside each mod_metadata are zero in the file, and what they
 * point at is in the RELA sections.  Nothing is relocated at this stage --
 * the kernel's link_elf_obj does that later -- so fbsd_reloc_ptr() below
 * resolves one pointer at a time, the same way obj_reloc_ptr() does.
 */

#include <sys/param.h>
#include <sys/exec_elf.h>

#include "efiboot.h"

#include <lib/libsa/stand.h>

#include "efifreebsd.h"
#include "kenv.h"

/* Does this file open?  The search tries one directory after another. */
static bool
fbsd_file_exists(const char *path)
{
	int fd;

	fd = open(path, 0);
	if (fd < 0)
		return false;
	(void)close(fd);

	return true;
}

#define MDT_DEPEND	1		/* sys/sys/module.h */
#define MDT_MODULE	2
#define MDT_VERSION	3

#define MD_MD_TYPE	4		/* offsets in struct mod_metadata */
#define MD_MD_DATA	8
#define MD_MD_CVAL	16
#define MD_SIZE		24

#define FBSD_MAXPROVIDED	64	/* module names already loaded */
#define FBSD_HINTS_MAXSZ	(256 * 1024)

static char	fbsd_provided[FBSD_MAXPROVIDED][32];
static int	fbsd_nprovided;

static int	fbsd_moddep_load(struct fbsd_kernel *, const char *modname,
		    int depth);

/*
 * A section of the module, by name.  The names are in the section header
 * string table, which this loader places in memory like any other section.
 */
static const Elf64_Shdr *
fbsd_mod_section(struct fbsd_kernel *k, const struct fbsd_module *mod,
    const char *want)
{
	const Elf64_Shdr *sh = mod->shdr;	/* void * in the struct */
	const char *names;
	int i;

	if (mod->ehdr.e_shstrndx == 0 || sh[mod->ehdr.e_shstrndx].sh_addr == 0)
		return NULL;

	names = fbsd_phys(k, sh[mod->ehdr.e_shstrndx].sh_addr);

	for (i = 0; i < mod->ehdr.e_shnum; i++) {
		if (sh[i].sh_addr == 0 || sh[i].sh_name == 0)
			continue;
		if (strcmp(names + sh[i].sh_name, want) == 0)
			return &sh[i];
	}

	return NULL;
}

/*
 * What the pointer stored at "at" will be once the kernel has relocated the
 * module: the RELA entry covering that address, resolved against the symbol
 * it names.  Zero when there is none, which for a metadata set means the
 * entry is not worth following.
 */
static uint64_t
fbsd_reloc_ptr(struct fbsd_kernel *k, const struct fbsd_module *mod,
    uint64_t at)
{
	const Elf64_Shdr *sh = mod->shdr;
	const Elf64_Rela *rela;
	const Elf64_Sym *sym;
	uint64_t base, target;
	uint32_t symidx, shndx;
	int i, j, nrela, symtab = -1;

	for (i = 0; i < mod->ehdr.e_shnum; i++)
		if (sh[i].sh_type == SHT_SYMTAB && sh[i].sh_addr != 0)
			symtab = i;
	if (symtab < 0)
		return 0;

	for (i = 0; i < mod->ehdr.e_shnum; i++) {
		if (sh[i].sh_type != SHT_RELA || sh[i].sh_addr == 0)
			continue;
		if (sh[i].sh_info >= (uint32_t)mod->ehdr.e_shnum)
			continue;

		base = sh[sh[i].sh_info].sh_addr;
		if (base == 0 || at < base ||
		    at >= base + sh[sh[i].sh_info].sh_size)
			continue;

		rela = fbsd_phys(k, sh[i].sh_addr);
		nrela = (int)(sh[i].sh_size / sizeof(*rela));
		for (j = 0; j < nrela; j++) {
			if (base + rela[j].r_offset != at)
				continue;

			symidx = (uint32_t)ELF64_R_SYM(rela[j].r_info);
			sym = fbsd_phys(k, sh[symtab].sh_addr);
			sym += symidx;
			shndx = sym->st_shndx;
			if (shndx == SHN_UNDEF ||
			    shndx >= (uint32_t)mod->ehdr.e_shnum ||
			    sh[shndx].sh_addr == 0)
				return 0;

			target = sh[shndx].sh_addr + sym->st_value +
			    (uint64_t)rela[j].r_addend;

			return target;
		}
	}

	return 0;
}

static bool
fbsd_provided_has(const char *name)
{
	int i;

	for (i = 0; i < fbsd_nprovided; i++)
		if (strcmp(fbsd_provided[i], name) == 0)
			return true;

	return false;
}

static void
fbsd_provided_add(const char *name)
{

	if (fbsd_nprovided == FBSD_MAXPROVIDED || fbsd_provided_has(name))
		return;

	strlcpy(fbsd_provided[fbsd_nprovided++], name,
	    sizeof(fbsd_provided[0]));
}

/*
 * Walk a loaded module's metadata: remember what it provides, and load what
 * it depends on.  Called with the module already in the staging area, as
 * FreeBSD parses its metadata after loading it too.
 */
static void
fbsd_moddep_walk(struct fbsd_kernel *k, const struct fbsd_module *mod,
    int depth)
{
	const Elf64_Shdr *set;
	uint64_t p, mdaddr, nameaddr;
	const char *name;
	int type;

	set = fbsd_mod_section(k, mod, "set_modmetadata_set");
	if (set == NULL)
		return;			/* nothing to say: no dependencies */

	for (p = set->sh_addr; p + sizeof(uint64_t) <= set->sh_addr +
	    set->sh_size; p += sizeof(uint64_t)) {
		mdaddr = fbsd_reloc_ptr(k, mod, p);
		if (mdaddr == 0)
			continue;

		type = *(const int *)(const void *)((const char *)
		    fbsd_phys(k, mdaddr) + MD_MD_TYPE);
		nameaddr = fbsd_reloc_ptr(k, mod, mdaddr + MD_MD_CVAL);
		if (nameaddr == 0)
			continue;
		name = fbsd_phys(k, nameaddr);

		switch (type) {
		case MDT_MODULE:
		case MDT_VERSION:
			fbsd_provided_add(name);
			break;
		case MDT_DEPEND:
			/*
			 * "kernel" is every module's first dependency and is
			 * not a file; anything else already loaded is done.
			 */
			if (strcmp(name, "kernel") == 0 ||
			    fbsd_provided_has(name))
				break;
			(void)fbsd_moddep_load(k, name, depth + 1);
			break;
		default:
			break;
		}
	}
}

/*
 * /boot/kernel/linker.hints: which file provides a module name.  The format
 * is kldxref(8)'s, read as stand/common/module.c reads it -- an int version,
 * then records of "int reclen; int type; <payload>", where an MDT_VERSION
 * payload is the module name, the version, and the file it is in.
 */
static bool
fbsd_hints_lookup(const char *dir, const char *modname, char *buf,
    size_t buflen)
{
	char path[PATH_MAX];
	struct stat st;
	uint8_t *hints = NULL, *p, *end;
	size_t size;
	bool found = false;
	int fd, reclen, type, namelen, kldlen;

	if ((size_t)snprintf(path, sizeof(path), "%s/linker.hints", dir) >=
	    sizeof(path))
		return false;

	fd = open(path, 0);
	if (fd < 0)
		return false;

	if (fstat(fd, &st) < 0 || st.st_size <= (off_t)sizeof(int) ||
	    st.st_size > FBSD_HINTS_MAXSZ)
		goto out;

	size = (size_t)st.st_size;
	hints = alloc(size);
	if (hints == NULL)
		goto out;
	if (read(fd, hints, size) != (ssize_t)size)
		goto out;

	/* The first int is the format version; 1 is all there has been. */
	p = hints + sizeof(int);
	end = hints + size;

	while (p + 2 * sizeof(int) <= end && !found) {
		memcpy(&reclen, p, sizeof(reclen));
		memcpy(&type, p + sizeof(int), sizeof(type));
		if (reclen <= 0 || p + sizeof(int) + reclen > end)
			break;

		if (type == MDT_VERSION) {
			uint8_t *cp = p + 2 * sizeof(int);

			namelen = *cp++;
			if (namelen == (int)strlen(modname) &&
			    memcmp(cp, modname, namelen) == 0) {
				cp += namelen;
				/* the version is int aligned from the start */
				cp = hints + roundup2((size_t)(cp - hints),
				    sizeof(int));
				cp += sizeof(int);		/* version */
				kldlen = *cp++;
				if (kldlen > 0 &&
				    cp + kldlen <= end &&
				    (size_t)kldlen < buflen) {
					memcpy(buf, cp, kldlen);
					buf[kldlen] = '\0';
					found = true;
				}
			}
		}

		p += sizeof(int) + reclen;
	}

out:
	if (hints != NULL)
		dealloc(hints, size);
	close(fd);

	return found;
}

/*
 * Load one module by name, and everything it needs.  The name is a module
 * name ("opensolaris"), not a file: the hints say which file has it, and
 * failing that "<name>.ko" is tried, as FreeBSD falls back to doing.
 */
/*
 * One entry of module_path, made absolute: an entry with a device of its
 * own ("hd1a:/boot/kernel") is taken as it stands, and one without
 * ("/boot/modules") is taken on the device the kernel came from.  Trailing
 * slashes go, as moduledir_rebuild() drops them.
 */
static bool
fbsd_modpath_entry(const char *kernel, const char *entry, size_t len,
    char *buf, size_t buflen)
{
	const char *colon;
	size_t devlen;

	while (len > 1 && entry[len - 1] == '/')
		len--;
	if (len == 0)
		return false;

	if (memchr(entry, ':', len) != NULL) {
		if (len >= buflen)
			return false;
		memcpy(buf, entry, len);
		buf[len] = '\0';
		return true;
	}

	colon = strchr(kernel, ':');
	if (colon == NULL)
		return false;
	devlen = (size_t)(colon - kernel) + 1;
	if (devlen + len >= buflen)
		return false;

	memcpy(buf, kernel, devlen);
	memcpy(buf + devlen, entry, len);
	buf[devlen + len] = '\0';

	return true;
}

/*
 * The directories to search, in order: "module_path" if the environment has
 * one, else the kernel's own directory and /boot/modules beside it.  Each
 * call hands back one entry; "n" counts from zero.
 */
bool
fbsd_modpath_nth(const char *kernel, int n, char *buf, size_t buflen)
{
	char dev[PATH_MAX];
	const char *path, *cp, *ep, *slash;
	int i;

	/*
	 * Without a kernel -- "pnpmatch" at the prompt, before anything is
	 * booted -- there is no directory to start from, so the default
	 * device stands in for the one the kernel would have come from.
	 */
	if (kernel == NULL || *kernel == '\0') {
		const char *defdev = get_default_device();

		if (defdev == NULL || *defdev == '\0')
			return false;
		snprintf(dev, sizeof(dev), "%s:/boot/kernel/kernel", defdev);
		kernel = dev;
	}

	path = kenv_get("module_path");
	if (path == NULL) {
		slash = strrchr(kernel, '/');
		if (slash == NULL)
			return false;
		if (n == 0) {
			if ((size_t)(slash - kernel) >= buflen)
				return false;
			memcpy(buf, kernel, (size_t)(slash - kernel));
			buf[slash - kernel] = '\0';
			return true;
		}
		if (n == 1)
			return fbsd_modpath_entry(kernel, "/boot/modules",
			    sizeof("/boot/modules") - 1, buf, buflen);
		return false;
	}

	for (i = 0, ep = path; *ep != '\0'; i++) {
		cp = ep;
		while (*ep != '\0' && *ep != ';')
			ep++;
		if (i == n)
			return fbsd_modpath_entry(kernel, cp,
			    (size_t)(ep - cp), buf, buflen);
		if (*ep == ';')
			ep++;
	}

	return false;
}

static int
fbsd_moddep_load(struct fbsd_kernel *k, const char *modname, int depth)
{
	char dir[PATH_MAX], file[PATH_MAX], path[PATH_MAX];
	int error, nmod, n;

	if (depth > 8) {
		printf("boot: %s: dependencies nested too deep\n", modname);
		return ELOOP;
	}
	if (fbsd_provided_has(modname))
		return 0;

	/* The first directory in module_path that has it. */
	path[0] = '\0';
	for (n = 0; fbsd_modpath_nth(k->name, n, dir, sizeof(dir)); n++) {
		if (!fbsd_hints_lookup(dir, modname, file, sizeof(file)))
			snprintf(file, sizeof(file), "%s.ko", modname);

		if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, file) >=
		    sizeof(path)) {
			path[0] = '\0';
			continue;
		}
		if (fbsd_file_exists(path))
			break;
		path[0] = '\0';
	}

	if (path[0] == '\0') {
		printf("boot: %s: not found in module_path\n", modname);
		return ENOENT;
	}

	/*
	 * strdup: fbsd_module_load() keeps the pointer and it becomes
	 * MODINFO_NAME in the blob handed to the kernel, long after this
	 * stack frame is gone.
	 */
	nmod = k->nmod;
	error = fbsd_module_load(k, strdup_sa(path));
	if (error != 0)
		return error;

	/*
	 * Whatever it turned out to provide counts as loaded, before the
	 * walk, so that a cycle between two modules cannot repeat.
	 */
	fbsd_provided_add(modname);
	if (k->nmod > nmod)
		fbsd_moddep_walk(k, &k->mod[nmod], depth);

	return 0;
}

/*
 * The entry points: load a module by name with its dependencies, and tell
 * the resolver about a module that was loaded by path, so that something
 * depending on it is not loaded twice.
 */
int
fbsd_module_load_deps(struct fbsd_kernel *k, const char *modname)
{

	return fbsd_moddep_load(k, modname, 0);
}

/*
 * Load a module named by path, then follow what it depends on, looking for
 * those in the same directory.  This is what every load goes through now --
 * loader.conf, module= and the ZFS root -- so that naming one module brings
 * what it needs with it.
 */
int
fbsd_module_load_path(struct fbsd_kernel *k, const char *path)
{
	int error, nmod;

	nmod = k->nmod;
	error = fbsd_module_load(k, path);
	if (error != 0 || k->nmod == nmod)
		return error;

	fbsd_moddep_walk(k, &k->mod[nmod], 0);

	return 0;
}

/*
 * What "pnpautoload" asked for at the prompt.  Modules are loaded into the
 * kernel's staging area, which does not exist until a boot is under way, so
 * the command records names and fbsd_modules_load() loads them -- the same
 * shape as upstream's "load" for NetBSD modules.
 */
#define FBSD_MAXPENDING	32

static char	fbsd_pending[FBSD_MAXPENDING][64];
static int	fbsd_npending;

void
fbsd_module_request(const char *modname)
{
	int i;

	for (i = 0; i < fbsd_npending; i++)
		if (strcmp(fbsd_pending[i], modname) == 0)
			return;

	if (fbsd_npending == FBSD_MAXPENDING) {
		printf("boot: too many modules requested\n");
		return;
	}

	strlcpy(fbsd_pending[fbsd_npending++], modname,
	    sizeof(fbsd_pending[0]));
}

int
fbsd_modules_pending(struct fbsd_kernel *k)
{
	int i, error;

	for (i = 0; i < fbsd_npending; i++) {
		error = fbsd_moddep_load(k, fbsd_pending[i], 0);
		if (error != 0)
			return error;
	}

	return 0;
}

void
fbsd_moddep_reset(void)
{

	fbsd_nprovided = 0;
}
