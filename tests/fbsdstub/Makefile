#	A FreeBSD-like kernel for checking efiboot's FreeBSD handoff.
#
#	It is entered the way sys/amd64/amd64/locore.S is, walks the module
#	metadata the loader built, prints it to COM1 and halts.  See
#	../../README.md.
#
#	make			build kernel.stub (OS/ABI = FreeBSD)
#	make note-only		... with OS/ABI left alone, so only the
#				    FreeBSD ELF note identifies it

CC	?= gcc
LD	?= ld
CFLAGS	= -ffreestanding -fno-pic -fno-stack-protector -mno-red-zone \
	  -mcmodel=kernel -O1 -Wall -Wextra -g
LDFLAGS	= -nostdlib -T fbsdstub.ldscript -z noexecstack

all: kernel.stub

kernel.stub: start.o stub.o fbsdstub.ldscript
	$(LD) $(LDFLAGS) -o $@ start.o stub.o
	@# OS/ABI = ELFOSABI_FREEBSD (9); host binutils has no *-freebsd target
	printf '\011' | dd of=$@ bs=1 seek=7 count=1 conv=notrunc status=none
	@echo "  ==> $@ (OS/ABI FreeBSD + FreeBSD note)"

note-only: start.o stub.o fbsdstub.ldscript
	$(LD) $(LDFLAGS) -o kernel.stub start.o stub.o
	@echo "  ==> kernel.stub (FreeBSD note only)"

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.S
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f *.o kernel.stub

.PHONY: all note-only clean
