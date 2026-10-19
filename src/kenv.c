/*
 * The kernel environment, as FreeBSD's loader has one.
 *
 *	> set vfs.root.mountfrom=ufs:/dev/ada0p2
 *	> set hw.uart.console=io:0x3f8,br:115200
 *	> show
 *	kern.geom.label.disk_ident.enable="0"		(loader.conf)
 *	vfs.root.mountfrom="ufs:/dev/ada0p2"		(set)
 *	> unset vfs.root.mountfrom
 *
 * A FreeBSD kernel takes its tunables from an environment the loader hands
 * over -- "name=value\0name=value\0\0" at MODINFOMD_ENVP -- and everything
 * in /boot/loader.conf that is not a module goes into it.  Until now this
 * tree built that blob straight out of loader.conf and the boot command
 * line, with nowhere to put a variable by hand; that is what this file is.
 *
 * Where entries come from, and what wins:
 *
 *	1. "name=value" words on the boot command line.  Emitted first, and
 *	   the kernel keeps the first of a repeated name
 *	   (kern/kern_environment.c), so what was typed now beats what a file
 *	   said earlier;
 *	2. this store: /boot/loader.conf (src/fbsd_conf.c), "kenv.<name>=" in
 *	   efiboot.cfg, and "set" at the prompt.  A later write replaces an
 *	   earlier one, so "set" overrides loader.conf, as it does in
 *	   FreeBSD's loader;
 *	3. what src/exec_freebsd.c adds when nothing above set it: the ZFS
 *	   root, acpi.rsdp, and the serial console for "-h".
 *
 * It is a FreeBSD thing.  NetBSD takes its boot information through
 * BTINFO_* records, Linux through its command line and MINIX through
 * multiboot2, and none of them look at this.  The commands are here
 * whatever is being booted, since a variable set before the menu is still
 * there afterwards, but only a FreeBSD boot reads them.
 */

#include <sys/param.h>
#include <sys/queue.h>

#include "efiboot.h"
#include "kenv.h"

#include <lib/libsa/stand.h>

struct kenv_var {
	char			*name;
	char			*value;
	const char		*origin;	/* who set it, for "show" */
	TAILQ_ENTRY(kenv_var)	entries;
};

static TAILQ_HEAD(, kenv_var) kenv_vars = TAILQ_HEAD_INITIALIZER(kenv_vars);

static char *
kenv_strdup(const char *s, size_t len)
{
	char *p;

	p = alloc(len + 1);
	if (p == NULL)
		return NULL;
	memcpy(p, s, len);
	p[len] = '\0';

	return p;
}

static struct kenv_var *
kenv_find(const char *name, size_t namelen)
{
	struct kenv_var *v;

	TAILQ_FOREACH(v, &kenv_vars, entries)
		if (strlen(v->name) == namelen &&
		    strncmp(v->name, name, namelen) == 0)
			return v;

	return NULL;
}

/*
 * Set one, replacing whatever was there.  The name and value need not be
 * NUL terminated: loader.conf hands over pointers into the file it is
 * parsing.
 */
void
kenv_setn(const char *name, size_t namelen, const char *value, size_t vallen,
    const char *origin)
{
	struct kenv_var *v;
	char *nvalue;

	if (namelen == 0)
		return;

	nvalue = kenv_strdup(value, vallen);
	if (nvalue == NULL)
		return;

	v = kenv_find(name, namelen);
	if (v != NULL) {
		dealloc(v->value, strlen(v->value) + 1);
		v->value = nvalue;
		v->origin = origin;
		return;
	}

	v = alloc(sizeof(*v));
	if (v == NULL) {
		dealloc(nvalue, vallen + 1);
		return;
	}
	v->name = kenv_strdup(name, namelen);
	if (v->name == NULL) {
		dealloc(nvalue, vallen + 1);
		dealloc(v, sizeof(*v));
		return;
	}
	v->value = nvalue;
	v->origin = origin;
	TAILQ_INSERT_TAIL(&kenv_vars, v, entries);
}

void
kenv_set(const char *name, const char *value, const char *origin)
{

	kenv_setn(name, strlen(name), value, strlen(value), origin);
}

const char *
kenv_get(const char *name)
{
	struct kenv_var *v;

	v = kenv_find(name, strlen(name));

	return v != NULL ? v->value : NULL;
}

bool
kenv_unset(const char *name)
{
	struct kenv_var *v;

	v = kenv_find(name, strlen(name));
	if (v == NULL)
		return false;

	TAILQ_REMOVE(&kenv_vars, v, entries);
	dealloc(v->name, strlen(v->name) + 1);
	dealloc(v->value, strlen(v->value) + 1);
	dealloc(v, sizeof(*v));

	return true;
}

/*
 * The whole store as the kernel wants it: "name=value" NUL terminated, one
 * after another.  With buf NULL nothing is written and the size is
 * measured, which is how src/exec_freebsd.c reserves room for it.
 */
size_t
kenv_emit(char *buf, size_t buflen)
{
	struct kenv_var *v;
	size_t len, total = 0;

	TAILQ_FOREACH(v, &kenv_vars, entries) {
		len = strlen(v->name) + 1 + strlen(v->value) + 1;
		if (buf != NULL) {
			if (total + len > buflen)
				break;
			snprintf(buf + total, buflen - total, "%s=%s", v->name,
			    v->value);
		}
		total += len;
	}

	return total;
}

/*
 * set name=value -- FreeBSD's loader spells it this way, and so does
 * everything written about it.  "set name" with no value sets it empty,
 * which is what their loader does too.
 */
void
command_set(char *arg)
{
	char *eq;

	while (*arg == ' ' || *arg == '\t')
		arg++;
	if (*arg == '\0') {
		printf("usage: set <name>=<value>\n");
		return;
	}

	eq = strchr(arg, '=');
	if (eq == NULL)
		kenv_set(arg, "", "set");
	else
		kenv_setn(arg, (size_t)(eq - arg), eq + 1, strlen(eq + 1),
		    "set");
}

void
command_unset(char *arg)
{

	while (*arg == ' ' || *arg == '\t')
		arg++;
	if (*arg == '\0') {
		printf("usage: unset <name>\n");
		return;
	}

	if (!kenv_unset(arg))
		printf("unset: %s: not set\n", arg);
}

/*
 * show [name] -- everything, or one.  The origin is worth showing: on a
 * machine that will not boot, "which of these came from loader.conf" is the
 * question being asked.
 */
void
command_show(char *arg)
{
	struct kenv_var *v;
	bool one = false;

	while (*arg == ' ' || *arg == '\t')
		arg++;

	TAILQ_FOREACH(v, &kenv_vars, entries) {
		if (*arg != '\0' && strcmp(v->name, arg) != 0)
			continue;
		printf("%s=\"%s\"", v->name, v->value);
		if (v->origin != NULL)
			printf("\t(%s)", v->origin);
		printf("\n");
		one = true;
	}

	if (!one) {
		if (*arg != '\0')
			printf("show: %s: not set\n", arg);
		else
			printf("no kernel environment set\n");
	}
}
