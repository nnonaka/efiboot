#!/usr/bin/env python3
"""Read one file out of a UFS2 filesystem image (read-only, no mount needed)."""
import struct, sys

class UFS2:
    def __init__(self, path, fsbase):
        self.f = open(path, 'rb')
        self.base = fsbase
        sb = self.pread(fsbase + 65536, 2048)
        magic, = struct.unpack_from('<i', sb, 1372)
        if magic != 0x19540119:
            raise SystemExit("not a UFS2 superblock at %#x" % (fsbase + 65536))
        g = lambda off, fmt='<i': struct.unpack_from(fmt, sb, off)[0]
        self.iblkno   = g(16)
        self.ncg      = g(44, '<I')
        self.bsize    = g(48)
        self.fsize    = g(52)
        self.frag     = g(56)
        self.fragshift= g(96)
        self.fsbtodb  = g(100)
        self.nindir   = g(116)
        self.inopb    = g(120, '<I')
        self.ipg      = g(184, '<I')
        self.fpg      = g(188)
        for n, v in (('bsize', self.bsize), ('fsize', self.fsize)):
            if v <= 0 or v & (v - 1):
                raise SystemExit("%s = %d is not a power of two" % (n, v))
        if self.frag != self.bsize // self.fsize or 1 << self.fragshift != self.frag:
            raise SystemExit("frag/fragshift inconsistent")
        if self.inopb != self.bsize // 256 or self.nindir != self.bsize // 8:
            raise SystemExit("inopb/nindir inconsistent with bsize")
        print("# UFS2: bsize=%d fsize=%d frag=%d ncg=%d ipg=%d fpg=%d" %
              (self.bsize, self.fsize, self.frag, self.ncg, self.ipg, self.fpg))

    def pread(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def frag_off(self, fb):            # frag number -> byte offset
        return self.base + fb * self.fsize

    def dinode(self, ino):
        cg = ino // self.ipg
        cgimin = self.fpg * cg + self.iblkno
        fb = cgimin + ((ino % self.ipg) // self.inopb << self.fragshift)
        off = self.frag_off(fb) + (ino % self.inopb) * 256
        d = self.pread(off, 256)
        mode, nlink = struct.unpack_from('<Hh', d, 0)
        size, = struct.unpack_from('<Q', d, 16)
        db = struct.unpack_from('<12q', d, 112)
        ib = struct.unpack_from('<3q', d, 208)
        return dict(mode=mode, nlink=nlink, size=size, db=db, ib=ib)

    def indirect(self, fb, level, want, out):
        """Walk an indirect block, appending file blocks until `want` is met."""
        if len(out) >= want or fb == 0:
            return
        blk = self.pread(self.frag_off(fb), self.bsize)
        for i in range(self.nindir):
            if len(out) >= want:
                return
            ptr, = struct.unpack_from('<q', blk, i * 8)
            if level == 1:
                out.append(ptr)
            else:
                self.indirect(ptr, level - 1, want, out)

    def read_file(self, ino):
        di = self.dinode(ino)
        nblk = -(-di['size'] // self.bsize)
        blocks = [b for b in di['db']]
        for lvl in (1, 2, 3):
            if len(blocks) >= nblk:
                break
            self.indirect(di['ib'][lvl - 1], lvl, nblk, blocks)
        data = bytearray()
        for b in blocks[:nblk]:
            left = di['size'] - len(data)
            n = min(self.bsize, left)
            data += (bytes(n) if b == 0 else self.pread(self.frag_off(b), n))
        return bytes(data[:di['size']]), di

    def lookup(self, dirino, name):
        data, di = self.read_file(dirino)
        if not di['mode'] & 0x4000:
            raise SystemExit("inode %d is not a directory" % dirino)
        p = 0
        while p < len(data):
            ino, reclen, dtype, namlen = struct.unpack_from('<IHBB', data, p)
            if reclen == 0:
                break
            if ino and data[p + 8:p + 8 + namlen].decode() == name:
                return ino
            p += reclen
        raise SystemExit("%r not found in inode %d" % (name, dirino))

    def path(self, p):
        ino = 2
        for comp in p.strip('/').split('/'):
            ino = self.lookup(ino, comp)
        return ino

if __name__ == '__main__':
    img, fsbase, path, out = sys.argv[1], int(sys.argv[2], 0), sys.argv[3], sys.argv[4]
    fs = UFS2(img, fsbase)
    ino = fs.path(path)
    data, di = fs.read_file(ino)
    open(out, 'wb').write(data)
    print("# %s: inode %d, mode %#o, %d bytes -> %s" % (path, ino, di['mode'], len(data), out))
