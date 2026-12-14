# v193: builds LANG.PAK, the PAL disc's languages for the NTSC-U port (the user's request 2026-12-11).
#
# The NTSC-U engine already selects language segments: NICO.DAT's root index holds, per file system ("stage",
# "stagetexseg_def"), a segment table whose entries with bit 15 set are language segments (sheetFsLoadSegmentIndex:
# entry (k & 0x7FFF) + language - 1 of the fs's variant table, the language at 0x0118FE10). The NTSC-U disc has one
# version of each (English); the PAL disc (SCES-53326) has the same segments in 5 languages (in its own order:
# uk, fr, sp, ge, it). This pack holds, deduplicated, the PAL versions; the port maps it on the disc right after
# NICO.DAT and, for the language chosen in its menu, rewrites the variant tables the game keeps in RAM (English = the
# NTSC-U entries, untouched). Nothing of the NTSC-U NICO.DAT is changed.
#
# v193e: the PAL segments do not fit the NTSC-U code whole (v193c/d hung): each language's blob is now a hybrid
# (lang_hybrid.py): the NTSC-U segment with its language objects taken from the PAL one, renamed to the NTSC-U names.
#
# LANG.PAK layout (little endian, 2048-byte sectors):
#   sector 0: "CNXLANG1", u32 version (1), u32 languages (5), u32 file systems, u32 base (the pack's first sector,
#             relative to NICO.DAT's start: every entry below is in that unit, as the game's), u64 NTSC-U NICO.DAT bytes,
#             then (at byte 32) per fs: u32 variants, u32 table byte offset (in the pack)
#   tables: per fs, [language][variant] (u32 sector, u32 bytes) -- language 0 is the NTSC-U entry itself
#   data from the next sector on, each blob sector aligned
#
# Usage: python make-lang-pack.py <NTSC-U NICO.DAT> <PAL disc folder with NICO.DAT XAB..XAE> <out LANG.PAK>
import hashlib, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lang_hybrid import hybrid  # noqa: E402

SECTOR = 2048
PAL_ORDER = ['en', 'fr', 'es', 'de', 'it']  # the PAL disc's variant order (end_uk, end_fr, end_sp, end_ge, end_it)


class Reader:
    def __init__(self, parts):
        self.parts = [(p, os.path.getsize(p)) for p in parts]

    def read(self, off, n):
        out = bytearray()
        for p, s in self.parts:
            if off < s:
                with open(p, 'rb') as f:
                    f.seek(off)
                    chunk = f.read(min(n, s - off))
                out += chunk
                n -= len(chunk)
                off = 0
                if n == 0:
                    break
            else:
                off -= s
        return bytes(out)


def parse_root(r, languages):
    """The root index's file systems, as manager_sub_0115B140 reads them (no padding)."""
    d = r.read(0, 0x80000)
    u32 = lambda o: struct.unpack_from('<I', d, o)[0]
    nfs, names = u32(0x10), u32(0x14)
    o = 0x18 + names
    fss = []
    for _ in range(nfs):
        n16 = u32(o); o += 4
        tab = struct.unpack_from('<%dh' % n16, d, o); o += 2 * n16
        nn, nv = u32(o), u32(o + 4); o += 8
        normal = [struct.unpack_from('<II', d, o + 8 * i) for i in range(nn)]; o += 8 * nn
        count = nv * languages
        var = [struct.unpack_from('<II', d, o + 8 * i) for i in range(count)]; o += 8 * count
        flagged = sorted({v & 0x7FFF for v in tab if v < 0})
        fss.append(dict(n16=n16, nn=nn, nv=nv, normal=normal, var=var, flagged=flagged))
    return fss, d[0x18:0x18 + names].split(b'\0')


def object_hashes(r, sector, size):
    h = r.read(sector * SECTOR, 8)
    n = struct.unpack_from('<I', h, 0)[0]
    if n == 0 or n > 20000:
        return set()
    h = r.read(sector * SECTOR, 8 + 16 * n)
    return {struct.unpack_from('<I', h, 8 + 16 * j)[0] for j in range(n)}


def main():
    us_path, pal_dir, out = sys.argv[1:4]
    us = Reader([us_path])
    pal = Reader([os.path.join(pal_dir, n) for n in ['NICO.DAT', 'XAB', 'XAC', 'XAD', 'XAE']])
    us_bytes = os.path.getsize(us_path)
    ufs, unames = parse_root(us, 1)
    pfs, pnames = parse_root(pal, 5)
    print('fs NTSC-U', [n.decode() for n in unames if n], 'PAL', [n.decode() for n in pnames if n])
    assert len(ufs) == len(pfs)
    for i, (u, p) in enumerate(zip(ufs, pfs)):
        print('fs %d: NTSC-U variants %d (flagged %d), PAL variants %d (flagged %d)' % (i, u['nv'], len(u['flagged']), p['nv'], len(p['flagged'])))
        assert u['nv'] == p['nv'], 'variant counts differ'
        assert u['flagged'] == list(range(u['nv'])) and p['flagged'] == list(range(p['nv']))
    base = ((us_bytes + SECTOR - 1) // SECTOR + 15) // 16 * 16  # the pack's first sector after NICO.DAT
    header = 64 + 8 * len(ufs)
    tables_bytes = sum(5 * u['nv'] * 8 for u in ufs)
    data_sector = (header + tables_bytes + SECTOR - 1) // SECTOR
    blobs, order = {}, []  # sha1 -> pack sector (relative to the pack)
    tables = []
    next_sector = data_sector
    weak = []
    for i, (u, p) in enumerate(zip(ufs, pfs)):
        t = [[None] * u['nv'] for _ in range(5)]
        for k in range(u['nv']):
            t[0][k] = u['var'][k]  # English: the NTSC-U segment itself
            us_blob = us.read(u['var'][k][0] * SECTOR, u['var'][k][1])
            for lang in range(1, 5):
                sec, size = p['var'][k * 5 + lang]
                try:
                    blob, st = hybrid(us_blob, pal.read(sec * SECTOR, size), lang)
                    if st['swapped'] == 0:
                        weak.append((i, k, lang))
                    if lang == 2:
                        print('  segment %d: %d of %d language objects swapped, %d added, %+d bytes; kept English %s' % (
                            k, st['swapped'], st['us_language'], st['added'], st['bytes'] - st['us_bytes'], st['kept_english'][:4]))
                except Exception as e:  # noqa: BLE001
                    print('  segment %d language %d: no hybrid (%s): NTSC-U' % (k, lang, e))
                    blob = us_blob
                    weak.append((i, k, lang))
                h = hashlib.sha1(blob).digest()
                if h not in blobs:
                    blobs[h] = next_sector
                    order.append((next_sector, blob))
                    next_sector += (len(blob) + SECTOR - 1) // SECTOR
                t[lang][k] = (base + blobs[h], len(blob))
        tables.append(t)
    print('segments left in NTSC-U English (fs, segment, language):', weak)
    print('pack: %d blobs, %.1f MB, base sector 0x%X' % (len(order), next_sector * SECTOR / 2 ** 20, base))
    with open(out + '.tmp', 'wb') as f:
        head = bytearray(b'CNXLANG1') + struct.pack('<5I', 1, 5, len(ufs), base, us_bytes & 0xFFFFFFFF)
        head += struct.pack('<I', us_bytes >> 32)
        off = header
        for u in ufs:
            head += struct.pack('<II', u['nv'], off)
            off += 5 * u['nv'] * 8
        head += b'\0' * (header - len(head))
        f.write(head)
        for t in tables:
            for lang in range(5):
                for sec, size in t[lang]:
                    f.write(struct.pack('<II', sec, size))
        f.write(b'\0' * (data_sector * SECTOR - f.tell()))
        for at, blob in order:
            assert f.tell() == at * SECTOR
            f.write(blob)
            f.write(b'\0' * ((-len(blob)) % SECTOR))
    os.replace(out + '.tmp', out)
    print('written', out, os.path.getsize(out))


if __name__ == '__main__':
    main()
