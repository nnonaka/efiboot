/*
 * "lua": a Lua interpreter at the boot prompt, the way FreeBSD's loader has
 * one.
 *
 *	> lua					the interpreter, one line at a
 *						time; "." or EOF to leave
 *	> lua /boot/lua/boot.lua		run a script
 *	> lua -e 'for _,p in ipairs(loader.partitions()) do ... end'
 *
 * Upstream Lua 5.4 is under lua/ and FreeBSD's standalone glue under
 * freebsd/stand/liblua; neither is modified.  What makes them build here is
 * FreeBSD's trick of giving Lua an int64 lua_Number (luaconf.local.h), so
 * nothing in the VM needs floating point, plus the shim headers in
 * src/include/lua.  This file is the rest: the allocator, the command, and
 * the "loader" table below.
 *
 * What a script can call:
 *
 *	loader.printf(fmt, ...)		print, with Lua's string.format
 *	loader.command("boot hd0a:/netbsd -s")
 *					run any prompt command, as typed
 *	loader.partitions()		what "lspart" lists, as a table of
 *					{dev, label, ostype, bootme,
 *					 bootonce, bootfailed}
 *	loader.ls(path)			names in a directory
 *	loader.getkey(seconds)		one keystroke, "" on timeout
 *	loader.delay(seconds)
 *	loader.bootdev()		the device a kernel is expected on
 *	loader.version()		{name, rev, kernrev}
 *	loader.bootcommand(dev)		what ps-menu would boot there
 *	loader.boot(dev)		boot it, as ps-menu would
 *	loader.clear()			clear the screen
 *	loader.dofile(path)		run another script, return its value
 *	loader.readfile(path)		a file as a string, or nil
 *	loader.bootenvs()		the ZFS boot environments, with
 *					EFIBOOT_ZFS: {pool, name, bootfs,
 *					bootonce}
 *
 * There is no loader.getenv(): upstream efiboot has no environment to read,
 * unlike FreeBSD's loader, where the kernel environment is the main thing
 * its Lua talks to.  Variables live in boot.cfg and in the commands this
 * tree adds, and loader.command() reaches those.
 *
 * and the standard base and string libraries.  There is no io, no os, no
 * math (an integer-only Lua has no use for it) and no coroutine: FreeBSD
 * leaves those out of its loader too, and each one is weight in an .efi.
 *
 * Scripts are a convenience, not a security boundary.  Anything "lua" can do
 * can already be typed at the prompt.
 */

#include <sys/param.h>

#include "efiboot.h"
#include "efifile.h"
#include "efiblock.h"
#include "lspart.h"
#ifdef EFIBOOT_ZFS
#include "zfs/efizfs.h"
#endif

#include <lib/libsa/stand.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

/*
 * FreeBSD's luaconf.local.h does "#define panic lua_panic", to keep
 * lauxlib.c's own static panic() from colliding with libsa's.  In this file
 * panic() means libsa's again.
 */
#undef panic

#define LUA_MAXLINE	512

void	docommand(char *);		/* src/prompt.c */

extern const char bootprog_name[], bootprog_rev[], bootprog_kernrev[];

/*
 * malloc/free/realloc/abs for the Lua sources that call them -- lauxlib's
 * default allocator and FreeBSD's lstd.c, which include no header of ours
 * and so cannot be redirected.  They are defined here under their own names
 * because nothing else in this binary has them: libsa allocates with
 * alloc()/dealloc(), which want the size back, so it is kept in a header
 * ahead of the block.  Only the Lua build pulls this file in.
 */
/* abs() is libkern's static inline, already in scope through efiboot.h. */

struct lua_alloc_hdr {
	size_t		size;
	uint64_t	pad;		/* keep the payload 16-byte aligned */
};

void *
malloc(size_t size)
{
	struct lua_alloc_hdr *h;

	h = alloc(sizeof(*h) + size);
	if (h == NULL)
		return NULL;
	h->size = size;

	return h + 1;
}

void
free(void *ptr)
{
	struct lua_alloc_hdr *h;

	if (ptr == NULL)
		return;
	h = (struct lua_alloc_hdr *)ptr - 1;
	dealloc(h, sizeof(*h) + h->size);
}

void *
realloc(void *ptr, size_t size)
{
	struct lua_alloc_hdr *h;
	void *nptr;

	if (ptr == NULL)
		return malloc(size);
	if (size == 0) {
		free(ptr);
		return NULL;
	}

	h = (struct lua_alloc_hdr *)ptr - 1;
	nptr = malloc(size);
	if (nptr == NULL)
		return NULL;
	memcpy(nptr, ptr, h->size < size ? h->size : size);
	free(ptr);

	return nptr;
}

/*
 * What the shim <stdlib.h> points abort() and exit() at.  Lua only reaches
 * them if an unprotected error gets past efi_lua_panic() below, which
 * nothing here should: every chunk runs under lua_pcall().
 */
__dead void
lua_efi_abort(const char *what)
{

	panic("%s", what);
}

static lua_State	*efi_lua;

static bool	efi_lua_loadfile(lua_State *, const char *);

/*
 * libsa has alloc()/dealloc() rather than realloc(), which is no loss: Lua
 * hands the old size to every call, so there is nothing to track.
 */
static void *
efi_lua_alloc(void *ud __unused, void *ptr, size_t osize, size_t nsize)
{
	void *nptr;

	if (nsize == 0) {
		if (ptr != NULL)
			dealloc(ptr, osize);
		return NULL;
	}

	nptr = alloc(nsize);
	if (nptr == NULL)
		return NULL;

	if (ptr != NULL) {
		memcpy(nptr, ptr, osize < nsize ? osize : nsize);
		dealloc(ptr, osize);
	}

	return nptr;
}

static int
efi_lua_panic(lua_State *L)
{

	printf("lua: unprotected error: %s\n",
	    lua_tostring(L, -1) != NULL ? lua_tostring(L, -1) : "?");

	return 0;
}

/*
 * loader.printf(fmt, ...) -- string.format, then out to the console.  Lua's
 * own print() goes through lua_writestring (FreeBSD's lstd.h) and is there
 * too; this one is for the formatting.
 */
static int
lua_loader_printf(lua_State *L)
{
	const char *s;

	luaL_checkstring(L, 1);
	lua_getglobal(L, "string");
	lua_getfield(L, -1, "format");
	lua_remove(L, -2);
	lua_insert(L, 1);
	lua_call(L, lua_gettop(L) - 1, 1);

	s = lua_tostring(L, -1);
	if (s != NULL)
		printf("%s", s);

	return 0;
}

static int
lua_loader_bootdev(lua_State *L)
{
	const char *dev = get_default_device();

	if (dev == NULL || dev[0] == '\0')
		lua_pushnil(L);
	else
		lua_pushstring(L, dev);

	return 1;
}

static int
lua_loader_version(lua_State *L)
{

	lua_newtable(L);
	lua_pushstring(L, bootprog_name);
	lua_setfield(L, -2, "name");
	lua_pushstring(L, bootprog_rev);
	lua_setfield(L, -2, "rev");
	lua_pushstring(L, bootprog_kernrev);
	lua_setfield(L, -2, "kernrev");

	return 1;
}

/*
 * loader.command("boot hd0a:/netbsd -s") -- the prompt's own dispatcher, so
 * a script can do anything that can be typed, including the commands this
 * packaging adds.  docommand() writes into the string it is given, hence the
 * copy.
 */
static int
lua_loader_command(lua_State *L)
{
	const char *cmd = luaL_checkstring(L, 1);
	char buf[LUA_MAXLINE];

	if (strlen(cmd) >= sizeof(buf))
		return luaL_error(L, "command too long");

	strlcpy(buf, cmd, sizeof(buf));
	docommand(buf);

	return 0;
}

struct lua_partcb {
	lua_State	*L;
	int		n;
};

static void
lua_loader_part(struct efi_block_dev *bdev, struct efi_block_part *bpart,
    void *arg)
{
	struct lua_partcb *cb = arg;
	lua_State *L = cb->L;
	char devname[16], label[48];
	const char *ostype;
	uint64_t attr;

	if (part_is_esp(bpart))
		return;

	snprintf(devname, sizeof(devname), "hd%u%c", bdev->index,
	    bpart->index + 'a');
	part_label(bpart, label, sizeof(label));
	ostype = part_ostype(devname);
	attr = part_bootattr(bpart);

	lua_newtable(L);
	lua_pushstring(L, devname);
	lua_setfield(L, -2, "dev");
	lua_pushstring(L, label);
	lua_setfield(L, -2, "label");
	if (ostype != NULL) {
		lua_pushstring(L, ostype);
		lua_setfield(L, -2, "ostype");
	}
	lua_pushboolean(L, (attr & GPT_ENT_ATTR_BOOTME) != 0);
	lua_setfield(L, -2, "bootme");
	lua_pushboolean(L, (attr & GPT_ENT_ATTR_BOOTONCE) != 0);
	lua_setfield(L, -2, "bootonce");
	lua_pushboolean(L, (attr & GPT_ENT_ATTR_BOOTFAILED) != 0);
	lua_setfield(L, -2, "bootfailed");

	lua_rawseti(L, -2, ++cb->n);
}

/*
 * loader.partitions() -- what "lspart" prints, as a table.  A partition with
 * nothing recognisable on it has no "ostype" field rather than a dash, since
 * a script wants nil there.
 */
static int
lua_loader_partitions(lua_State *L)
{
	struct lua_partcb cb;

	lua_newtable(L);
	cb.L = L;
	cb.n = 0;
	efi_block_foreach_part(lua_loader_part, &cb);

	return 1;
}

static lua_State	*lua_ls_state;
static int		 lua_ls_n;

static void
lua_loader_ls_cb(const char *name, const char *type)
{

	lua_newtable(lua_ls_state);
	lua_pushstring(lua_ls_state, name);
	lua_setfield(lua_ls_state, -2, "name");
	lua_pushstring(lua_ls_state, type);
	lua_setfield(lua_ls_state, -2, "type");
	lua_rawseti(lua_ls_state, -2, ++lua_ls_n);
}

/*
 * loader.ls("hd0a:/boot") -- the names in a directory, through the same
 * sorted scan "load_mods" uses, so a pattern can be given as well.
 */
static int
lua_loader_ls(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	char buf[PATH_MAX];

	if (strlen(path) >= sizeof(buf))
		return luaL_error(L, "path too long");
	strlcpy(buf, path, sizeof(buf));

	lua_newtable(L);
	lua_ls_state = L;
	lua_ls_n = 0;
	dir_foreach(buf, lua_loader_ls_cb);
	lua_ls_state = NULL;

	return 1;
}

static int
lua_loader_getkey(lua_State *L)
{
	lua_Integer timeout = luaL_optinteger(L, 1, 0);
	char key[2];

	key[0] = awaitkey((int)timeout, 0);
	key[1] = '\0';
	lua_pushstring(L, key[0] == '\0' ? "" : key);

	return 1;
}

static int
lua_loader_delay(lua_State *L)
{
	lua_Integer seconds = luaL_checkinteger(L, 1);

	if (seconds > 0)
		(void)awaitkey((int)seconds, 0);

	return 0;
}

/*
 * loader.clear() -- the firmware's own clear, which is what boot.c uses for
 * the vendored menu.  A menu that cannot clear the screen is not much of a
 * menu, and escape sequences are not reliable across firmware consoles.
 */
static int
lua_loader_clear(lua_State *L __unused)
{

	(void)uefi_call_wrapper(ST->ConOut->ClearScreen, 1, ST->ConOut);

	return 0;
}

/*
 * loader.bootcommand(dev) -- what ps-menu would boot on that partition, as
 * a string, or nil.  src/psmenu.c keeps the per-system knowledge.
 */
static int
lua_loader_bootcommand(lua_State *L)
{
	const char *dev = luaL_checkstring(L, 1);
	char cmd[PATH_MAX];

	if (!psmenu_bootcmd_dev(dev, cmd, sizeof(cmd))) {
		lua_pushnil(L);
		return 1;
	}

	lua_pushstring(L, cmd);

	return 1;
}

/*
 * loader.boot(dev) -- boot that partition the way ps-menu does, modules,
 * multiboot2, GPT write-back and all.  It does not come back unless the
 * boot failed.
 */
static int
lua_loader_boot(lua_State *L)
{
	const char *dev = luaL_checkstring(L, 1);

	psmenu_boot_dev(dev);

	return 0;
}

/*
 * loader.readfile(path) -- a file as a string, or nil.  config.lua reads
 * loader.conf with it; FreeBSD's Lua has io.open for this, which this build
 * does not (no io library), so the one thing it was wanted for is a
 * binding.
 */
static int
lua_loader_readfile(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	luaL_Buffer b;
	char chunk[1024];
	ssize_t n;
	int fd;

	fd = open(path, 0);
	if (fd < 0) {
		lua_pushnil(L);
		return 1;
	}

	luaL_buffinit(L, &b);
	for (;;) {
		n = read(fd, chunk, sizeof(chunk));
		if (n <= 0)
			break;
		luaL_addlstring(&b, chunk, (size_t)n);
	}
	(void)close(fd);
	luaL_pushresult(&b);

	return 1;
}

/*
 * loader.dofile(path) -- run another script and hand back what it returns,
 * so that a menu can be split into modules the way FreeBSD's /boot/lua is.
 * Lua's own require() needs a package searcher and an io library; this is
 * the one line of it that matters here.
 */
static int
lua_loader_dofile(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);

	if (!efi_lua_loadfile(L, path))
		return luaL_error(L, "cannot read %s", path);

	lua_call(L, 0, 1);

	return 1;
}

#if defined(EFIBOOT_ZFS)
static void
lua_loader_be(const char *pool, const char *be, bool bootfs, bool bootonce,
    void *arg)
{
	lua_State *L = arg;
	int n;

	n = (int)lua_rawlen(L, -1) + 1;

	lua_newtable(L);
	lua_pushstring(L, pool);
	lua_setfield(L, -2, "pool");
	lua_pushstring(L, be);
	lua_setfield(L, -2, "name");
	lua_pushboolean(L, bootfs);
	lua_setfield(L, -2, "bootfs");
	lua_pushboolean(L, bootonce);
	lua_setfield(L, -2, "bootonce");

	lua_rawseti(L, -2, n);
}

/*
 * loader.bootenvs() -- the ZFS boot environments, as a table of
 * {pool, name, bootfs, bootonce}, for the menu to offer.  Booting one is
 * loader.command("bootenv <name>"), which takes a bootonce as it goes.
 */
static int
lua_loader_bootenvs(lua_State *L)
{

	lua_newtable(L);
	zfsbe_foreach(lua_loader_be, L);

	return 1;
}
#endif

static const luaL_Reg loader_lib[] = {
	{ "printf",	lua_loader_printf },
	{ "command",	lua_loader_command },
	{ "bootdev",	lua_loader_bootdev },
	{ "boot",	lua_loader_boot },
	{ "bootcommand", lua_loader_bootcommand },
#if defined(EFIBOOT_ZFS)
	{ "bootenvs",	lua_loader_bootenvs },
#endif
	{ "clear",	lua_loader_clear },
	{ "dofile",	lua_loader_dofile },
	{ "readfile",	lua_loader_readfile },
	{ "version",	lua_loader_version },
	{ "partitions",	lua_loader_partitions },
	{ "ls",		lua_loader_ls },
	{ "getkey",	lua_loader_getkey },
	{ "delay",	lua_loader_delay },
	{ NULL,		NULL },
};

/*
 * One interpreter for the life of the loader, so state set by a script
 * survives into the next "lua" and a boot.cfg script can leave things behind
 * for the prompt.
 */
static lua_State *
efi_lua_open(void)
{
	lua_State *L;

	if (efi_lua != NULL)
		return efi_lua;

	L = lua_newstate(efi_lua_alloc, NULL);
	if (L == NULL) {
		printf("lua: out of memory\n");
		return NULL;
	}
	lua_atpanic(L, efi_lua_panic);

	luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
	lua_pop(L, 1);
	luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
	lua_pop(L, 1);

	luaL_newlib(L, loader_lib);
	lua_setglobal(L, "loader");

	efi_lua = L;

	return L;
}

static void
efi_lua_report(lua_State *L, int status)
{
	const char *msg;

	if (status == LUA_OK)
		return;

	msg = lua_tostring(L, -1);
	printf("lua: %s\n", msg != NULL ? msg : "unknown error");
	lua_pop(L, 1);
}

static void
efi_lua_dostring(lua_State *L, const char *chunk, const char *name)
{
	int status;

	status = luaL_loadbuffer(L, chunk, strlen(chunk), name);
	if (status == LUA_OK)
		status = lua_pcall(L, 0, 0, 0);

	efi_lua_report(L, status);
}

/*
 * A script off any device this loader can read, left on the stack as a
 * function.  Read in chunks and grown rather than sized first: the
 * firmware's own file system (fs0:) has no stat, so the size is not there
 * to ask for, and a boot script is small enough that it does not matter.
 */
#define LUA_CHUNK	4096

static bool
efi_lua_loadfile(lua_State *L, const char *path)
{
	char *buf = NULL, *nbuf;
	size_t len = 0, cap = 0;
	ssize_t n;
	int fd;
	bool ok = false;

	fd = open(path, 0);
	if (fd < 0)
		return false;

	for (;;) {
		if (len == cap) {
			cap += LUA_CHUNK;
			nbuf = realloc(buf, cap + 1);
			if (nbuf == NULL)
				goto out;
			buf = nbuf;
		}
		n = read(fd, buf + len, cap - len);
		if (n < 0)
			goto out;
		if (n == 0)
			break;
		len += (size_t)n;
	}

	if (len == 0)
		goto out;
	buf[len] = '\0';

	ok = luaL_loadbuffer(L, buf, len, path) == LUA_OK;
	if (!ok)
		efi_lua_report(L, LUA_ERRSYNTAX);

out:
	(void)close(fd);
	free(buf);

	return ok;
}

/*
 * The same, run: for the "lua <file>" command and for "lua=" in boot.cfg.
 */
static void
efi_lua_dofile(lua_State *L, const char *path)
{

	if (!efi_lua_loadfile(L, path)) {
		printf("lua: %s: cannot read it\n", path);
		return;
	}

	/*
	 * The chunk is given its own path as "...", so that a script can find
	 * a module beside it whichever device and spelling it was reached by.
	 */
	lua_pushstring(L, path);
	efi_lua_report(L, lua_pcall(L, 1, 0, 0));
}

/*
 * The interpreter, a line at a time.  "." on its own leaves, as "quit" would
 * be a name a script might want.  An expression is printed, so "1+1" and
 * "loader.getenv('bootpath')" do what is expected of a prompt.
 */
static void
efi_lua_interactive(lua_State *L)
{
	char line[LUA_MAXLINE], chunk[LUA_MAXLINE + 16];
	int status;

	printf("lua %s -- \".\" to leave\n", LUA_VERSION_MAJOR "."
	    LUA_VERSION_MINOR);

	for (;;) {
		printf("lua> ");
		line[0] = '\0';
		kgets(line, sizeof(line));
		if (strcmp(line, ".") == 0)
			break;
		if (line[0] == '\0')
			continue;

		/* An expression first, so that a value gets printed. */
		snprintf(chunk, sizeof(chunk), "return %s", line);
		status = luaL_loadbuffer(L, chunk, strlen(chunk), "=stdin");
		if (status != LUA_OK) {
			lua_pop(L, 1);
			status = luaL_loadbuffer(L, line, strlen(line),
			    "=stdin");
		}

		if (status == LUA_OK)
			status = lua_pcall(L, 0, LUA_MULTRET, 0);

		if (status != LUA_OK) {
			efi_lua_report(L, status);
			continue;
		}

		/* Print whatever the line evaluated to, as lua(1) does. */
		if (lua_gettop(L) > 0) {
			lua_getglobal(L, "print");
			lua_insert(L, 1);
			if (lua_pcall(L, lua_gettop(L) - 1, 0, 0) != LUA_OK)
				efi_lua_report(L, LUA_ERRRUN);
		}
		lua_settop(L, 0);
	}
}

void
command_lua(char *arg)
{
	lua_State *L;

	while (*arg == ' ' || *arg == '\t')
		arg++;

	L = efi_lua_open();
	if (L == NULL)
		return;

	if (*arg == '\0')
		efi_lua_interactive(L);
	else if (strncmp(arg, "-e", 2) == 0) {
		arg += 2;
		while (*arg == ' ' || *arg == '\t')
			arg++;
		efi_lua_dostring(L, arg, "=(command line)");
	} else
		efi_lua_dofile(L, arg);
}

/*
 * The menu script, where FreeBSD's loader keeps its own: /boot/lua/loader.lua
 * on the file system this .efi came from, else on the device the kernel is
 * expected on.  src/psmenu.c calls this before falling back to its built-in
 * menu, so a tree with a script in it gets the script and one without
 * behaves exactly as before.
 *
 * Only a path that opens is run, and a script that returns leaves the
 * loader to carry on as it would have.
 */
bool
lua_automenu(void)
{
	char path[PATH_MAX];
	const char *dev;
	lua_State *L;
	int fd;

	if (efi_bootdp != NULL &&
	    efi_file_path(efi_bootdp, "\\boot\\lua\\loader.lua", path,
	    sizeof(path)) == 0 && (fd = open(path, 0)) >= 0) {
		(void)close(fd);
		goto found;
	}

	dev = get_default_device();
	if (dev == NULL || dev[0] == '\0')
		return false;
	if ((size_t)snprintf(path, sizeof(path), "%s:/boot/lua/loader.lua",
	    dev) >= sizeof(path))
		return false;
	if ((fd = open(path, 0)) < 0)
		return false;
	(void)close(fd);

found:
	L = efi_lua_open();
	if (L == NULL)
		return false;

	printf("lua: %s\n", path);

	/*
	 * A script that will not even load -- a syntax error, an unreadable
	 * file -- is no menu, so say false and let the built-in one run: a
	 * machine with a typo in its menu should still offer to boot.  One
	 * that loads and then fails has run, and may have done something, so
	 * it does not get a second menu on top.
	 */
	if (!efi_lua_loadfile(L, path))
		return false;

	lua_pushstring(L, path);
	efi_lua_report(L, lua_pcall(L, 1, 0, 0));

	return true;
}

/*
 * "lua=<path>" in boot.cfg, and what src/bootcfg.c calls when it sees one.
 * Running a script before the menu is how FreeBSD's loader gets its menu,
 * and it is the only way a script can act before anything is booted.
 */
void
lua_runfile(const char *path)
{
	lua_State *L;

	L = efi_lua_open();
	if (L == NULL)
		return;

	efi_lua_dofile(L, path);
}
