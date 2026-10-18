#	A FreeBSD-like kernel for checking efiboot's FreeBSD handoff.
#
#	It is entered the way sys/amd64/amd64/locore.S is, walks the module
#	metadata the loader built, prints it to COM1 and halts.  See
#	../../doc/support-freebsd.md.
#
#	make			build kernel.stub (a pre-13 kernel: no
#				    "kernphys" symbol, so the loader has to
#				    copy it to physical 2MiB),
#				    kernel.stub.reloc (a relocatable one) and
#				    kernel.stub.big (pre-13 with 4MiB of data,
#				    which checks the copy itself)
#	make note-only		... with OS/ABI left alone, so only the
#				    FreeBSD ELF note identifies it

CC	?= gcc
LD	?= ld
CFLAGS	= -ffreestanding -fno-pic -fno-stack-protector -mno-red-zone \
	  -mcmodel=kernel -O1 -Wall -Wextra -g
LDFLAGS	= -nostdlib -T fbsdstub.ldscript -z noexecstack

all: kernel.stub kernel.stub.reloc kernel.stub.big

kernel.stub: start.o stub.o fbsdstub.ldscript
	$(LD) $(LDFLAGS) -o $@ start.o stub.o
	@# OS/ABI = ELFOSABI_FREEBSD (9); host binutils has no *-freebsd target
	printf '\011' | dd of=$@ bs=1 seek=7 count=1 conv=notrunc status=none
	@echo "  ==> $@ (OS/ABI FreeBSD + FreeBSD note, pre-13 layout)"

kernel.stub.reloc: start.o stub-reloc.o fbsdstub.ldscript
	$(LD) $(LDFLAGS) -o $@ start.o stub-reloc.o
	printf '\011' | dd of=$@ bs=1 seek=7 count=1 conv=notrunc status=none
	@echo "  ==> $@ (exports kernphys, so loaded where there is room)"

kernel.stub.big: start.o stub-big.o fbsdstub.ldscript
	$(LD) $(LDFLAGS) -o $@ start.o stub-big.o
	printf '\011' | dd of=$@ bs=1 seek=7 count=1 conv=notrunc status=none
	@echo "  ==> $@ (pre-13, 4MiB of data to copy)"

stub-reloc.o: stub.c
	$(CC) $(CFLAGS) -DSTUB_KERNPHYS -c -o $@ stub.c

stub-big.o: stub.c
	$(CC) $(CFLAGS) -DSTUB_BIG -c -o $@ stub.c

note-only: start.o stub.o fbsdstub.ldscript
	$(LD) $(LDFLAGS) -o kernel.stub start.o stub.o
	@echo "  ==> kernel.stub (FreeBSD note only)"

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.S
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f *.o kernel.stub kernel.stub.reloc kernel.stub.big

.PHONY: all note-only clean
