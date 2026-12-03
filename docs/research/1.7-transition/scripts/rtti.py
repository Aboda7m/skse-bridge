"""MSVC RTTI reader for SkyrimSE.exe (x64, image-relative RTTI). Read-only.

Collects, per class name: CompleteObjectLocators (one per vtable/subobject offset), the vtable that follows each
locator, and the class hierarchy (base classes with their member displacement 'mdisp' inside the object).
"""
import os
OUT = os.environ.get('SKB_OUT', 'evidence')

import struct

B = 0x140000000


class Image:
    def __init__(self, path):
        d = self.d = open(path, 'rb').read()
        e = struct.unpack_from('<I', d, 0x3C)[0]
        n = struct.unpack_from('<H', d, e + 6)[0]
        opt = struct.unpack_from('<H', d, e + 20)[0]
        self.secs = []
        for i in range(n):
            nm, vs, va, rs, ro, _, _, _, _, ch = struct.unpack_from('<8sIIIIIIHHI', d, e + 24 + opt + 40 * i)
            self.secs.append((nm.rstrip(b'\0').decode(), va, max(vs, rs), ro, rs, ch))
        exr, exs = struct.unpack_from('<II', d, e + 24 + 112 + 24)
        po = self.off(exr)
        self.funcs = {}
        for i in range(exs // 12):
            b, en, _ = struct.unpack_from('<III', d, po + 12 * i)
            self.funcs[b] = en
        self.text = [(va, va + sz) for nm, va, sz, ro, rs, ch in self.secs if ch & 0x20000000]

    def off(self, rva):
        for nm, va, sz, ro, rs, ch in self.secs:
            if va <= rva < va + rs:
                return ro + rva - va
        return None

    def is_code(self, rva):
        return any(a <= rva < b for a, b in self.text)

    def sec(self, name):
        return [s for s in self.secs if s[0] == name][0]


def name_at(img, td_rva):
    o = img.off(td_rva)
    if o is None:
        return None
    n = img.d[o + 16:o + 16 + 400].split(b'\0')[0]
    return n.decode(errors='replace') if n.startswith(b'.?A') else None


def read_rtti(img):
    d = img.d
    nm, va, sz, ro, rs, ch = img.sec('.rdata')
    cols = {}  # col rva -> (name, offset, chd rva)
    for o in range(ro, ro + rs - 24, 4):
        if d[o:o + 4] != b'\x01\0\0\0':
            continue
        sig, off, cd, td, chd, selfr = struct.unpack_from('<IIIiii', d, o)
        if selfr != va + o - ro:
            continue
        n = name_at(img, td)
        if n:
            cols[selfr] = (n, off, chd)
    classes = {}
    for colr, (n, off, chd) in cols.items():
        c = classes.setdefault(n, {'vtables': {}, 'bases': None})
        if c['bases'] is None:
            c['bases'] = read_chd(img, chd)
    # vtables: qword == B + col rva, slots follow
    want = {B + c: c for c in cols}
    for o in range(ro, ro + rs - 8, 8):
        v = struct.unpack_from('<Q', d, o)[0]
        if v not in want:
            continue
        colr = want[v]
        n, off, _ = cols[colr]
        slots = []
        p = o + 8
        while p < ro + rs:
            x = struct.unpack_from('<Q', d, p)[0] - B
            if not (0 < x < 0x10000000) or not img.is_code(x):
                break
            if p != o + 8 and struct.unpack_from('<Q', d, p - 8)[0] - B in cols:  # next locator
                break
            slots.append(x)
            p += 8
        vt_rva = va + (o + 8 - ro)
        cur = classes[n]['vtables'].get(off)
        if cur is None or len(slots) > len(cur[1]):
            classes[n]['vtables'][off] = (vt_rva, slots)
    return classes


def read_chd(img, chd):
    o = img.off(chd)
    if o is None:
        return []
    sig, attr, nbase, arr = struct.unpack_from('<IIIi', img.d, o)
    ao = img.off(arr)
    out = []
    for i in range(min(nbase, 512)):
        bcd = struct.unpack_from('<i', img.d, ao + 4 * i)[0]
        bo = img.off(bcd)
        td, ncont, mdisp, pdisp, vdisp, battr = struct.unpack_from('<iIiiiI', img.d, bo)
        out.append((name_at(img, td), mdisp, pdisp, vdisp, ncont))
    return out
