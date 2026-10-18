# Booting Linux with efiboot

An x86-64 `bzImage` and an initrd, through the 64-bit boot protocol.
`EFIBOOT_LINUX` is bootx64 only — the build refuses `yes` on bootia32 — and
[README.md](../README.md) has the build itself.

## Booting Linux

With `EFIBOOT_LINUX=yes` (the default for bootx64) a Linux/x86-64 `bzImage`
boots with the ordinary `boot` command, like everything else. The initrd is
named with an `initrd=` argument, which is consumed by the loader and taken
out of the command line the kernel sees; the rest is passed through:

```
boot fs0:vmlinuz-virt root=/dev/vda2 console=ttyS0 initrd=fs0:initramfs-virt
boot net0:vmlinuz initrd=net0:initrd.img        # any path this loader can open
```

A file is recognised as a Linux kernel by `"HdrS"` at offset `0x202`
([src/exec_hook.c](../src/exec_hook.c) probes FreeBSD first, then Linux, then
falls through to efiboot's own loader), so no new syntax and no new command:
`boot.cfg` entries, the menu and the countdown work as they do for a NetBSD
kernel.

[src/exec_linux.c](../src/exec_linux.c) implements the 64-bit boot protocol the
way a BIOS-era loader does, with the EFI fields filled in — the kernel's own
EFI stub is not involved, and neither is the EFI handover protocol. It was
written against Limine's implementation (`common/protos/linux_x86.c` and
`common/protos/linux_64.asm_uefi_x86_64`, Copyright (C) 2019-2026 Mintsuki
and contributors, BSD-2-Clause) and against
`Documentation/arch/x86/boot.rst`:

* the setup header at `0x1f1` is read and checked (`version >= 2.12`,
  `XLF_KERNEL_64`, `LOADED_HIGH`), then the protected mode image that follows
  the `setup_sects` real mode part is read into an `init_size` allocation
  below 4GiB, aligned to `kernel_alignment`. A kernel with
  `relocatable_kernel == 0` is loaded at `pref_address` instead, or the load
  fails;
* the zero page (`struct boot_params`, 4KiB) gets that setup header back with
  `type_of_loader = 0xff`, `QUIET` cleared, `vid_mode = 0xffff` and
  `code32_start` pointing at the image, plus the command line, the ACPI RSDP
  address, `screen_info` from the Graphics Output Protocol
  (`VIDEO_TYPE_EFI`, the mode's real pixel masks), and the initrd in
  `ramdisk_image`/`ramdisk_size` — 32-bit fields, so the initrd goes below
  4GiB and below `initrd_addr_max`;
* the field offsets inside the zero page are pinned with `__CTASSERT`, since
  this is a structure shared with the kernel by offset, not by header;
* after `ExitBootServices()`, `efi_info` is filled in with the `"EL64"`
  signature, the system table and the memory map that the call was made
  with, and the e820 table is derived from that same map (EFI types mapped to
  `E820_RAM`/`RESERVED`/`ACPI`/`NVS`/`UNUSABLE`/`PMEM`, adjacent entries of
  the same type merged);
* [src/linux_tramp.S](../src/linux_tramp.S) loads a flat GDT (the protocol
  requires the loader's own, since the firmware's is about to be unmapped),
  reloads `%cs` with a far return, sets the data segments, and jumps to
  `load address + 0x200` with `%rsi` pointing at the zero page.

Note that libsa inflates gzipped files as it reads them
(`sys/lib/libsa/cread.c`), so a gzip initramfs arrives here already
decompressed and the kernel is handed the plain cpio archive — which it
accepts. An initramfs compressed some other way (zstd, xz) is passed through
untouched for the kernel to unpack.

Not implemented: the 32-bit entry point (a kernel without `XLF_KERNEL_64` is
refused rather than booted the old way), loading above 4GiB, the EFI handover
protocol, `setup_data` — including the e820 extension, so a memory map with
more than 128 entries is truncated — and TPM measurement. There is no Secure
Boot story here either; this loader is not signed and does not chain to shim.

### Verified

Alpine 3.23's netboot kernel and initramfs (Linux 6.18.52, `virt` flavour) on
the ESP, booted from the menu with `console=ttyS0`:

```
Loading fs0:vmlinuz-virt (boot protocol 2.15)
boot: initrd fs0:initramfs-virt at 0x748a8000 (30158408 bytes)
Starting Linux at 0x79000200 (zero page 0x7e64d000, cmdline "console=ttyS0")
[    0.000000] Linux version 6.18.52-0-virt ... #1-Alpine SMP PREEMPT_DYNAMIC
[    0.000000] BIOS-provided physical RAM map:
[    0.000000] BIOS-e820: [mem 0x0000000000000000-0x000000000009ffff] usable
...
[    0.000000] efi: EFI v2.7 by Ubuntu distribution of EDK II
[    0.000000] efi: SMBIOS=0x7f9b7000 SMBIOS 3.0=0x7f9b5000 ACPI=0x7f77e000 ...
[    0.035410] ACPI: RSDP 0x000000007F77E014 000024 (v02 BOCHS )
[    1.168270] Unpacking initramfs...
[    1.573034] Freeing initrd memory: 29452K
[    1.847965] Run /init as init process
...
Launching initramfs emergency recovery shell.
~ #
```

The kernel takes the e820 map, the EFI memory map and system table, the ACPI
RSDP and the initrd from the zero page — all four show up in its own log —
and reaches an initramfs shell. (It stops there because this is a netboot
image with no `nbd`/`alpine_repo` arguments, not because of the handoff.)


## Reading an ext2 /boot

The kernel does not have to come from the ESP: libsa's ext2 reader is
registered in `file_system[]` ([src/conf.c](../src/conf.c)) and the Linux
filesystem data GPT type is in the partition type table
([src/efiblock.c](../src/efiblock.c)), so an ext2 partition is enumerated and
can be read:

```
> dev
hd1 (120 MB): PciRoot(0)/Pci(0x1F,0x2)/Sata(0x1,0xFFFF,0x0)
  hd1a "boot" (99 MB): Linux Ext2
> boot hd1a:/boot/vmlinuz console=ttyS0 initrd=hd1a:/boot/initrd.img
```

ext4 is refused, not read: nothing in the reader walks an extent tree. A file
system with the `extent` feature — which is every ext4 one — is rejected with
`ENODEV` rather than accepted and misread, and `ext2` without extents is what
works.

Registering that reader meant fixing it first: it had never been reachable
from this bootloader, and it did not survive contact with a file system
`mke2fs` makes today. [src/ext2fs.c](../src/ext2fs.c) is a copy of
`sys/lib/libsa/ext2fs.c` with three fixes, each marked `LOCAL FIX` and
described in its head comment — a 256 byte on-disk inode overflowing the
128 byte copy in `struct file` (which took `f_nishift` with it and divided by
zero on the first indirect block), the group descriptor table being loaded as
if its on-disk entries were the 64 byte ext4 ones, and `EXTENTS` being
accepted by the superblock check.

## Known limits

* x86-64 only, and the kernel needs a 64-bit entry point (boot protocol 2.12
  or newer). What else is left out of the protocol is listed above.
* An ext2 `/boot` can be read; ext4 cannot, because the reader has no extent
  support. [src/ext2fs.c](../src/ext2fs.c) is a copy of a vendored file, so a
  `make sync` that changes `sys/lib/libsa/ext2fs.c` needs its three fixes
  re-applied by hand.
