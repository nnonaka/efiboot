/*
 * Reading /boot/loader.conf.
 *
 * FreeBSD's loader puts everything in loader.conf into the kernel
 * environment, and acts on the "<module>_load=YES" lines by preloading
 * /boot/kernel/<module>.ko.  Both matter: that is how zfs.ko gets loaded on a
 * ZFS root, and how a system tells the kernel things like
 * kern.geom.label.disk_ident.enable, without which an image that names its
 * file systems by GPT label will not find them.
 *
 * Only the plain "name=value" (optionally quoted) form is handled; the file
 * is shell syntax in principle, but loader.conf in practice is not.
 */

#include <sys/param.h>

#include "efiboot.h"

#include <lib/libsa/stand.h>

#include "efifreebsd.h"

#define CONFBUF		8192	/* kenv text collected from loader.conf */

static char	fbsd_conf_env[CONFBUF];
static size_t	fbsd_conf_envlen;

/*
 * "<dir>/<base>", where <dir> is the directory the kernel came from with the
 * last component removed as many times as asked.  "zfs:/boot/kernel/kernel"
 * with up=1 and "loader.conf" gives "zfs:/boot/loader.conf".
 */
static int
fbsd_conf_path(const struct fbsd_kernel *k, int up, const char *base,
    char *buf, size_t buflen)
{
	const char *end;
	size_t len;

	end = k->name + strlen(k->name);
	while (up-- >= 0) {
		while (end > k->name && *--end != '/')
			continue;
		if (end == k->name)
			return EINVAL;
	}

	len = end - k->name + 1;
	if (len + strlen(base) + 1 > buflen)
		return ENAMETOOLONG;
	memcpy(buf, k->name, len);
	strlcpy(buf + len, base, buflen - len);

	return 0;
}

static void
fbsd_conf_setenv(const char *name, size_t namelen, const char *val,
    size_t vallen)
{
	if (fbsd_conf_envlen + namelen + vallen + 2 > sizeof(fbsd_conf_env))
		return;

	memcpy(fbsd_conf_env + fbsd_conf_envlen, name, namelen);
	fbsd_conf_envlen += namelen;
	fbsd_conf_env[fbsd_conf_envlen++] = '=';
	memcpy(fbsd_conf_env + fbsd_conf_envlen, val, vallen);
	fbsd_conf_envlen += vallen;
	fbsd_conf_env[fbsd_conf_envlen++] = '\0';
}

const char *
fbsd_conf_env_get(size_t *lenp)
{
	*lenp = fbsd_conf_envlen;

	return fbsd_conf_env;
}

static bool
fbsd_conf_yes(const char *val, size_t len)
{
	return (len == 3 && strncasecmp(val, "YES", 3) == 0) ||
	    (len == 4 && strncasecmp(val, "TRUE", 4) == 0) ||
	    (len == 1 && *val == '1');
}

/*
 * One "name=value" line.  Lines that ask for a module are acted on here; the
 * rest become kernel environment.
 */
static void
fbsd_conf_line(struct fbsd_kernel *k, char *line, const char *moddir)
{
	char path[PATH_MAX];
	char *name, *val, *eq, *end;
	size_t namelen, vallen;

	while (*line == ' ' || *line == '\t')
		line++;
	if (*line == '#' || *line == '\0')
		return;

	eq = strchr(line, '=');
	if (eq == NULL)
		return;

	name = line;
	end = eq;
	while (end > name && (end[-1] == ' ' || end[-1] == '\t'))
		end--;
	namelen = end - name;
	if (namelen == 0)
		return;

	val = eq + 1;
	while (*val == ' ' || *val == '\t')
		val++;
	vallen = strlen(val);
	while (vallen > 0 && (val[vallen - 1] == ' ' ||
	    val[vallen - 1] == '\t' || val[vallen - 1] == '\r'))
		vallen--;
	if (vallen >= 2 && (*val == '"' || *val == '\'') &&
	    val[vallen - 1] == *val) {
		val++;
		vallen -= 2;
	}

	/* "<module>_load=YES" */
	if (namelen > 5 && strncmp(name + namelen - 5, "_load", 5) == 0) {
		if (!fbsd_conf_yes(val, vallen))
			return;
		namelen -= 5;
		if (strlen(moddir) + namelen + 4 >= sizeof(path))
			return;
		/* libsa's printf has no "%.*s": build it by hand. */
		strlcpy(path, moddir, sizeof(path));
		memcpy(path + strlen(moddir), name, namelen);
		memcpy(path + strlen(moddir) + namelen, ".ko", sizeof(".ko"));
		if (fbsd_module_named(k, strrchr(path, '/') + 1))
			return;
		(void)fbsd_module_load(k, strdup_sa(path));
		return;
	}

	fbsd_conf_setenv(name, namelen, val, vallen);
}

/*
 * Read /boot/loader.conf next to the kernel, if there is one.
 */
int
fbsd_conf_load(struct fbsd_kernel *k)
{
	char path[PATH_MAX], moddir[PATH_MAX];
	char *buf, *line, *next;
	struct stat sb;
	ssize_t got;
	int fd;

	if (fbsd_conf_path(k, 1, "loader.conf", path, sizeof(path)) != 0 ||
	    fbsd_conf_path(k, 0, "", moddir, sizeof(moddir)) != 0)
		return 0;

	fd = open(path, 0);
	if (fd < 0)
		return 0;		/* no loader.conf is fine */

	if (fstat(fd, &sb) != 0 || sb.st_size <= 0 ||
	    sb.st_size > 256 * 1024) {
		close(fd);
		return 0;
	}

	buf = alloc(sb.st_size + 1);
	if (buf == NULL) {
		close(fd);
		return ENOMEM;
	}
	got = read(fd, buf, sb.st_size);
	close(fd);
	if (got <= 0) {
		dealloc(buf, sb.st_size + 1);
		return 0;
	}
	buf[got] = '\0';

	printf("boot: reading %s\n", path);

	for (line = buf; line != NULL && *line != '\0'; line = next) {
		next = strchr(line, '\n');
		if (next != NULL)
			*next++ = '\0';
		fbsd_conf_line(k, line, moddir);
	}

	dealloc(buf, sb.st_size + 1);

	return 0;
}
