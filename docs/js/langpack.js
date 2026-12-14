// celosia nx — language pack (LANG.PAK) built in the page from the user's own two discs: the NTSC-U one (piece I)
// and the European one (SCES-53326, English/French/Spanish/German/Italian). Byte for byte the same file as
// tools/switch/make-lang-pack.py + lang_hybrid.py (see those for the format): each language segment of the
// NTSC-U NICO.DAT, with its language objects taken from the PAL disc and renamed to the NTSC-U names.
// Nothing leaves the computer; the pack is computed twice (a plan when the disc is chosen, the data while the
// ZIP is written), so it is never held in memory whole.
'use strict';

const LANG_SECTOR = 2048;
const LANG_US_TOKENS = new Set(['e', 'us', 'US']);
const LANG_PAL_TOKENS = [
  new Set(['uk', 'UK']), new Set(['f', 'fr', 'FR']), new Set(['s', 'es', 'sp', 'SP']),
  new Set(['g', 'gr', 'ge', 'GE']), new Set(['i', 'it', 'IT']),
];
// assets/LANG.SKIP: entries kept in NTSC-U English (the boot's language choice, the same in every language).
const LANG_SKIP_TEXT = '# entries kept in NTSC-U English (115: language choice, same in every language)\n115\n';
const LANG_XFF2_BASE = 0x40010000;

// --- bytes helpers ------------------------------------------------------------------------------------
const langLatin1 = b => { let s = ''; for (let i = 0; i < b.length; i += 8192) s += String.fromCharCode(...b.subarray(i, i + 8192)); return s; };
const langBytes = s => { const b = new Uint8Array(s.length); for (let i = 0; i < s.length; i++) b[i] = s.charCodeAt(i); return b; };
const langU32 = (b, o) => {
  if (o < 0 || o + 4 > b.length) throw new Error('read outside the object');
  return (b[o] | b[o + 1] << 8 | b[o + 2] << 16 | b[o + 3] << 24) >>> 0;
};
const langPut32 = (b, o, v) => { b[o] = v & 255; b[o + 1] = (v >>> 8) & 255; b[o + 2] = (v >>> 16) & 255; b[o + 3] = (v >>> 24) & 255; };
function langFind(h, n, from = 0) {
  const last = h.length - n.length, f = n[0];
  outer: for (let i = Math.max(0, from); i <= last; i++) {
    if (h[i] !== f) continue;
    for (let k = 1; k < n.length; k++) if (h[i + k] !== n[k]) continue outer;
    return i;
  }
  return -1;
}
function langReplaceAll(b, old, neu) { // Python bytes.replace
  const parts = []; let i = 0, j;
  while ((j = langFind(b, old, i)) >= 0) { parts.push(b.subarray(i, j), neu); i = j + old.length; }
  if (!parts.length) return b;
  parts.push(b.subarray(i));
  return langConcat(parts);
}
function langConcat(parts) {
  const out = new Uint8Array(parts.reduce((s, p) => s + p.length, 0)); let o = 0;
  for (const p of parts) { out.set(p, o); o += p.length; }
  return out;
}
const langEq = (a, b) => a.length === b.length && a.every((x, i) => x === b[i]);

function langHash(s) { // MakeStrHashValue over a byte string: even characters, then odd ones
  let h = 0;
  for (let p = 0; p < 2; p++) for (let i = p; i < s.length; i += 2) {
    const c = s[i] >= 128 ? s[i] - 256 : s[i];
    h = (Math.imul(h, 77) + (c - 0x2D)) >>> 0;
  }
  return h;
}

// --- one segment -------------------------------------------------------------------------------------
function langParse(h) {
  const n = langU32(h, 0);
  if (4 + 16 * n > h.length) throw new Error('segment too short');
  const recs = [];
  for (let j = 0; j < n; j++) recs.push([0, 4, 8, 12].map(k => langU32(h, 4 + 16 * j + k)));
  let o = 4 + 16 * n;
  const objs = [];
  for (let j = 0; j < n; j++) {
    const nl = langU32(h, o), size = langU32(h, o + 4);
    const raw = h.subarray(o + 8, o + 8 + nl), z = raw.indexOf(0);
    const name = langLatin1(z < 0 ? raw : raw.subarray(0, z));
    const mod = o + 8 + nl;
    if (!(h[mod] === 0x78 && h[mod + 1] === 0x66 && h[mod + 2] === 0x66 && h[mod + 3] === 0x32)) throw new Error('no xff2 module');
    const [type, hash, a, b] = recs[j];
    if (a !== 8 + nl + size) throw new Error('record size');
    objs.push({ type, hash, name, module: h.slice(mod, mod + size), dataLen: b });
    o = mod + size;
  }
  for (const ob of objs) { ob.data = h.slice(o, o + ob.dataLen); o += ob.dataLen; }
  if (o !== h.length) throw new Error('bytes after the data');
  return objs;
}
function langBuild(objs) {
  const parts = [], head = new Uint8Array(4 + 16 * objs.length);
  langPut32(head, 0, objs.length);
  objs.forEach((ob, j) => {
    const nl = ob.name.length + 1;
    langPut32(head, 4 + 16 * j, ob.type); langPut32(head, 8 + 16 * j, ob.hash);
    langPut32(head, 12 + 16 * j, 8 + nl + ob.module.length); langPut32(head, 16 + 16 * j, ob.data.length);
  });
  parts.push(head);
  for (const ob of objs) {
    const r = new Uint8Array(8 + ob.name.length + 1);
    langPut32(r, 0, ob.name.length + 1); langPut32(r, 4, ob.module.length); r.set(langBytes(ob.name), 8);
    parts.push(r, ob.module);
  }
  for (const ob of objs) parts.push(ob.data);
  return langConcat(parts);
}
function langPalDataToUs(d) {
  if (d.length < 32) return null;
  const one = langU32(d, 0), nl = langU32(d, 4);
  if (one !== 1 || nl === 0 || nl > 256 || 8 + nl + 20 > d.length) return null;
  let o = 8 + nl;
  const z0 = langU32(d, o), z1 = langU32(d, o + 4), pl = langU32(d, o + 8), size = langU32(d, o + 12), pad = langU32(d, o + 16);
  o += 20;
  if (z0 || z1 || pl > 512 || o + pl + pad + size !== d.length) return null;
  for (let i = o + pl; i < o + pl + pad; i++) if (d[i]) return null;
  const x = o + pl + pad;
  if (!(d[x] === 0x78 && d[x + 1] === 0x66 && d[x + 2] === 0x66 && d[x + 3] === 0)) return null;
  const mid = new Uint8Array(16); langPut32(mid, 8, pl); langPut32(mid, 12, size);
  return langConcat([d.subarray(0, 8 + nl), mid, d.subarray(o, o + pl), d.subarray(x)]);
}
function langMenuParts(m) {
  const u = o => langU32(m, o);
  const nsym = u(0x24), sym = u(0x28) - LANG_XFF2_BASE, strt = u(0x2c) - LANG_XFF2_BASE, sect = u(0x30) - LANG_XFF2_BASE, nsec = u(0x40);
  const secoff = i => u(sect + i * 0x20 + 0x1c);
  const syms = [];
  for (let i = 0; i < nsym; i++) {
    const b = sym + i * 16;
    const nm = u(b), val = u(b + 4), size = u(b + 8);
    if (b + 16 > m.length) throw new Error('symbol outside');
    const shn = m[b + 14] | m[b + 15] << 8;
    const s = strt + nm, e = m.indexOf(0, s);
    if (s < 0 || e < 0) throw new Error('symbol name');
    syms.push([langLatin1(m.subarray(s, e)), val, size, shn]);
  }
  const arr = syms.filter(x => x[0].startsWith('_SpriteMenuPartsDef'));
  const out = new Map();
  if (arr.length !== 1 || arr[0][3] >= nsec) return out;
  const ro = secoff(arr[0][3]);
  for (const [name, val, size, shn] of syms) {
    if (name.startsWith('SpriteMenuPartsDef_') && shn < nsec && size === 4) {
      const part = ro + u(secoff(shn) + val);
      if (ro + arr[0][1] <= part && part < ro + arr[0][1] + arr[0][2]) out.set(name, part);
    }
  }
  return out;
}
function langHidePalOnly(usModule, module) {
  const theirs = langMenuParts(module), ours = new Set(langMenuParts(usModule).keys());
  const m = module.slice();
  for (const [name, part] of theirs) {
    if (ours.has(name) || langU32(m, part + 0x10) !== 2) continue;
    langPut32(m, part + 0x10, 0); langPut32(m, part + 0x14, 0xFFFFFFFF);
    langPut32(m, part + 0x24, 0); langPut32(m, part + 0x28, 0);
  }
  return m;
}
function langCanon(name, tokens) {
  const parts = name.split('_'); let hit = false;
  for (let i = 0; i < parts.length; i++) if (tokens.has(parts[i])) { parts[i] = '{L}'; hit = true; }
  return hit ? parts.join('_') : null;
}
function langOwnSh(ob) { // the module's own SH_ string, as re.finditer(rb'SH_[\x21-\x7e]+')
  const m = ob.module, ok = c => c >= 0x21 && c <= 0x7e;
  for (let i = 0; i + 3 < m.length;) {
    if (m[i] === 0x53 && m[i + 1] === 0x48 && m[i + 2] === 0x5F && ok(m[i + 3])) {
      let j = i + 4; while (j < m.length && ok(m[j])) j++;
      const s = m.subarray(i, j);
      if (langHash(s) === ob.hash) return s.slice();
      i = j;
    } else i++;
  }
  return null;
}
function langRenameIn(module, old, neu) {
  if (neu.length > old.length) throw new Error('rename longer');
  const m = module.slice();
  let i = langFind(m, old);
  while (i >= 0) {
    const start = i > 0 ? m.lastIndexOf(0, i - 1) + 1 : 0; // rfind(b'\0', 0, i) + 1
    const end = m.indexOf(0, i);
    if (end < 0) break;
    const s = langReplaceAll(m.subarray(start, end), old, neu);
    const fill = new Uint8Array(end - start); fill.set(s);
    m.set(fill, start);
    i = langFind(m, old, start + s.length);
  }
  return m;
}
function langRehash(module, map) {
  const m = module.slice();
  for (let o = 0; o + 3 < m.length; o += 4) {
    const v = langU32(m, o);
    if (map.has(v)) langPut32(m, o, map.get(v));
  }
  return m;
}
function langHybrid(usBlob, palBlob, lang) {
  const us = langParse(usBlob), pal = langParse(palBlob);
  const usByCanon = new Map();
  us.forEach((ob, j) => {
    const c = langCanon(ob.name, LANG_US_TOKENS);
    if (c !== null) { const k = ob.type + '|' + c; if (!usByCanon.has(k)) usByCanon.set(k, []); usByCanon.get(k).push(j); }
  });
  const usNames = new Set(us.map(ob => ob.name));
  const swap = new Map(), renames = [];
  for (const ob of pal) {
    const c = langCanon(ob.name, LANG_PAL_TOKENS[lang]);
    if (c === null || usNames.has(ob.name)) continue;
    const cands = usByCanon.get(ob.type + '|' + c) || [];
    if (cands.length === 1 && !swap.has(cands[0])) { swap.set(cands[0], ob); renames.push([ob.name, us[cands[0]].name]); }
  }
  const palByHash = new Map(); for (const ob of pal) palByHash.set(ob.hash, ob);
  const usHashes = new Set(us.map(ob => ob.hash));
  const seen = new Set([...swap.values()].map(ob => ob.hash));
  const added = [], queue = [...swap.values()];
  while (queue.length) {
    const ob = queue.pop(), m = ob.module;
    for (let o = 0; o + 3 < m.length; o += 4) {
      const v = langU32(m, o);
      if (palByHash.has(v) && !seen.has(v) && !usHashes.has(v)) { seen.add(v); const dep = palByHash.get(v); added.push(dep); queue.push(dep); }
    }
  }
  const hashMap = new Map();
  renames.sort((a, b) => b[0].length - a[0].length);
  const taken = [...swap.values(), ...added];
  for (const ob of swap.values()) if (langOwnSh(ob) === null) throw new Error('no own SH_ string in ' + ob.name);
  for (const [old, neu] of renames) {
    const ob = taken.find(o => o.name === old);
    const oldSh = langOwnSh(ob), newSh = langReplaceAll(oldSh, langBytes(old), langBytes(neu));
    hashMap.set(langHash(oldSh), langHash(newSh));
  }
  const forms = [];
  for (const [old, neu] of renames) {
    forms.push([old, neu]);
    const po = old.split('_'), pn = neu.split('_');
    if (po.length === pn.length && po.length > 2 && po[0] === pn[0]) forms.push([po.slice(1).join('_'), pn.slice(1).join('_')]);
  }
  const seenForms = new Set(), uniq = [];
  for (const f of forms.slice().sort((a, b) => b[0].length - a[0].length)) {
    if (!seenForms.has(f[0]) && f[0] !== f[1]) { seenForms.add(f[0]); uniq.push([langBytes(f[0]), langBytes(f[1])]); }
  }
  const fixed = new Map();
  for (const ob of taken) {
    let mod = ob.module, data = ob.data;
    if (data.length) {
      const conv = langPalDataToUs(data);
      if (conv !== null) data = conv;
      else if (ob.type === 1) throw new Error('texture data of ' + ob.name + ' not in the PAL layout');
    }
    for (const [old, neu] of uniq) {
      mod = langRenameIn(mod, old, neu);
      if (data.length) data = langRenameIn(data, old, neu);
    }
    mod = langRehash(mod, hashMap);
    let name = ob.name;
    for (const [old, neu] of renames) if (name === old) name = neu;
    fixed.set(ob, { ...ob, module: mod, data, name, hash: hashMap.has(ob.hash) ? hashMap.get(ob.hash) : ob.hash });
  }
  for (const [j, ob] of swap) {
    if (us[j].type === 0x6a) { const f = fixed.get(ob); f.module = langHidePalOnly(us[j].module, f.module); }
  }
  let out = [];
  const firstSwap = swap.size ? Math.min(...swap.keys()) : 0;
  us.forEach((ob, j) => {
    if (j === firstSwap) out.push(...added.map(a => fixed.get(a)));
    out.push(swap.has(j) ? fixed.get(swap.get(j)) : ob);
  });
  if (!swap.size) out = us.slice();
  const blob = langBuild(out);
  if (langParse(blob).length !== out.length) throw new Error('rebuilt segment does not parse');
  for (const [j, ob] of swap) if (fixed.get(ob).hash !== us[j].hash) throw new Error('hash mismatch');
  return { blob, swapped: swap.size };
}

// --- the discs ----------------------------------------------------------------------------------------
class LangReader { // reads a run of ISO entries (NICO.DAT, XAB..) as one file
  constructor(file, entries) { this.file = file; this.parts = entries.map(e => [e.offset, e.length]); }
  async read(off, n) {
    const out = new Uint8Array(n); let w = 0;
    for (const [start, size] of this.parts) {
      if (off < size) {
        const k = Math.min(n - w, size - off);
        out.set(new Uint8Array(await this.file.slice(start + off, start + off + k).arrayBuffer()), w);
        w += k; off = 0;
        if (w === n) break;
      } else off -= size;
    }
    return w === n ? out : out.subarray(0, w);
  }
}
async function langParseRoot(r, languages) {
  const d = await r.read(0, 0x80000);
  const u = o => langU32(d, o);
  const nfs = u(0x10), names = u(0x14);
  let o = 0x18 + names;
  const fss = [];
  for (let f = 0; f < nfs; f++) {
    const n16 = u(o); o += 4;
    const flagged = new Set();
    for (let i = 0; i < n16; i++) { const v = d[o + 2 * i] | d[o + 2 * i + 1] << 8; if (v & 0x8000) flagged.add(v & 0x7FFF); }
    o += 2 * n16;
    const nn = u(o), nv = u(o + 4); o += 8 + 8 * nn;
    const vari = [];
    for (let i = 0; i < nv * languages; i++) vari.push([u(o + 8 * i), u(o + 8 * i + 4)]);
    o += 8 * nv * languages;
    fss.push({ nv, var: vari, flagged: [...flagged].sort((a, b) => a - b) });
  }
  return fss;
}
async function langSha1(b) { return langLatin1(new Uint8Array(await crypto.subtle.digest('SHA-1', b))); }

// Checks the European disc: SCES-53326 with NICO.DAT and XAB..XAE. Returns its entries.
async function langVerifyPal(file, onStep) {
  onStep && onStep('Reading the disc structure…');
  const index = await isoIndex(file);
  const get = n => index.files.get(n) || index.files.get(n + '.');
  const cnf = get('SYSTEM.CNF');
  if (!cnf) throw new Error('Not a PlayStation 2 disc (no SYSTEM.CNF).');
  const text = new TextDecoder('ascii').decode(await isoRead(file, cnf.offset, Math.min(cnf.length, 65536)));
  if (!/BOOT2\s*=\s*cdrom0:[\\/]SCES_533\.26;1/i.test(text)) {
    throw new Error('This is not the European Shadow of the Colossus (SCES-53326, English/French/German/Spanish/Italian).');
  }
  const parts = ['NICO.DAT', 'XAB', 'XAC', 'XAD', 'XAE'].map(get);
  if (parts.some(e => !e || e.directory || !e.length)) throw new Error('NICO.DAT or XAB..XAE is missing: the ISO is incomplete.');
  return parts;
}

// The pack's plan: tables, sizes and the order of its (deduplicated) blobs. usFile/usNico: the NTSC-U ISO and its
// NICO.DAT entry; palFile/palParts: the European ISO and its NICO.DAT, XAB..XAE entries.
async function langPlan(usFile, usNico, palFile, palParts, onProgress) {
  const us = new LangReader(usFile, [usNico]), pal = new LangReader(palFile, palParts);
  const usBytes = usNico.length;
  const ufs = await langParseRoot(us, 1), pfs = await langParseRoot(pal, 5);
  if (ufs.length !== pfs.length) throw new Error('The discs have different file systems.');
  ufs.forEach((u, i) => {
    const p = pfs[i], all = n => n.length === u.nv && n.every((x, k) => x === k);
    if (u.nv !== p.nv || !all(u.flagged) || !all(p.flagged)) throw new Error('The discs do not match (language segments differ).');
  });
  const base = Math.ceil(Math.ceil(usBytes / LANG_SECTOR) / 16) * 16;
  const header = 64 + 8 * ufs.length;
  const tablesBytes = ufs.reduce((s, u) => s + 5 * u.nv * 8, 0);
  const dataSector = Math.ceil((header + tablesBytes) / LANG_SECTOR);
  const blobs = new Map(), order = [], tables = [];
  let next = dataSector, done = 0, swapped = 0, english = 0;
  const total = ufs.reduce((s, u) => s + u.nv * 4, 0);
  for (let i = 0; i < ufs.length; i++) {
    const u = ufs[i], p = pfs[i];
    const t = [...Array(5)].map(() => new Array(u.nv));
    for (let k = 0; k < u.nv; k++) {
      t[0][k] = u.var[k];
      const usBlob = await us.read(u.var[k][0] * LANG_SECTOR, u.var[k][1]);
      for (let lang = 1; lang < 5; lang++) {
        const blob = await langSegment(usBlob, pal, p.var[k * 5 + lang], lang);
        if (blob.swapped) swapped++; else english++;
        const h = await langSha1(blob.blob);
        if (!blobs.has(h)) {
          blobs.set(h, next);
          order.push({ fs: i, k, lang, sector: next, bytes: blob.blob.length, sha1: h });
          next += Math.ceil(blob.blob.length / LANG_SECTOR);
        }
        t[lang][k] = [base + blobs.get(h), blob.blob.length];
        onProgress && onProgress(++done / total);
      }
    }
    tables.push(t);
  }
  return { us, pal, ufs, pfs, usBytes, base, header, dataSector, tables, order, size: next * LANG_SECTOR, swapped, english };
}
async function langSegment(usBlob, pal, [sec, size], lang) {
  try {
    return langHybrid(usBlob, await pal.read(sec * LANG_SECTOR, size), lang);
  } catch (e) {
    return { blob: usBlob, swapped: 0 };
  }
}
// LANG.PAK's bytes, in order, for the ZIP writer (each blob is rebuilt and checked against the plan).
async function* langChunks(plan, cancelled) {
  const head = new Uint8Array(plan.dataSector * LANG_SECTOR);
  head.set(langBytes('CNXLANG1'));
  const w = (o, v) => langPut32(head, o, v);
  w(8, 1); w(12, 5); w(16, plan.ufs.length); w(20, plan.base);
  w(24, plan.usBytes % 0x100000000); w(28, Math.floor(plan.usBytes / 0x100000000));
  let off = plan.header, o = 32;
  for (const u of plan.ufs) { w(o, u.nv); w(o + 4, off); o += 8; off += 5 * u.nv * 8; }
  o = plan.header;
  for (const t of plan.tables) for (let lang = 0; lang < 5; lang++) for (const [sec, size] of t[lang]) { w(o, sec); w(o + 4, size); o += 8; }
  yield head;
  let cacheKey = null, usBlob = null;
  for (const b of plan.order) {
    if (cancelled && cancelled()) throw new Error('Cancelled.');
    const u = plan.ufs[b.fs], key = b.fs + ':' + b.k;
    if (key !== cacheKey) { usBlob = await plan.us.read(u.var[b.k][0] * LANG_SECTOR, u.var[b.k][1]); cacheKey = key; }
    const { blob } = await langSegment(usBlob, plan.pal, plan.pfs[b.fs].var[b.k * 5 + b.lang], b.lang);
    if (blob.length !== b.bytes || await langSha1(blob) !== b.sha1) throw new Error('The language pack changed while it was written: a disc was moved or changed.');
    const out = new Uint8Array(Math.ceil(blob.length / LANG_SECTOR) * LANG_SECTOR);
    out.set(blob);
    yield out;
  }
}
