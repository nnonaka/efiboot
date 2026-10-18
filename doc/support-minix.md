# Booting MINIX with efiboot

MINIX comes from the same tree this bootloader does (netminix), and there are
two ways in, for two kinds of kernel.

See [README.md](../README.md) for the build and its options.

## x86: multiboot2 kernels

`EFIBOOT_MULTIBOOT2=yes` (the default) builds
`sys/stand/efiboot/exec_multiboot2.c` and adds the `multiboot2` command:

```
multiboot2 [dev:][filename] [<args>]
```

The x86 MINIX kernels are multiboot2 kernels, so this is the path they take.
It builds the multiboot2 information list — `CMDLINE`,
`BOOT_LOADER_NAME`, `BASIC_MEMINFO`, `MMAP`, `BOOTDEV`, `FRAMEBUFFER`,
`ELF_SECTIONS`, `APM`, `VBE`, `SMBIOS`, `ACPI_OLD`/`ACPI_NEW`, `NETWORK`,
`EFI32`/`EFI64` and their image handles, `EFI_MMAP`, `EFI_BS`,
`LOAD_BASE_ADDR`, `MODULE` — and loads boot modules from the `load` command
list, opening names that carry a path or device prefix as given (the MINIX
`mod01_ds...` convention) and bare names from the NetBSD module path. Module
addresses are 32 bits in multiboot2, so modules are always placed below 4GB.

## Devicetree platforms: the `minix` command

`EFIBOOT_MINIX=yes` (off by default, and the build requires
`EFIBOOT_FDT=yes` with it) builds `sys/stand/efiboot/exec_minix.c` and adds:

```
minix [dev:][filename] [<args>]
```

That is for MINIX kernels which are *not* multiboot2 ones: a non-relocatable
ELF image that runs in a direct map of physical memory, loaded at exactly its
link addresses and entered the way a NetBSD kernel is on such a platform —
MMU and caches off, devicetree pointer in `x0`. The tree is the firmware's,
or the one named with `dtb`, or the synthetic `netbsd,generic-acpi` tree
`efi_fdt_create_acpifdt()` builds when the firmware describes the machine
with ACPI instead.

That is an aarch64/arm path, and this packaging has no such target yet (see
Known limits in [README.md](../README.md)), so on bootx64 or bootia32 the
file compiles and links but the machine it is for cannot be built here.

## Verified

* `EFIBOOT_FDT=yes EFIBOOT_MINIX=yes` builds clean on both targets, as does
  `EFIBOOT_ACPI=no EFIBOOT_MULTIBOOT2=no`.
* The kernel used in every ESP, block device and TFTP boot test in this tree
  *is* a MINIX kernel — 324 KB, from the netminix tree — but it is loaded
  through the native `boot` path rather than the `multiboot2` command, so
  what those tests cover is `loadfile()` and the ELF handoff, not the
  multiboot2 information list. See [support-netbsd.md](support-netbsd.md).
* The `multiboot2` and `minix` commands themselves were not exercised here:
  no MINIX userland was booted. Both files are vendored unmodified, so they
  are as good as netminix's, no better.
