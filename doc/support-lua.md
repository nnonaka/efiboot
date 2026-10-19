# A Lua interpreter at the boot prompt

FreeBSD's loader has one, and `/boot/lua/loader.lua` is what draws its menu.
This build can have one too:

```bash
make EFIBOOT_LUA=yes
```

It is off by default, because it is not free: 188 KB on top of a 346 KB
`bootx64.efi`, which is most of the way to doubling it.

```
> lua
lua 5.4 -- "." to leave
lua> 1+1
2
lua> for i = 1, 3 do print(i, i*i) end
1	1
2	4
3	9
lua> loader.version().rev
1.0 (Mon Oct 19 04:03:14 UTC 2026)
lua> .
>
```

| | |
| --- | --- |
| `lua` | the interpreter, a line at a time. A line that is an expression prints its value, as `lua(1)` does; `.` leaves |
| `lua <file>` | run a script — `lua fs0:\boot\lua\boot.lua`, `lua hd0a:/boot/lua/boot.lua` |
| `lua -e <chunk>` | run one line |
| `lua=<file>` in `boot.cfg` | run a script while `boot.cfg` is being read, before the banner and the menu — the only point at which a script can act before anything is booted |

An error is reported and the prompt comes back; it does not take the loader
down.

## What a script can call

The base and string libraries, and a `loader` table:

| | |
| --- | --- |
| `loader.printf(fmt, ...)` | `string.format`, then to the console |
| `loader.command(s)` | run `s` as if typed at the prompt — `boot`, `ls`, `lspart`, `ps-menu`, anything |
| `loader.partitions()` | what `lspart` lists: a table of `{dev, label, ostype, bootme, bootonce, bootfailed}`, with `ostype` nil when nothing recognisable is on it |
| `loader.ls(path)` | the names in a directory, as `{name, type}` |
| `loader.bootdev()` | the device a kernel is expected on |
| `loader.version()` | `{name, rev, kernrev}` |
| `loader.getkey(seconds)` | one keystroke, `""` on timeout |
| `loader.delay(seconds)` | wait |

So a script can do what this loader can do:

```lua
-- boot the first FreeBSD partition that asked for it, else fall through
for _, p in ipairs(loader.partitions()) do
    if p.ostype == "FreeBSD" and p.bootme then
        loader.printf("booting %s\n", p.dev)
        loader.command("boot " .. p.dev .. ":/boot/kernel/kernel")
    end
end
```

There is no `loader.getenv()`. FreeBSD's loader has an environment, and its
Lua exists largely to set it; upstream efiboot has none, so variables live
in `boot.cfg` and in the commands this tree adds, which `loader.command()`
reaches.

There is no `io`, no `os`, no `math` and no `coroutine` either — FreeBSD
leaves those out of its loader as well, and each is weight in an `.efi`.
`math` would have little to say here in any case, for the reason below.

A script is a convenience, not a security boundary: everything `lua` can do
can already be typed at the prompt.

## How Lua builds here at all

Lua wants a C library and floating point; a standalone bootloader has
neither. Both problems are FreeBSD's to have solved, and this build uses
their answers unmodified.

**No floating point.**
`freebsd/stand/liblua/luaconf.local.h` sets `LUA_FLOAT_TYPE` to
`LUA_FLOAT_INT64`, making `lua_Number` an `int64_t` and pointing the few
operations that need real maths (`^`, `//`, `%`, `frexp`) at `lstd_*` in
`lstd.c`. Lua's own `luaconf.h` ends with `#include <luaconf.local.h>`,
which is FreeBSD's one change to upstream Lua, and is what lets that
configuration be applied without patching Lua in this tree.

The visible consequence: numbers are integers.

```
lua> 7 // 2, 7 % 2, 2^10
3	1	1024
lua> 1/2
0
```

**No C library.** `src/include/lua` has the shim headers — `<string.h>`,
`<stdlib.h>`, `<stdio.h>`, `<ctype.h>`, `<setjmp.h>`, `<limits.h>`,
`<assert.h>`, `<errno.h>`, `<signal.h>`, `<time.h>`, `<fcntl.h>`,
`<verify_file.h>` — each declaring only what libsa and libkern really have,
with the gaps filled in:

* `setjmp`/`longjmp` are gnu-efi's, from `lib/<arch>/setjmp.S`, which is
  already in `libgnuefi.a`. Lua's error handling is the only thing in this
  tree that unwinds;
* `malloc`, `free` and `realloc` are in `src/lua_efiboot.c`. libsa
  allocates with `alloc()`/`dealloc()`, and `dealloc()` wants the size back,
  so the wrappers keep it in a header ahead of the block. Lua's own
  allocator does not need them — `lua_Alloc` is handed the old size on every
  call — but `lauxlib.c` and `lstd.c` call them directly;
* `ctype` is a dozen inline functions. ASCII is all a boot prompt sees;
* `time()` is `getsecs()`, seconds since the loader started, which is what
  `lstate.c` seeds its string hash with;
* `verify_file()` returns "unverified, carry on", which is what FreeBSD's
  own build does without `LOADER_VERIEXEC`. Nothing here verifies a kernel
  either. It is the hook if that ever changes.

These are on the include path for the Lua objects alone, so nothing else in
the build can pick up a `<string.h>` by accident.

One flag is worth knowing about: `-D_NETBSD_SOURCE`. Lua's `lprefix.h`
defines `_XOPEN_SOURCE`, which is exactly what stops NetBSD's
`<sys/types.h>` from declaring `u_long`, which libsa's own header needs.

## What is vendored, and what is left out

| | |
| --- | --- |
| `lua/` | Lua 5.4.8, as FreeBSD carries it in `contrib/lua` |
| `freebsd/stand/liblua/` | the standalone glue: `luaconf.local.h`, `lstd.c`, and the `float.h`/`math.h`/`locale.h` stand-ins |
| `src/lua_efiboot.c` | the `lua` command, the `loader` table, the allocator |
| `src/include/lua/` | the shim headers |

`make update-lua` re-vendors both from a FreeBSD source tree
(`tools/update-lua.sh`), as `make update-freebsd-zfs` does for the ZFS
reader. Neither vendored tree is modified here.

Left out of the build, as FreeBSD leaves them out: `lcorolib`, `ldblib`,
`lmathlib`, `loslib`, `ltablib`, `liolib`, `lutf8lib`. Also
`freebsd/stand/liblua/lerrno.c`, which is the errno table for Lua's `io`
library and names values that exist only on FreeBSD (`EDOOFUS`,
`ENOTCAPABLE`, `ERESTART`); it is vendored so a diff against FreeBSD shows
the whole of `liblua`, but `mk/sources.mk` does not build it. FreeBSD's own
bindings — `lutils.c`, `lpager.c`, `gfx_utils.c` — are not vendored at all,
since they speak to FreeBSD's loader rather than to this one;
`src/lua_efiboot.c` is this tree's equivalent.

## Paths

The firmware's own file system wants backslashes, because the path goes
straight to the firmware:

```
lua fs0:\boot\lua\boot.lua	the ESP
lua hd0a:/boot/lua/boot.lua	a file system this loader reads itself
```

A script is read in chunks rather than sized first: `fs0:` has no `stat`,
so there is no size to ask for.

## Verified

Under OVMF, with `EFIBOOT_LUA=yes`:

* `lua -e 'print(1+1, ("x"):rep(3))'` → `2  xxx`;
* the interpreter: expressions print their value, statements run, an error
  (`nosuch()`) is reported as `lua: stdin:1: attempt to call a nil value
  (global 'nosuch')` and the prompt comes back, `.` leaves, and `help` still
  works afterwards;
* a script from the ESP printing `loader.version()`, `loader.bootdev()` and
  `loader.partitions()` against a four-partition GPT disk, listing each
  device, its ostype and its `bootme` — the same four lines `lspart` gives;
* integer arithmetic through the int64 number type: `7 // 2 = 3`,
  `7 % 2 = 1`, `2^10 = 1024`;
* `lua=fs0:\boot\lua\auto.lua` in `boot.cfg`, which ran before the banner
  and saw the disks, including the partition with `bootonce` set;
* `EFIBOOT_LUA=no` (the default) builds a byte-identical `.efi` to the one
  from before Lua existed in this tree — the wiring is all behind
  `#ifdef EFIBOOT_LUA`. Checked by stashing the six wiring changes,
  building, restoring them and building again into the same directory, with
  `SOURCE_DATE_EPOCH` fixed so that `vers.c` does not differ by the second.
