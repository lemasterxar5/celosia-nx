# v193e: hybrid language segments (the user's request 2026-12-11: the PAL disc's languages in the NTSC-U port).
#
# A PAL language segment cannot replace the NTSC-U one whole (v193c/d hung): its objects carry the language in their
# names (NTSC-U tex_wanda_cap_e_..., SPRMENU_LAYER_US_...; PAL _uk_/_f_/_SP_/..., and the NTSC-U code asks for its
# own names), the PAL texture contexts import the five languages' textures (another layout), and the PAL disc is a
# later revision (other game objects). So a hybrid is built: the NTSC-U segment, where every object whose name has
# the NTSC-U language token is replaced by its PAL counterpart, renamed to the NTSC-U name; PAL objects those import
# that the NTSC-U segment lacks (a language's extra font) are added under their own names.
#
# Segment layout (little endian): u32 n; n records (u32 type, u32 hash, u32 a = 8 + name bytes + module bytes,
# u32 b = data bytes); n objects (u32 name bytes, u32 module bytes, name with its NUL, "xff2" module); then every
# object's data (b bytes) in record order. hash = MakeStrHashValue("SH_<Type>Def<name>"): over the even characters,
# then the odd ones, h = h * 77 + (c - 0x2d). A module keeps its own hash and its imports' hashes precomputed (aligned
# u32), its names as strings: a rename rewrites both (the NTSC-U name is never longer: written in place, NUL padded).
import re
import struct

# The language tokens: a whole '_'-separated part of a name. NTSC-U: e / us / US.
US_TOKENS = {'e', 'us', 'US'}
PAL_TOKENS = [
    {'uk', 'UK'},                     # English (UK)
    {'f', 'fr', 'FR'},                # French
    {'s', 'es', 'sp', 'SP'},          # Spanish
    {'g', 'gr', 'ge', 'GE'},          # German
    {'i', 'it', 'IT'},                # Italian
]


def sotc_hash(s):
    h = 0
    for p in (0, 1):
        for i in range(p, len(s), 2):
            c = s[i] - 256 if s[i] >= 128 else s[i]
            h = (h * 77 + (c - 0x2D)) & 0xFFFFFFFF
    return h


def parse(h):
    n = struct.unpack_from('<I', h, 0)[0]
    recs = [struct.unpack_from('<4I', h, 4 + 16 * j) for j in range(n)]
    o = 4 + 16 * n
    objs = []
    for j in range(n):
        nl, size = struct.unpack_from('<2I', h, o)
        name = h[o + 8:o + 8 + nl].split(b'\0')[0]
        mod = o + 8 + nl
        if h[mod:mod + 4] != b'xff2':
            raise ValueError('object %d at 0x%x: no xff2 module' % (j, o))
        typ, hsh, a, b = recs[j]
        if a != 8 + nl + size:
            raise ValueError('object %d: record size %x != %x' % (j, a, 8 + nl + size))
        objs.append(dict(type=typ, hash=hsh, name=name, module=h[mod:mod + size], data_len=b))
        o = mod + size
    for ob in objs:
        ob['data'] = h[o:o + ob['data_len']]
        o += ob['data_len']
    if o != len(h):
        raise ValueError('segment: %d bytes after the data (of %d)' % (len(h) - o, len(h)))
    return objs


def build(objs):
    out = bytearray(struct.pack('<I', len(objs)))
    for ob in objs:
        nl = len(ob['name']) + 1
        out += struct.pack('<4I', ob['type'], ob['hash'], 8 + nl + len(ob['module']), len(ob['data']))
    for ob in objs:
        out += struct.pack('<2I', len(ob['name']) + 1, len(ob['module'])) + ob['name'] + b'\0' + ob['module']
    for ob in objs:
        out += ob['data']
    return bytes(out)


def pal_data_to_us(d):
    """v193h: a PAL resource block in the NTSC-U layout, or None if it is not one. Both: u32 1, u32 name bytes, name,
    u32 0, u32 0, u32 path bytes, u32 file bytes, path ("nto/<name>.nto"), the embedded "xff" file. The PAL disc adds,
    after the file bytes, u32 pad and that many zero bytes after the path (the embedded file aligned): the NTSC-U loader
    reads that word as the path (v193e/g hung in DecodeSection on the next module)."""
    if len(d) < 32:
        return None
    one, nl = struct.unpack_from('<2I', d, 0)
    if one != 1 or nl == 0 or nl > 256 or 8 + nl + 20 > len(d):
        return None
    name = d[8:8 + nl]
    o = 8 + nl
    z0, z1, pl, size, pad = struct.unpack_from('<5I', d, o)
    o += 20
    if z0 or z1 or pl > 512 or o + pl + pad + size != len(d):
        return None
    path = d[o:o + pl]
    if any(d[o + pl:o + pl + pad]) or d[o + pl + pad:o + pl + pad + 4] != b'xff\0':
        return None
    xff = d[o + pl + pad:]
    return struct.pack('<2I', 1, nl) + name + struct.pack('<4I', 0, 0, pl, size) + path + xff


XFF2_BASE = 0x40010000


def menu_parts(module):
    """v193h: a sprite menu layout (type 0x6a) module's parts: {symbol name: file offset of its 0x80-byte part}, from
    its symbols (xff2 header: +0x24 count, +0x28 table, +0x2c names; section table +0x30, 0x20 each, +0x1c = file
    offset). A SpriteMenuPartsDef_* symbol is a .sdata word holding the part's offset in the parts array's section."""
    u = lambda o: struct.unpack_from('<I', module, o)[0]
    nsym, sym, strt, sect, nsec = u(0x24), u(0x28) - XFF2_BASE, u(0x2c) - XFF2_BASE, u(0x30) - XFF2_BASE, u(0x40)
    secoff = lambda i: u(sect + i * 0x20 + 0x1c)
    syms = []
    for i in range(nsym):
        nm, val, size, inf, oth, shn = struct.unpack_from('<IIIBBH', module, sym + i * 16)
        syms.append((module[strt + nm:module.index(b'\0', strt + nm)], val, size, shn))
    arr = [x for x in syms if x[0].startswith(b'_SpriteMenuPartsDef')]
    if len(arr) != 1 or arr[0][3] >= nsec:
        return {}
    ro = secoff(arr[0][3])
    out = {}
    for name, val, size, shn in syms:
        if name.startswith(b'SpriteMenuPartsDef_') and shn < nsec and size == 4:
            part = ro + u(secoff(shn) + val)
            if ro + arr[0][1] <= part < ro + arr[0][1] + arr[0][2]:
                out[name] = part
    return out


def hide_pal_only_items(us_module, module):
    """v193h: the PAL menus' items the NTSC-U code has no action for (the title's "Bonus Material": choosing it left
    an empty title screen): made static (type 0, no index) and invisible (scale 0), in place. Part: +0x10 type
    (2 item, 0 static, 4 cursor), +0x14 item index, +0x24/+0x28 scale."""
    theirs = menu_parts(module)
    ours = set(menu_parts(us_module))
    hidden = []
    m = bytearray(module)
    for name, part in theirs.items():
        if name in ours or struct.unpack_from('<I', m, part + 0x10)[0] != 2:
            continue
        struct.pack_into('<II', m, part + 0x10, 0, 0xFFFFFFFF)
        struct.pack_into('<ff', m, part + 0x24, 0.0, 0.0)
        hidden.append(name)
    return bytes(m), hidden


def canon(name, tokens):
    parts = name.split(b'_')
    hit = False
    for i, p in enumerate(parts):
        if p.decode('latin-1') in tokens:
            parts[i] = b'{L}'
            hit = True
    return b'_'.join(parts) if hit else None


def own_sh(ob):
    """The module's own SH_ string (the one whose hash is the record's)."""
    for m in re.finditer(rb'SH_[\x21-\x7e]+', ob['module']):
        if sotc_hash(m.group()) == ob['hash']:
            return m.group()
    return None


def rename_in(module, old, new):
    """Every NUL-terminated string of the module holding `old` gets `new` in its place (NUL padded)."""
    assert len(new) <= len(old)
    m = bytearray(module)
    i = m.find(old)
    while i >= 0:
        start = m.rfind(b'\0', 0, i) + 1
        end = m.find(b'\0', i)
        if end < 0:
            break
        s = bytes(m[start:end]).replace(old, new)
        m[start:end] = s + b'\0' * (end - start - len(s))
        i = m.find(old, start + len(s))
    return bytes(m)


def rehash(module, mapping):
    m = bytearray(module)
    for o in range(0, len(m) - 3, 4):
        v = struct.unpack_from('<I', m, o)[0]
        if v in mapping:
            struct.pack_into('<I', m, o, mapping[v])
    return bytes(m)


def hybrid(us_blob, pal_blob, lang, keep=None, no_added=False):
    """keep(us_object, pal_object) -> bool: which swaps to make (experiments); no_added: add no PAL-only object."""
    """The NTSC-U segment with its language objects from the PAL one (lang: 0 uk .. 4 it). Returns (blob, stats)."""
    us = parse(us_blob)
    pal = parse(pal_blob)
    us_by_canon = {}
    for j, ob in enumerate(us):
        c = canon(ob['name'], US_TOKENS)
        if c is not None:
            us_by_canon.setdefault((ob['type'], c), []).append(j)
    pal_names = {ob['name'] for ob in pal}
    us_names = {ob['name'] for ob in us}
    swap = {}  # us index -> pal object
    renames = []  # (old name, new name)
    for ob in pal:
        c = canon(ob['name'], PAL_TOKENS[lang])
        if c is None or ob['name'] in us_names:
            continue
        cands = us_by_canon.get((ob['type'], c), [])
        if len(cands) == 1 and cands[0] not in swap and (keep is None or keep(us[cands[0]], ob)):
            swap[cands[0]] = ob
            renames.append((ob['name'], us[cands[0]]['name']))
    # PAL objects the swapped ones import (by hash) that the NTSC-U segment has not: added as they are.
    pal_by_hash = {ob['hash']: ob for ob in pal}
    us_hashes = {ob['hash'] for ob in us}
    swapped_hashes = {ob['hash'] for ob in swap.values()}
    added, queue = [], ([] if no_added else list(swap.values()))
    seen = set(swapped_hashes)
    while queue:
        ob = queue.pop()
        for o in range(0, len(ob['module']) - 3, 4):
            v = struct.unpack_from('<I', ob['module'], o)[0]
            if v in pal_by_hash and v not in seen and v not in us_hashes:
                seen.add(v)
                dep = pal_by_hash[v]
                added.append(dep)
                queue.append(dep)
    # The renames: strings and hashes, in every PAL module taken.
    hash_map = {}
    renames.sort(key=lambda r: -len(r[0]))
    taken = list(swap.values()) + added
    for ob in swap.values():
        old_sh = own_sh(ob)
        if old_sh is None:
            raise ValueError('no own SH_ string in ' + ob['name'].decode('latin-1'))
    for old, new in renames:
        ob = next(o for o in taken if o['name'] == old)
        old_sh = own_sh(ob)
        new_sh = old_sh.replace(old, new)
        hash_map[sotc_hash(old_sh)] = sotc_hash(new_sh)
    # v193f: the names also appear without their first part (wanda_cap_e_alert_common1.nto beside
    # tex_wanda_cap_e_alert_common1) and in the data's own header (a texture's data starts with its name): every form
    # renamed, in the modules and the data.
    forms = []
    for old, new in renames:
        forms.append((old, new))
        po, pn = old.split(b'_'), new.split(b'_')
        if len(po) == len(pn) and len(po) > 2 and po[0] == pn[0]:
            forms.append((b'_'.join(po[1:]), b'_'.join(pn[1:])))
    seen_forms, uniq = set(), []
    for f in sorted(forms, key=lambda r: -len(r[0])):
        if f[0] not in seen_forms and f[0] != f[1]:
            seen_forms.add(f[0])
            uniq.append(f)
    fixed = {}
    converted = []
    for ob in taken:
        mod, data = ob['module'], ob['data']
        if data:
            conv = pal_data_to_us(data)
            if conv is not None:
                data = conv
                converted.append(ob['name'])
            elif ob['type'] == 1:
                raise ValueError('texture data of %s not in the PAL layout' % ob['name'].decode('latin-1'))
        for old, new in uniq:
            mod = rename_in(mod, old, new)
            if data:
                data = rename_in(data, old, new)
        mod = rehash(mod, hash_map)
        name = ob['name']
        for old, new in renames:
            if name == old:
                name = new
        fixed[id(ob)] = dict(ob, module=mod, data=data, name=name, hash=hash_map.get(ob['hash'], ob['hash']))
    hidden = []
    for j, ob in swap.items():
        if us[j]['type'] == 0x6a:
            f = fixed[id(ob)]
            f['module'], h = hide_pal_only_items(us[j]['module'], f['module'])
            hidden += h
    out = []
    first_swap = min(swap) if swap else 0
    for j, ob in enumerate(us):
        if j == first_swap:
            out += [fixed[id(a)] for a in added]
        out.append(fixed[id(swap[j])] if j in swap else ob)
    if not swap:
        out = list(us)
    # Checks: the result parses, the swapped objects' hashes are the NTSC-U ones.
    blob = build(out)
    back = parse(blob)
    assert len(back) == len(out)
    for j in swap:
        assert fixed[id(swap[j])]['hash'] == us[j]['hash'], (us[j]['name'], swap[j]['name'])
    us_lang = [ob['name'] for ob in us if canon(ob['name'], US_TOKENS) is not None]
    stats = dict(swapped=len(swap), added=len(added), us_language=len(us_lang), renames=renames, added_names=[a['name'] for a in added], converted=len(converted), hidden=[h.decode('latin-1') for h in hidden],
                 kept_english=[n.decode('latin-1') for j, n in enumerate(ob['name'] for ob in us)
                               if canon(n, US_TOKENS) is not None and j not in swap],
                 us_bytes=len(us_blob), bytes=len(blob))
    return blob, stats
