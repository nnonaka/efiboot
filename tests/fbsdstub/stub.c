/*
 * A stand-in for a FreeBSD/amd64 kernel, used to check what efiboot's
 * exec_freebsd() hands over.  It is entered exactly the way
 * sys/amd64/amd64/locore.S:btext is, walks the module metadata blob the
 * loader built, prints what it found to COM1 and halts.
 *
 * Everything is reported, and the invariants the real kernel depends on are
 * checked explicitly, so a failure here says which part of the handoff is
 * wrong.
 *
 * Built twice: without STUB_KERNPHYS it has no "kernphys" symbol and so
 * stands in for a pre-13 kernel, which the loader must copy down to physical
 * KERNLOAD; with it, for a relocatable one, which may run where it was
 * loaded.
 */

typedef unsigned char		uint8_t;
typedef unsigned short		uint16_t;
typedef unsigned int		uint32_t;
typedef unsigned long long	uint64_t;

#define KERNBASE	0xffffffff80000000ULL

#define MODINFO_END		0x0000
#define MODINFO_NAME		0x0001
#define MODINFO_TYPE		0x0002
#define MODINFO_ADDR		0x0003
#define MODINFO_SIZE		0x0004
#define MODINFO_ARGS		0x0005
#define MODINFO_METADATA	0x8000

#define MODINFOMD_SSYM		0x0003
#define MODINFOMD_ESYM		0x0004
#define MODINFOMD_ENVP		0x0006
#define MODINFOMD_HOWTO		0x0007
#define MODINFOMD_KERNEND	0x0008
#define MODINFOMD_FW_HANDLE	0x000c
#define MODINFOMD_EFI_MAP	0x1004
#define MODINFOMD_MODULEP	0x1006
#define MODINFOMD_EFI_ARCH	0x1008

#define COM1	0x3f8

static inline void
outb(uint16_t port, uint8_t v)
{
	__asm__ volatile("outb %0,%1" : : "a"(v), "Nd"(port));
}

static inline uint8_t
inb(uint16_t port)
{
	uint8_t v;

	__asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(port));
	return v;
}

static void
putc(char c)
{
	int i;

	for (i = 0; i < 100000 && (inb(COM1 + 5) & 0x20) == 0; i++)
		continue;
	outb(COM1, (uint8_t)c);
	if (c == '\n')
		putc('\r');
}

static void
puts(const char *s)
{
	while (*s != '\0')
		putc(*s++);
}

static void
puthex(uint64_t v)
{
	static const char d[] = "0123456789abcdef";
	char buf[17];
	int i = 16;

	buf[16] = '\0';
	do {
		buf[--i] = d[v & 0xf];
		v >>= 4;
	} while (v != 0);
	puts("0x");
	puts(&buf[i]);
}

static void
putdec(uint64_t v)
{
	char buf[21];
	int i = 20;

	buf[20] = '\0';
	do {
		buf[--i] = '0' + (char)(v % 10);
		v /= 10;
	} while (v != 0);
	puts(&buf[i]);
}

static const char *
mdname(uint32_t type)
{
	switch (type & ~MODINFO_METADATA) {
	case MODINFOMD_SSYM:		return "ssym";
	case MODINFOMD_ESYM:		return "esym";
	case MODINFOMD_ENVP:		return "envp";
	case MODINFOMD_HOWTO:		return "howto";
	case MODINFOMD_KERNEND:		return "kernend";
	case MODINFOMD_FW_HANDLE:	return "fw_handle";
	case MODINFOMD_EFI_MAP:		return "efi_map";
	case MODINFOMD_MODULEP:		return "modulep";
	case MODINFOMD_EFI_ARCH:	return "efi_arch";
	default:			return "?";
	}
}

#ifdef STUB_KERNPHYS
/*
 * The symbol a FreeBSD 13 or newer kernel exports to say it can run at any
 * 2MiB aligned physical address.  Only its presence in .symtab matters.
 */
uint64_t kernphys;
#endif

#ifdef STUB_BIG
/*
 * 4MiB of .data with markers at both ends and in the middle, so that a
 * multi-megabyte staging copy -- and in particular its last quadword -- is
 * checked rather than assumed.
 */
#define BIGWORDS	(4 * 1024 * 1024 / 8)
uint64_t bigdata[BIGWORDS] = {
	[0]			= 0x1111111111111111ULL,
	[1]			= 0x2222222222222222ULL,
	[BIGWORDS / 2]		= 0x3333333333333333ULL,
	[BIGWORDS - 2]		= 0x4444444444444444ULL,
	[BIGWORDS - 1]		= 0x5555555555555555ULL,
};
#endif

static int fails;

static void
check(const char *what, int ok)
{
	puts(ok ? "  ok   " : "  FAIL ");
	puts(what);
	putc('\n');
	if (!ok)
		fails++;
}

struct efi_map_header {
	uint64_t	memory_size;
	uint64_t	descriptor_size;
	uint32_t	descriptor_version;
};

void stub_main(uint32_t modulep, uint32_t kernend);

void
stub_main(uint32_t modulep, uint32_t kernend)
{
	const uint8_t *p = (const uint8_t *)(KERNBASE + modulep);
	uint32_t type, len;
	uint64_t v, md_kernend = 0, md_modulep = 0, md_envp = 0;
	uint64_t ssym = 0, esym = 0, fw = 0;
	int nname = 0, nmd = 0, haveend = 0, havemap = 0, havearch = 0;
	int atkernload;

	puts("\nSTUB: FreeBSD-like kernel entered\n");
	puts("  modulep "); puthex(modulep);
	puts("  kernend "); puthex(kernend); putc('\n');

	for (;;) {
		type = *(const uint32_t *)p;
		len = *(const uint32_t *)(p + 4);
		p += 8;
		if (type == MODINFO_END) {
			haveend = 1;
			break;
		}
		if ((type & MODINFO_METADATA) == 0) {
			switch (type) {
			case MODINFO_NAME:
				nname++;
				puts("  name     \"");
				puts((const char *)p);
				puts("\"\n");
				break;
			case MODINFO_TYPE:
				puts("  type     \"");
				puts((const char *)p);
				puts("\"\n");
				break;
			case MODINFO_ARGS:
				puts("  args     \"");
				puts((const char *)p);
				puts("\"\n");
				break;
			case MODINFO_ADDR:
				puts("  addr     ");
				puthex(*(const uint64_t *)p);
				putc('\n');
				break;
			case MODINFO_SIZE:
				puts("  size     ");
				putdec(*(const uint64_t *)p);
				putc('\n');
				break;
			default:
				puts("  unknown type ");
				puthex(type);
				putc('\n');
				break;
			}
		} else {
			nmd++;
			puts("  md ");
			puts(mdname(type));
			puts("\t");
			switch (type & ~MODINFO_METADATA) {
			case MODINFOMD_HOWTO:
				puthex(*(const uint32_t *)p);
				break;
			case MODINFOMD_EFI_ARCH:
				havearch = 1;
				putc('"');
				puts((const char *)p);
				putc('"');
				break;
			case MODINFOMD_EFI_MAP: {
				const struct efi_map_header *h = (const void *)p;

				havemap = 1;
				puts("size ");
				putdec(len);
				puts(", descriptors ");
				putdec(h->descriptor_size != 0 ?
				    h->memory_size / h->descriptor_size : 0);
				puts(", version ");
				putdec(h->descriptor_version);
				break;
			}
			default:
				v = len == 4 ? *(const uint32_t *)p :
				    *(const uint64_t *)p;
				puthex(v);
				switch (type & ~MODINFO_METADATA) {
				case MODINFOMD_KERNEND:	md_kernend = v; break;
				case MODINFOMD_MODULEP:	md_modulep = v; break;
				case MODINFOMD_ENVP:	md_envp = v;	break;
				case MODINFOMD_SSYM:	ssym = v;	break;
				case MODINFOMD_ESYM:	esym = v;	break;
				case MODINFOMD_FW_HANDLE: fw = v;	break;
				}
				break;
			}
			putc('\n');
		}
		p += (len + 7) & ~7U;
	}

	if (md_envp != 0) {
		const char *e = (const char *)(KERNBASE + md_envp);

		puts("  env     ");
		if (*e == '\0')
			puts("(empty)");
		while (*e != '\0') {
			putc('[');
			puts(e);
			putc(']');
			e += 1;
			while (e[-1] != '\0')
				e++;
		}
		putc('\n');
	}

	/*
	 * Where the image really ended up.  Both layouts map the low 4GB 1:1,
	 * so the same bytes seen through the low mapping and through KERNBASE
	 * mean the image is at physical KERNLOAD.
	 */
	atkernload = *(const uint64_t *)(KERNBASE + 0x200000) ==
	    *(const uint64_t *)(0x200000ULL) &&
	    *(const uint64_t *)(KERNBASE + 0x200100) ==
	    *(const uint64_t *)(0x200100ULL);

	puts("checks:\n");
	check("metadata list terminated", haveend);
	check("exactly one module (the kernel)", nname == 1);
	check("metadata items present", nmd >= 6);
	check("MODINFOMD_KERNEND matches the stack value",
	    md_kernend == kernend);
	check("MODINFOMD_MODULEP matches the stack value",
	    md_modulep == modulep);
	check("envp inside the loaded area", md_envp != 0 &&
	    md_envp < kernend);
	check("EFI memory map handed over", havemap);
	check("EFI arch handed over", havearch);
	check("EFI system table handle non-zero", fw != 0);
	check("symbols loaded (ssym < esym)", ssym != 0 && ssym < esym);
	check("kernel text mapped at KERNBASE+2M",
	    *(const uint32_t *)(KERNBASE + 0x200000) != 0);
#ifdef STUB_KERNPHYS
	check("relocatable kernel: kernphys exported", 1);
	puts(atkernload ? "  info   loaded at physical 2MiB\n" :
	    "  info   loaded above 2MiB, where the firmware had room\n");
#else
	check("pre-13 kernel: image is at physical 2MiB", atkernload);
#endif
#ifdef STUB_BIG
	check("4MiB of data survived the copy",
	    bigdata[0] == 0x1111111111111111ULL &&
	    bigdata[1] == 0x2222222222222222ULL &&
	    bigdata[BIGWORDS / 2] == 0x3333333333333333ULL &&
	    bigdata[BIGWORDS - 2] == 0x4444444444444444ULL &&
	    bigdata[BIGWORDS - 1] == 0x5555555555555555ULL);
#endif

	puts(fails == 0 ? "STUB: ALL CHECKS PASSED\n" :
	    "STUB: SOME CHECKS FAILED\n");
	puts("STUB: halting\n");

	for (;;)
		__asm__ volatile("hlt");
}
