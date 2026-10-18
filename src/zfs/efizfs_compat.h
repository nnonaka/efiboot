/*
 * What FreeBSD's standalone ZFS reader expects from its environment, mapped
 * onto NetBSD's libsa.  Included before the vendored sources in
 * src/zfs/efizfs.c; nothing else in the tree sees any of this.
 *
 * The one real difference is the allocator: libsa has alloc()/dealloc(size),
 * the ZFS code has malloc()/free().  Keep the size in a header word so free()
 * can give it back.
 */

#ifndef _EFIZFS_COMPAT_H
#define _EFIZFS_COMPAT_H

#include <sys/param.h>
#include <sys/endian.h>
#include <sys/queue.h>

#include <lib/libsa/stand.h>
#include <lib/libsa/saerrno.h>
#include <lib/libkern/libkern.h>	/* strlen and friends */

#include "devopen.h"		/* libzfs.h embeds a struct devdesc */

/*
 * Solaris/FreeBSD spellings that NetBSD's standalone headers do not have.
 * NEED_SOLARIS_BOOLEAN tells zfsimpl.h that boolean_t comes from elsewhere --
 * <sys/types.h> already has it, it just lacks the B_ names.
 */
#define NEED_SOLARIS_BOOLEAN
#ifndef B_FALSE
#define B_FALSE		0
#define B_TRUE		1
#endif

typedef unsigned int	uint_t;

#ifndef __DECONST
#define __DECONST(type, var)	((type)(uintptr_t)(const void *)(var))
#endif

/* The ZFS code's "checksum does not match" errno; not one of libsa's. */
#ifndef ECKSUM
#define ECKSUM		666
#endif

/* FreeBSD spellings that NetBSD's standalone headers do not have. */
#ifndef __unused
#define __unused	__attribute__((__unused__))
#endif
#ifndef nitems
#define nitems(x)	(sizeof((x)) / sizeof((x)[0]))
#endif
#ifndef powerof2
#define powerof2(x)	((((x) - 1) & (x)) == 0)
#endif
#ifndef roundup2
#define roundup2(x, y)	(((x) + ((y) - 1)) & (~((y) - 1)))
#endif
#ifndef rounddown2
#define rounddown2(x, y) ((x) & ~((y) - 1))
#endif

#define CTASSERT(x)	__CTASSERT(x)

/*
 * Allocation.  The reader wants a 16MiB dnode cache in zfs_init() alone,
 * which does not fit in efiboot's 8MiB libsa heap, so go to the firmware's
 * pool allocator instead.  All of this happens before ExitBootServices().
 * zfsimpl.c frees without a size, so carry one for realloc()'s sake.
 */
void	*efizfs_pool_alloc(size_t);
void	 efizfs_pool_free(void *);

struct efizfs_alloc_hdr {
	size_t	len;
	size_t	pad;		/* keep the payload 16 byte aligned */
};

static inline void *
efizfs_malloc(size_t len)
{
	struct efizfs_alloc_hdr *hdr;

	hdr = efizfs_pool_alloc(len + sizeof(*hdr));
	if (hdr == NULL)
		return NULL;
	hdr->len = len + sizeof(*hdr);

	return hdr + 1;
}

static inline void
efizfs_free(void *ptr)
{
	struct efizfs_alloc_hdr *hdr;

	if (ptr == NULL)
		return;
	hdr = (struct efizfs_alloc_hdr *)ptr - 1;
	efizfs_pool_free(hdr);
}

static inline void *
efizfs_calloc(size_t n, size_t len)
{
	void *ptr;

	ptr = efizfs_malloc(n * len);
	if (ptr != NULL)
		memset(ptr, 0, n * len);

	return ptr;
}

static inline void *
efizfs_realloc(void *ptr, size_t len)
{
	struct efizfs_alloc_hdr *hdr;
	void *new;
	size_t old;

	new = efizfs_malloc(len);
	if (new == NULL || ptr == NULL)
		return new;

	hdr = (struct efizfs_alloc_hdr *)ptr - 1;
	old = hdr->len - sizeof(*hdr);
	memcpy(new, ptr, old < len ? old : len);
	efizfs_free(ptr);

	return new;
}

static inline char *
efizfs_strdup(const char *s)
{
	size_t len = strlen(s) + 1;
	char *copy;

	copy = efizfs_malloc(len);
	if (copy != NULL)
		memcpy(copy, s, len);

	return copy;
}

static inline int
efizfs_bcmp(const void *a, const void *b, size_t len)
{
	return memcmp(a, b, len);
}

/*
 * zfsimpl.c builds a couple of strings with asprintf() and pages its pool
 * listing; neither needs to be more than this.
 */
static inline int
efizfs_asprintf(char **ret, const char *fmt, ...)
{
	va_list ap;
	char *buf;
	int len;

	buf = efizfs_malloc(256);
	if (buf == NULL)
		return -1;
	va_start(ap, fmt);
	len = vsnprintf(buf, 256, fmt, ap);
	va_end(ap);
	*ret = buf;

	return len;
}

static inline int
efizfs_pager_output(const char *s)
{
	printf("%s", s);

	return 0;
}

/*
 * Use libkern's string functions rather than libsa's: both archives are on
 * the link line, and pulling in libsa's bzero.o next to libkern's memset.o
 * (which defines bzero too) makes the two collide.
 */
#define bcmp(a, b, n)	efizfs_bcmp((a), (b), (n))
#define bzero(p, n)	memset((p), 0, (n))
#define bcopy(s, d, n)	memmove((d), (s), (n))
#define asprintf	efizfs_asprintf
#define pager_output	efizfs_pager_output
/* zfsimpl.c defines pager_printf() itself on top of pager_output(). */

#define malloc(n)	efizfs_malloc(n)
#define calloc(n, s)	efizfs_calloc((n), (s))
#define realloc(p, n)	efizfs_realloc((p), (n))
#define free(p)		efizfs_free(p)
#define strdup(s)	efizfs_strdup(s)

/*
 * zfsimpl.c uses these three for messages only.
 */
#define fprintf(f, ...)		printf(__VA_ARGS__)
#define vfprintf(f, f2, ap)	vprintf((f2), (ap))
#define stderr			0
#define stdout			0

#endif /* !_EFIZFS_COMPAT_H */
