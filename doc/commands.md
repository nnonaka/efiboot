# Commands and configuration

What this packaging adds to upstream's prompt, where `boot.cfg` is looked
for, and the one thing here that writes to a disk. Each system's own
document has the detail behind these.

## Where boot.cfg comes from

Upstream works out one path and parses that: the root of the file system this
`.efi` was loaded from (`fs0:boot.cfg`), or `<default device>:boot.cfg` when
the firmware will not say which file system that was — a CD, a PXE boot, or
firmware that answers nothing useful. [src/bootcfg.c](../src/bootcfg.c) keeps
that and looks in two more places, taking the first file that opens:

| | where | why |
| --- | --- | --- |
| 1 | next to the loader, e.g. `fs0:\EFI\BOOT\boot.cfg` | where an ESP carrying several loaders wants its configuration |
| 2 | the root of that file system, `fs0:boot.cfg` | what upstream looks at |
| 3 | `<default device>:boot.cfg` | the device the kernel is expected on — the first FFS, ISO9660 or RAID partition of the disk this `.efi` came from, which is where an ordinary installation keeps it, next to the kernel |

(1) is skipped when upstream's own fallback was taken, so a CD or PXE boot
behaves exactly as before — the `fs<N>:` mapping is the one thing (1) relies
on and the one thing that is unreliable there. Only one file is ever parsed;
a second would bring a second set of menu entries and its own timeout. When
the file came from somewhere other than upstream's path, the loader says so:

```
boot: config hd0a:boot.cfg
```

`version` still prints upstream's computed path as `Config path`, which is
the candidate, not necessarily the file that was read.

When there is no menu to show — no `boot.cfg` in any of them, or one with no
`menu=` entries — `ps-menu` runs instead of counting down to `netbsd` on a
device that may not have one. See below.

Besides upstream's keys, `boot.cfg` here understands `show-ps-menu={on|off}`
and `gpt-writeback={on|off}`.

## Commands this build adds

Four of its own, plus more in upstream's `version`. `boot.c`'s command table
is a vendored array that cannot be extended from outside, so
[src/prompt.c](../src/prompt.c) is a copy of the vendored prompt with a second
table consulted first; `doc/support-netbsd.md` has the detail. An entry there
with a name upstream also has shadows it, which is how `version` is extended
rather than replaced.

| | what it does |
| --- | --- |
| `lspart` | the partitions this loader can boot from, one line each: device name, label, partition type, what was found installed there, and the GPT boot attributes (`bootme`, `bootonce`, `bootfailed` — the bits FreeBSD's `gptboot` selects on; see [support-freebsd.md](support-freebsd.md#the-boot-attributes-as-gptboot-reads-them)). The device column is what `boot` takes, so a line is something that can be typed. ESPs are left out. |
| `ps-menu [seconds]` | the same partitions as a numbered menu, less the ones nothing here can boot. `RETURN` or the timeout (default 10 s) takes the entry marked `->` — chosen by the GPT boot attributes, by `gptboot`'s rule — a digit takes that one, any other key returns to the prompt. With exactly one candidate there is nothing to choose, so it is booted without a list. |
| `show-ps-menu [{on\|off}]` | whether `ps-menu` runs by itself when there is no menu to show. Default `on`; `off` restores upstream's countdown through `netbsd`, `netbsd.gz`, `onetbsd` and the rest. With no argument it says which it is. Also a `boot.cfg` key. |
| `gpt-writeback [{on\|off}]` | whether booting a `bootonce` partition writes the GPT back the way `gptboot` does. Default `on`; `off` leaves every disk untouched. The only thing here that writes to a disk — see [the write-back](support-freebsd.md#the-write-back-which-is-what-makes-bootonce-mean-once). Also a `boot.cfg` key. |
| `version` (and `ver`) | upstream's output, then what this binary was built from and with — see below. |
| `lua [-e <chunk>\|<file>]` | a Lua interpreter, built only with `EFIBOOT_LUA=yes`. `lua=<file>` in `boot.cfg` runs a script before the banner. [support-lua.md](support-lua.md) has the API. |

What the six added lines of `version` say ([src/buildinfo.c](../src/buildinfo.c)):

```
Base            : NetBSD efiboot 2.16
Options         : acpi multiboot2 freebsd linux zfs, timeout 5
File systems    : ffsv1 ffsv2 msdos cd9660 ext2 minixfs3 zfs
Compiler        : gcc 13.3.0
show-ps-menu    : on
gpt-writeback   : on
```

`Base` is upstream's own version number, read out of the vendored
`sys/stand/efiboot/version` at build time, which this tree's `Revision 1.0`
would otherwise hide. `Options` is the `EFIBOOT_*` knobs that are compiled in
(`none` when none of them are) with the built-in boot timeout; since every
one of them is a compile-time choice, two `bootx64.efi` files can differ in
which systems they boot with nothing else to tell them apart. `File systems`
mirrors `file_system[]` in [src/conf.c](../src/conf.c) — `struct fs_ops` has no
name in it, so that list cannot be read off at run time and a file system
added there has to be added to `src/buildinfo.c` too. The last two lines are
the odd ones out, state rather than build facts, printed under the names
that change them: whether the disks get offered as a menu when there is none
to show, and whether this loader will write to a disk. `boot.cfg` or the
prompt may have turned either off since it started.

The automatic run is silent when there is nothing to offer, so a netboot or a
machine with nothing recognisable on its disks behaves exactly as before, and
it returns if the menu is escaped, so the usual auto-boot still follows. What
each entry boots, and the arguments it cannot know — Linux normally wants a
`root=`, MINIX a `rootdevname=` — are in
[ps-menu](support-netbsd.md#ps-menu).

## The one thing here that writes to a disk

`ps-menu` takes its default from the GPT boot attributes by FreeBSD
`gptboot`'s rule, and, like `gptboot`, it writes them back — which is the
only disk write anywhere in this tree. Without the write-back, `bootonce`
would mean "boot this until someone clears it":

| | when | what it writes |
| --- | --- | --- |
| 1 | about to boot an entry that has `bootonce` | clears its `bootme`, so a boot that never comes back leaves `bootonce` standing alone |
| 2 | a boot is starting | a partition with `bootonce` and neither `bootme` nor `bootfailed` was tried and did not come back: clear `bootonce`, set `bootfailed` |
| 3 | the kernel could not be loaded | `bootfailed` set, `bootonce` cleared, there and then |

After a boot that came up, exactly one partition has `bootonce` and not
`bootme` — which is how FreeBSD's `/etc/rc.d/gptboot` knows which one it was
booted from. A disk with none of these bits set, which is every ordinary
installation, is never written to at all.

```
> gpt-writeback off		# or gpt-writeback=off in boot.cfg
> gpt-writeback
gpt-writeback is off
```

turns it off: the attributes are still read and shown, nothing is written,
and `bootonce` keeps its old meaning.

[src/gptwrite.c](../src/gptwrite.c) is deliberately narrow about it — only the
two blocks that have to change, in both GPTs; the table verified the way
`gptboot` verifies it (signature, revision, `hdr_lba_self`, entry size, both
CRCs) and left alone if it does not already check out, as is a read-only or
absent medium; the entry found by its own GUID rather than by index, with
its type GUID checked too. [The write-back](support-freebsd.md#the-write-back-which-is-what-makes-bootonce-mean-once)
has the rest, including what happens if a write fails half way.
