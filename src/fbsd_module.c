/*
 * Preloading FreeBSD kernel modules (.ko).
 *
 * A FreeBSD module is a relocatable ELF object; the loader copies its
 * allocatable sections (plus the symbol, string and relocation sections)
 * into memory, records where each one landed in a copy of the section header
 * table, and hands that to the kernel as MODINFOMD_SHDR.  The kernel's
 * link_elf_obj then rebases and relocates it.  Nothing is relocated here.
 *
 * From FreeBSD's stand/common/load_elf_obj.c (__elfN(obj_loadimage)) and the
 * consumer side, sys/kern/link_elf_obj.c:link_elf_obj_preload_file().
 *
 * What a module depends on is resolved in src/fbsd_moddep.c, from its own
 * metadata and /boot/kernel/linker.hints, so naming one module brings what
 * it needs with it.
 */

#include <sys/param.h>
#include <sys/exec_elf.h>

#include "efiboot.h"

#include <lib/libsa/stand.h>

#include "efifreebsd.h"

/*
 * Give a module its own page, as the loader does, and keep each section at
 * the alignment the object asks for.
 */
static uint64_t
fbsd_mod_align(uint64_t addr, uint64_t align)
{
	if (align <= 1)
		return addr;

	return (addr + align - 1) & ~(align - 1);
}

int
fbsd_module_load(struct fbsd_kernel *k, const char *path)
{
	Elf64_Ehdr eh;
	Elf64_Shdr *sh;
	struct fbsd_module *mod;
	uint64_t first, last;
	size_t shsz;
	int fd, i, nsym, symidx, stridx, error;

	if (k->nmod == FBSD_MAXMODULES) {
		printf("boot: too many modules\n");
		return E2BIG;
	}

	fd = open(path, 0);
	if (fd < 0) {
		printf("boot: %s: %s\n", path, strerror(errno));
		return errno;
	}

	error = EFTYPE;
	if (read(fd, &eh, sizeof(eh)) != sizeof(eh) ||
	    memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 ||
	    eh.e_ident[EI_CLASS] != ELFCLASS64 ||
	    eh.e_machine != EM_X86_64 || eh.e_type != ET_REL ||
	    eh.e_shnum == 0 || eh.e_shoff == 0 ||
	    eh.e_shentsize != sizeof(Elf64_Shdr))
		goto out;

	shsz = (size_t)eh.e_shnum * eh.e_shentsize;
	sh = alloc(shsz);
	if (sh == NULL) {
		error = ENOMEM;
		goto out;
	}
	if (lseek(fd, eh.e_shoff, SEEK_SET) < 0 ||
	    read(fd, sh, shsz) != (ssize_t)shsz) {
		error = EIO;
		goto outsh;
	}

	for (i = 0; i < eh.e_shnum; i++)
		sh[i].sh_addr = 0;

	/* The module starts on a page of its own. */
	first = last = MD_ALIGN(k->kend);

	/* Everything the module will run out of. */
	for (i = 0; i < eh.e_shnum; i++) {
		if (sh[i].sh_size == 0 ||
		    (sh[i].sh_flags & SHF_ALLOC) == 0)
			continue;
		switch (sh[i].sh_type) {
		case SHT_PROGBITS:
		case SHT_NOBITS:
		case SHT_AMD64_UNWIND:	/* FreeBSD spells it SHT_X86_64_UNWIND */
		case SHT_INIT_ARRAY:
		case SHT_FINI_ARRAY:
			last = fbsd_mod_align(last, sh[i].sh_addralign);
			sh[i].sh_addr = last;
			last += sh[i].sh_size;
			break;
		default:
			break;
		}
	}

	/* The symbol table, its strings, and the section names. */
	nsym = 0;
	symidx = -1;
	for (i = 0; i < eh.e_shnum; i++) {
		if (sh[i].sh_type == SHT_SYMTAB) {
			nsym++;
			symidx = i;
		}
	}
	if (nsym != 1) {
		printf("boot: %s: no usable symbol table\n", path);
		goto outsh;
	}
	stridx = sh[symidx].sh_link;
	if (stridx <= 0 || stridx >= eh.e_shnum ||
	    sh[stridx].sh_type != SHT_STRTAB ||
	    eh.e_shstrndx == 0 || eh.e_shstrndx >= eh.e_shnum) {
		printf("boot: %s: no usable string table\n", path);
		goto outsh;
	}

	last = fbsd_mod_align(last, sh[symidx].sh_addralign);
	sh[symidx].sh_addr = last;
	last += sh[symidx].sh_size;

	last = fbsd_mod_align(last, sh[stridx].sh_addralign);
	sh[stridx].sh_addr = last;
	last += sh[stridx].sh_size;

	last = fbsd_mod_align(last, sh[eh.e_shstrndx].sh_addralign);
	sh[eh.e_shstrndx].sh_addr = last;
	last += sh[eh.e_shstrndx].sh_size;

	/* Relocations against sections that are being loaded. */
	for (i = 0; i < eh.e_shnum; i++) {
		if (sh[i].sh_type != SHT_REL && sh[i].sh_type != SHT_RELA)
			continue;
		if (sh[i].sh_info >= eh.e_shnum ||
		    (sh[sh[i].sh_info].sh_flags & SHF_ALLOC) == 0)
			continue;
		last = fbsd_mod_align(last, sh[i].sh_addralign);
		sh[i].sh_addr = last;
		last += sh[i].sh_size;
	}

	memset(fbsd_phys(k, first), 0, last - first);

	for (i = 0; i < eh.e_shnum; i++) {
		if (sh[i].sh_addr == 0 || sh[i].sh_type == SHT_NOBITS)
			continue;
		if (lseek(fd, sh[i].sh_offset, SEEK_SET) < 0 ||
		    read(fd, fbsd_phys(k, sh[i].sh_addr), sh[i].sh_size) !=
		    (ssize_t)sh[i].sh_size) {
			printf("boot: %s: short read\n", path);
			error = EIO;
			goto outsh;
		}
		twiddle();
	}

	mod = &k->mod[k->nmod++];
	mod->path = path;
	mod->addr = first;
	mod->size = last - first;
	mod->ehdr = eh;
	mod->shdr = sh;
	mod->shdrsz = shsz;

	k->kend = last;
	close(fd);

	printf("boot: module %s at 0x%llx (%llu bytes)\n", path,
	    (unsigned long long)first, (unsigned long long)mod->size);

	return 0;

outsh:
	dealloc(sh, shsz);
out:
	close(fd);
	if (error == EFTYPE)
		printf("boot: %s: not a FreeBSD kernel module\n", path);

	return error;
}

/*
 * Load the modules named with module= arguments, and -- when the root is on
 * ZFS, which GENERIC cannot mount without it -- zfs.ko from the directory
 * the kernel came from.
 */
int
fbsd_modules_load(struct fbsd_kernel *k)
{
	char path[PATH_MAX];
	const char *p, *word;
	size_t len, dirlen;
	int error;

	fbsd_moddep_reset();

	for (p = k->args == NULL ? "" : k->args; *p != '\0'; ) {
		while (*p == ' ' || *p == '\t')
			p++;
		word = p;
		while (*p != '\0' && *p != ' ' && *p != '\t')
			p++;
		len = p - word;
		if (len <= 7 || strncmp(word, "module=", 7) != 0)
			continue;

		word += 7;
		len -= 7;
		if (len >= sizeof(path))
			return ENAMETOOLONG;
		memcpy(path, word, len);
		path[len] = '\0';

		/*
		 * A path loads that file; a bare name is a module name, as
		 * loader.conf spells it, and is looked up in the directory
		 * the kernel came from.
		 */
		if (strchr(path, '/') != NULL)
			error = fbsd_module_load_path(k, strdup_sa(path));
		else {
			char dir[PATH_MAX];
			const char *slash = strrchr(k->name, '/');

			if (slash == NULL)
				return EINVAL;
			dirlen = (size_t)(slash - k->name);
			if (dirlen >= sizeof(dir))
				return ENAMETOOLONG;
			memcpy(dir, k->name, dirlen);
			dir[dirlen] = '\0';
			error = fbsd_module_load_deps(k, dir,
			    strdup_sa(path));
		}
		if (error != 0)
			return error;
	}

	if (!k->zfsroot || fbsd_module_named(k, "zfs.ko"))
		return 0;

	/* "<dir of the kernel>/zfs.ko" */
	p = strrchr(k->name, '/');
	if (p == NULL)
		return 0;
	dirlen = p - k->name + 1;
	if (dirlen + sizeof("zfs.ko") > sizeof(path))
		return 0;
	memcpy(path, k->name, dirlen);
	memcpy(path + dirlen, "zfs.ko", sizeof("zfs.ko"));

	printf("boot: root is ZFS, loading %s\n", path);

	return fbsd_module_load_path(k, strdup_sa(path));
}

bool
fbsd_module_named(const struct fbsd_kernel *k, const char *base)
{
	const char *p;
	int i;

	for (i = 0; i < k->nmod; i++) {
		p = strrchr(k->mod[i].path, '/');
		p = p == NULL ? k->mod[i].path : p + 1;
		if (strcmp(p, base) == 0)
			return true;
	}

	return false;
}

/*
 * libsa has no strdup(); module paths have to outlive the parsing loop.
 */
char *
strdup_sa(const char *s)
{
	size_t len = strlen(s) + 1;
	char *copy;

	copy = alloc(len);
	if (copy != NULL)
		memcpy(copy, s, len);

	return copy;
}
