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
| `lua=<file>` in `efiboot.cfg` | run a script while the configuration is being read, before the banner and the menu — the only point at which a script can act before anything is booted |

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
| `loader.bootcommand(dev)` | what `ps-menu` would boot there, as a string, or nil |
| `loader.boot(dev)` | boot it as `ps-menu` would: modules, multiboot2, GPT write-back. Does not return unless it failed |
| `loader.clear()` | clear the screen (the firmware's own, not escape sequences) |
| `loader.dofile(path)` | run another script and return its value — what `menu.lua` is loaded with |
| `loader.readfile(path)` | a whole file as a string, or nil — what `config.lua` reads `loader.conf` with, there being no `io` |
| `loader.bootenvs()` | with `EFIBOOT_ZFS`, the ZFS boot environments: `{pool, name, bootfs, bootonce}` |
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
Reading a file is the one thing `io` was wanted for, and that is
`loader.readfile()`.

A script is a convenience, not a security boundary: everything `lua` can do
can already be typed at the prompt.

## A menu, the way FreeBSD's loader.lua is one

FreeBSD's loader starts at `/boot/lua/loader.lua`, which pulls in
`menu.lua` and draws the menu everyone recognises. The same shape is here,
in [boot/lua/](../boot/lua):

| | |
| --- | --- |
| `boot/lua/loader.lua` | the entry point: find `menu.lua` beside it, run the menu |
| `boot/lua/menu.lua` | the entries, the drawing, the countdown, the booting |
| `boot/lua/bootenv.lua` | the boot-environment submenu, with `EFIBOOT_ZFS` |
| `boot/lua/config.lua` | `/boot/loader.conf`, read in Lua |

```
   NetBSD/amd64 EFI Boot (x64)
   Revision 1.0 (Mon Oct 19 04:19:21 UTC 2026)

      1. hd1a   "L-plain"        Linux
      2. hd1b   "L-bootme"       Linux    bootme
   -> 3. hd1c   "L-once"         Linux    bootme bootonce
      4. hd1d   "L-failed"       Linux    bootfailed

   hd1c:/vmlinuz

   1-4 to choose, RETURN to boot, any other key for the prompt   10s
```

`make esp EFIBOOT_LUA=yes ESP=/mnt/esp` installs both scripts into
`/boot/lua` beside the loader. The loader then runs `loader.lua` **in place
of the built-in `ps-menu`**, at exactly the point `ps-menu` would have run —
when there is no menu to show and `show-ps-menu` is on. It looks in two
places, in this order:

| | |
| --- | --- |
| 1 | `\boot\lua\loader.lua` on the file system this `.efi` came from |
| 2 | `<default device>:/boot/lua/loader.lua` |

and without a script there, nothing changes: the built-in menu runs as it
always did. A script that will not load — a typo, an unreadable file —
reports the error and **falls back to the built-in menu**, so a machine with
a broken menu still offers to boot. One that loads and then fails has
already run, and does not get a second menu on top of it.

The menu can also be run by hand (`lua fs0:\boot\lua\loader.lua`) or from
`efiboot.cfg` (`lua=fs0:\boot\lua\loader.lua`), which is how to have it
even when a `boot.cfg` with `menu=` entries exists.

### The boot-environment submenu

With `EFIBOOT_ZFS`, the menu has what FreeBSD's has: a submenu of the boot
environments, reached with `B`.

```
   NetBSD/amd64 EFI Boot (x64)
   Revision 1.7 (Mon Oct 19 10:57:25 UTC 2026)

   -> 1. zfs    zroot/ROOT/default FreeBSD  bootfs

   bootenv zroot/ROOT/default

   B. boot environments (1)

   1-1 to choose, RETURN to boot, any other key for the prompt   10s
```

```
   Boot environments

   ->1. zroot/ROOT/default                       bootfs

   1-1 to boot one, RETURN to go back
```

A pool is not a partition this loader can probe, so it is not in
`loader.partitions()`; the main menu's entry is the environment the pool
would boot — a `bootonce` if it has one, else its `bootfs` — which is the
same entry the built-in `ps-menu` makes in C. `B` opens the rest, in pages
of nine, with `n` and `p` to turn them when there is more than one page.

Booting from either goes through the `bootenv` command, so a `bootonce` is
taken exactly as it would be at the prompt
([support-freebsd.md](support-freebsd.md#bootonce-means-once)).
[boot/lua/bootenv.lua](../boot/lua/bootenv.lua) is the submenu, loaded by
`menu.lua` only when it is asked for — the entries come from
`loader.bootenvs()`.

### loader.conf, read in Lua

FreeBSD's loader keeps everything in `/boot/loader.conf`: the kernel to
boot, the modules to preload, the menu's timeout. `stand/lua/config.lua`
parses it, and [boot/lua/config.lua](../boot/lua/config.lua) parses it the
same way here — the same syntax, the same files, in the same order.

```
   NetBSD/amd64 EFI Boot (x64)
   Revision 1.8 (Mon Oct 19 11:31:27 UTC 2026)

   -> 1. zfs    zroot/ROOT/default FreeBSD  bootfs

   bootenv zroot/ROOT/default
   kernel:  kernel
   modules: hostuuid entropy_cache zfs

   B. boot environments (1)

   1-1 to choose, RETURN to boot, any other key for the prompt   10s
```

What it reads, on the device the default entry would boot from — `zfs:` for
a pool, `hd1a:` for a partition — because `loader.conf` belongs to the
system being booted, not to the loader:

| | |
| --- | --- |
| 1 | `/boot/defaults/loader.conf`, the installed defaults |
| 2 | everything its `loader_conf_files` names, in order |
| 3 | `/boot/loader.conf` and `/boot/loader.conf.local`, for installations with no defaults file |

A file named twice is read once. On a FreeBSD installation step 1 is what
sets `loader_conf_files` in the first place, which is how `loader.conf.local`
and the files a package drops in are found.

The syntax is theirs: `name="value"`, `name=value`, `name+=value` to append,
`#` to end of line a comment.

What the menu does with it:

| | |
| --- | --- |
| `autoboot_delay` | the countdown. `"NO"` waits for a key, with no countdown shown, as theirs does |
| `kernel`, `kernels` | shown on the `kernel:` line |
| `<module>_load="YES"` | shown on the `modules:` line |

and the rest stays in `config.vars` for a script to read. Those are kernel
tunables, and they reach the kernel through the C side, which reads the same
file when a FreeBSD kernel is booted and turns it into the kernel
environment ([support-freebsd.md](support-freebsd.md)). **Lua shows what
`loader.conf` says; C acts on it.** The two read the file separately and
neither depends on the other, so a build without Lua loads exactly the same
modules.

```lua
-- what would be preloaded, from a script of your own
local config = loader.dofile("/boot/lua/config.lua")

config.load(loader.bootdev())
for _, m in ipairs(config.modules) do
    loader.printf("%s\n", m)
end
loader.printf("delay %s\n", tostring(config.delay()))
```

### What the menu is made of

It is deliberately small, and all of it is in Lua:

* the entries are `loader.partitions()`, which is what `lspart` lists;
* what each one boots is `loader.bootcommand(dev)` — the same answer
  `ps-menu` uses, because it comes from the same function in
  [src/psmenu.c](../src/psmenu.c). There is one place that knows a FreeBSD
  partition boots `/boot/kernel/kernel`, and it is not a Lua script;
* the default entry is chosen in Lua, by `gptboot`'s rule again: `bootme`
  and `bootonce` first, failing that `bootme`, failing that the first. The
  built-in menu does the same in C, and both show it the same way, with
  `->`;
* booting is `loader.boot(dev)`, which goes through `ps-menu`'s own path, so
  modules are loaded for MINIX and the GPT write-back happens exactly as it
  would have;
* `loader.conf` is read in Lua, by `config.lua`, and only to show what it
  says — nothing the menu displays from it changes what is loaded.

So the script decides what the menu looks like and what it offers; the
loader keeps the knowledge of how a system is booted. Rewriting
`menu.lua` changes the first without touching the second.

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
| `boot/lua/` | the menu scripts, this tree's own |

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
* `lua=fs0:\boot\lua\auto.lua` in the configuration, which ran before the banner
  and saw the disks, including the partition with `bootonce` set;
* the menu: installed with `make esp`, it ran by itself at the point
  `ps-menu` would have, drew the four partitions of a test disk with `->` on
  the one with `bootme bootonce`, counted down and booted it — including
  `bootonce, clearing bootme` and, when that kernel failed, `marking it
  bootfailed`. Pressing `2` booted `hd1b` instead; pressing a key that is
  not a choice returned to the loader's own countdown; a `loader.lua` with a
  syntax error in it reported the error and the built-in menu ran instead;
* a script is handed its own path, so `menu.lua` is found beside it whether
  that is `fs0:\boot\lua\` or `hd0a:/boot/lua/`;
* `EFIBOOT_LUA=no` (the default) builds a byte-identical `.efi` to the one
  from before Lua existed in this tree — the wiring is all behind
  `#ifdef EFIBOOT_LUA`. Checked by stashing the six wiring changes,
  building, restoring them and building again into the same directory, with
  `SOURCE_DATE_EPOCH` fixed so that `vers.c` does not differ by the second.
