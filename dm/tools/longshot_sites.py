#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Resolve Longshot's hook sites (game/sites/sites.toml and game/mods/*/sites.toml of a Longshot checkout) against an Ocarina of Time (Switch 2) main, for Asterwake's
observation gates. Read-only: it changes nothing and writes only the report.

Longshot names a site by a function (f_8XXXXXXX, Ghidra's address, main + 0x80000000 + SHIFT) and an offset, and checks the instructions around it (its signature). An
Asterwake gate (patches.py OBS) replaces ONE instruction with "enter the host callback, run the original, jump back", so the callback runs BEFORE that instruction; a Longshot
site "after" instruction N therefore becomes a gate on N + 4. The original word must be position independent (no b, bl, b.cond, cbz, tbz, adr, ldr literal); the report says
which sites are and which are not.

Usage: longshot_sites.py <main NSO> <Longshot checkout> [site name ...] [--shift 0x20000] [--tsv out.tsv] [--all] [--check-asterwake] [--dump [--around 0x100]] [--at 0xOFFSET:0xLENGTH ...]
       with no site names: every site of the features Asterwake ports (see FEATURES)
Longshot's sites are GPL-3.0-or-later, as is this file."""
import glob, os, struct, sys, tomllib

BUILD = 'e0f3ccfa'
DEFAULT_SHIFT = 0x20000   # Longshot's f_80XXXXXX = Asterwake's main + 0x80000000 + SHIFT; seen in 3 sites both projects name (shadow cascade fit, projection update, camera update)

# the sites of each feature Asterwake ports (names are Longshot's)
FEATURES = {
    'camera speed': ['camera.yawSpeed', 'camera.pitchSpeed', 'camera.yawSpeedLevel2', 'camera.pitchSpeedLevel2'],
    'camera turn (invert)': ['camera.turnYaw', 'camera.turnPitch'],
    'camera centering': ['camera.followYaw'],
    'skip opening': ['opening.request', 'opening.timeline', 'opening.skipQuery', 'event.skip'],
    'field of view': ['camera.lens'],
    'sprint / walk / movement speed': ['player.speedMove', 'player.speedMoveOther', 'player.speedSet', 'player.speedSetComponent'],
    'text': ['text.set', 'text.boxDraw', 'text.boxLayout', 'text.opened'],
}


def parse_sig(sig):
    """'54000001/ff00001f aa1703e0' -> [(word, mask)]"""
    out = []
    for tok in sig.split():
        w, _, m = tok.partition('/')
        if '?' in w: out.append((0, 0)); continue   # a whole wildcard word
        out.append((int(w, 16), int(m, 16) if m else 0xffffffff))
    return out


def sig_at(img, off, sig):
    """does the image hold the signature at off (word index masks applied)?"""
    pat = parse_sig(sig)
    if off < 0 or off + 4 * len(pat) > len(img): return False
    for i, (w, m) in enumerate(pat):
        if struct.unpack_from('<I', img, off + 4 * i)[0] & m != w & m: return False
    return True


def scan(img, sig, limit=64):
    """every 4-aligned offset where the masked signature matches, found through its first fully specified word (at most limit hits; None when the signature has none)"""
    pat = parse_sig(sig)
    k = next((i for i, (w, m) in enumerate(pat) if m == 0xffffffff), None)
    if k is None: return None
    needle = struct.pack('<I', pat[k][0])
    hits, pos = [], img.find(needle)
    while pos != -1 and len(hits) < limit:
        if pos % 4 == 0 and sig_at(img, pos - 4 * k, sig): hits.append(pos - 4 * k)
        pos = img.find(needle, pos + 4)
    return hits


def pc_relative(w):
    """is the instruction word one a relocated copy would break?"""
    return (w & 0xfc000000 in (0x14000000, 0x94000000)        # b, bl
            or w & 0xff000010 == 0x54000000                    # b.cond
            or w & 0x7e000000 in (0x34000000, 0x36000000)      # cbz / cbnz, tbz / tbnz
            or w & 0x1f000000 == 0x10000000                    # adr, adrp
            or w & 0x3b000000 == 0x18000000)                   # ldr literal


def load_sites(longshot):
    sites = {}
    for f in [os.path.join(longshot, 'game/sites/sites.toml')] + sorted(glob.glob(os.path.join(longshot, 'game/mods/*/sites.toml'))):
        if not os.path.exists(f): continue
        for s in tomllib.load(open(f, 'rb')).get('site', []):
            sites[s['name']] = s
    return sites


def locate(site, shift):
    """(function main offset, site offset in the function, signature, its offset) of a site's build entry, or None"""
    b = site.get('builds', {}).get(BUILD)
    if not b or 'fn' not in b: return None
    fn = int(b['fn'][2:], 16) - 0x80000000 - shift
    sig = b.get('signature', site.get('signature'))
    sigoff = b.get('signature_offset', site.get('signature_offset'))
    off = b.get('offset', sigoff if sigoff is not None else 0)
    return fn, off, sig, sigoff, b


def ret_offsets(img, ranges, fn):
    """the ret instructions (d65f03c0) of the function that starts at fn, by the FDE ranges"""
    for a, e in ranges:
        if a == fn:
            return [o for o in range(a, e, 4) if struct.unpack_from('<I', img, o)[0] == 0xd65f03c0]
    return None


def resolve(img, ranges, sites, names, shift):
    """rows: (name, kind, function, signature found, gate offset, original word, position independent, note)"""
    rows = []
    for name in names:
        s = sites.get(name)
        if not s:
            rows.append((name, '?', None, None, None, None, False, 'not in Longshot sites')); continue
        loc = locate(s, shift)
        if not loc:
            rows.append((name, s.get('at', ''), None, None, None, None, False, f'no entry for {BUILD}')); continue
        fn, off, sig, sigoff, b = loc
        at = s.get('at') or 'before'
        note = ''
        found = sig_at(img, fn + sigoff, sig) if sig and sigoff is not None else None
        if sig and sigoff is not None and not found:
            # not where the shift says: the signature is the site's own locator, so scan for it (exactly one hit is the site)
            hits = scan(img, sig)
            if hits is not None and len(hits) == 1:
                note = f'signature found {hits[0] - (fn + sigoff):+#x} from the shift; '
                fn, found = hits[0] - sigoff, True
            elif hits is not None and len(hits) > 1: note = f'signature matches {len(hits)} places (first {hits[0]:#x}); '
            elif hits is not None: note = 'signature found nowhere; '
        elif 'fingerprint' in b and not sig and b['fingerprint'].get('words'):
            hits = scan(img, b['fingerprint']['words'])
            owner = [a for a, e in ranges if hits and a <= hits[0] < e] if hits else []
            if hits and len(hits) == 1 and owner:
                fn, found = owner[0], True
                note = f'fingerprint words at {hits[0]:#x} in the function starting {owner[0]:#x}; '
            elif hits is not None: note = f'fingerprint words match {len(hits)} places; '
        if at == 'return':
            rets = ret_offsets(img, ranges, fn)
            if rets is None: note += 'function start not in the FDE table'
            else: note += 'ret at ' + ', '.join(f'{o:#x}' for o in rets)
            gates = rets or []
        elif at == 'after': gates = [fn + off + 4]
        elif at in ('before', 'replace', 'jump', 'branch', 'allow', 'wrap'): gates = [fn + off]
        else: gates = [fn + off]   # a site with no 'at' is a function-entry or data site: before the instruction at off
        if not gates: rows.append((name, at, fn, found, None, None, False, note or 'no gate offset')); continue
        for g in gates:
            w = struct.unpack_from('<I', img, g)[0] if 0 <= g < len(img) - 3 else None
            rows.append((name, at, fn, found, g, w, (w is not None and not pc_relative(w)), note))
    return rows


def check_asterwake(img, here):
    """does the image hold the words Asterwake's own OBS rows (dm/games/0400486024DEC000/patches.py) expect? Tells whether this is the image Asterwake patches"""
    import importlib.util
    sys.path.insert(0, here)
    spec = importlib.util.spec_from_file_location('oot_patches', os.path.join(here, '..', 'games', '0400486024DEC000', 'patches.py'))
    mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
    rows = mod.OBS['e0f3ccfaf50065ae4ea01eb5aeb13b1a']
    bad = [(o, w, struct.unpack_from('<I', img, o)[0]) for o, _, w, _ in rows if int(w, 16) != struct.unpack_from('<I', img, o)[0]]
    print(f"Asterwake's own OBS rows: {len(rows) - len(bad)} of {len(rows)} match this image")
    for o, w, got in bad: print(f'   {o:#x}: patches.py expects {w}, image has {got:08x}')
    if bad:
        # where do the words sit instead? every position of each expected word votes for a displacement; the real one collects most votes
        import collections
        votes = collections.Counter()
        for o, _, w, _ in rows:
            want = struct.pack('<I', int(w, 16)); at = img.find(want)
            seen = set()
            while at != -1 and len(seen) < 200000:
                if at % 4 == 0: seen.add(at - o)
                at = img.find(want, at + 1)
            votes.update(seen)
        print('displacements (image offset minus patches.py offset) where most of the rows line up:')
        for d, n in votes.most_common(5): print(f'   {d:+#x}: {n} of {len(rows)} rows')


def dump(img, ranges, rows, cap=0x600, around=None):
    """every resolved function of the rows, word by word (disassembled when capstone is installed), the gate and every ret marked: what a gate or a stub is written from"""
    try:
        import capstone
        cs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
    except ImportError: cs = None
    done = set()
    for name, at, fn, found, g, w, pi, note in rows:
        if fn is None or fn in done: continue
        done.add(fn)
        end = next((e for a, e in ranges if a == fn), None)
        span = min(end - fn, cap) if end else 0x80
        if around:   # not the whole function: the first 0x40 bytes and `around` bytes each side of every gate of this function
            gl = sorted(r[4] for r in rows if r[2] == fn and r[4] is not None)
            print(f'\n=== function {fn:#x} (entry and +-{around:#x} around each gate), used by: ' + ', '.join(sorted({r[0] for r in rows if r[2] == fn})))
            spans = [(fn, fn + 0x40)] + [(g - around, g + around) for g in gl]
            shown = set()
            for a, b in spans:
                for o in range(max(a, fn), min(b, end or b), 4):
                    if o in shown: continue
                    shown.add(o)
                    word = struct.unpack_from('<I', img, o)[0]
                    text = ''
                    if cs:
                        ins = next(cs.disasm(img[o:o + 4], o), None)
                        text = f'{ins.mnemonic} {ins.op_str}' if ins else '.word'
                    print(f'  {o:#9x}  {word:08x}  {text:40} {"<- gate" if o in gl else ""}{"  <- ret" if word in (0xd65f03c0, 0xd65f0fff) else ""}')
                print('  ...')
            continue
        print(f'\n=== function {fn:#x}..{fn + (end - fn if end else span):#x} (listing {span:#x} bytes), used by: ' + ', '.join(sorted({r[0] for r in rows if r[2] == fn})))
        gates = {r[4] for r in rows if r[2] == fn and r[4] is not None}
        for o in range(fn, fn + span, 4):
            word = struct.unpack_from('<I', img, o)[0]
            text = ''
            if cs:
                ins = next(cs.disasm(img[o:o + 4], o), None)
                text = f'{ins.mnemonic} {ins.op_str}' if ins else '.word'
            print(f'  {o:#9x}  {word:08x}  {text:40} {"<- gate" if o in gates else ""}{"  <- ret" if word in (0xd65f03c0, 0xd65f0fff) else ""}')


def dump_at(img, spans):
    """raw listing of main offsets (Asterwake's own, no shift), each `START:LENGTH` in hex: a function a gate calls, a branch target"""
    try:
        import capstone
        cs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
    except ImportError: cs = None
    for sp in spans:
        a, _, n = sp.partition(':')
        start, length = int(a, 0) & ~3, int(n or '0x100', 0)
        print(f'\n=== main+{start:#x}, {length:#x} bytes')
        for o in range(start, min(start + length, len(img) - 3), 4):
            word = struct.unpack_from('<I', img, o)[0]
            ins = next(cs.disasm(img[o:o + 4], o), None) if cs else None
            text = (f'{ins.mnemonic} {ins.op_str}' if ins else '.word') if cs else ''
            print(f'  {o:#9x}  {word:08x}  {text:40}{"  <- ret" if word in (0xd65f03c0, 0xd65f0fff) else ""}')


def fmt(r):
    name, at, fn, found, g, w, pi, note = r
    return (f'{name:28} {at:8} fn {("%#x" % fn) if fn is not None else "-":>10}  sig {"ok" if found else ("MISMATCH" if found is False else "n/a"):8} '
            f'gate {("%#x" % g) if g is not None else "-":>10}  word {("%08x" % w) if w is not None else "-":8}  '
            f'{"relocatable" if pi else "PC-RELATIVE (needs a stub, not a plain gate)" if w is not None else ""}  {note}')


def main(argv):
    args = list(argv)
    shift, tsv = DEFAULT_SHIFT, None
    flags = {f: f in args for f in ('--all', '--check-asterwake', '--dump')}
    for f in flags:
        if flags[f]: args.remove(f)
    around, at = None, []
    while '--at' in args:
        i = args.index('--at'); at.append(args[i + 1]); del args[i:i + 2]
    for flag in ('--shift', '--tsv', '--around'):
        if flag in args:
            i = args.index(flag); val = args[i + 1]; del args[i:i + 2]
            if flag == '--shift': shift = int(val, 0)
            elif flag == '--around': around = int(val, 0)
            else: tsv = val
    if len(args) < 2: sys.exit(__doc__)
    only_at = bool(at) and len(args) == 2
    nso_path, longshot, names = args[0], args[1], args[2:]
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import nso, nso_code
    mod = nso.cli_read(nso_path)
    img = bytes(mod.image)   # the whole image: the FDE table is in the segment after the text
    ranges = nso_code.fde_ranges(bytearray(img))
    sites = load_sites(longshot)
    if flags['--check-asterwake']: check_asterwake(img, os.path.dirname(os.path.abspath(__file__)))
    if flags['--all']: names = sorted((n for n, st in sites.items() if st.get('builds', {}).get(BUILD, {}).get('fn')), key=lambda n: int(sites[n]['builds'][BUILD]['fn'][2:], 16))
    if not names and not only_at: names = [n for f in FEATURES.values() for n in f]
    rows = resolve(img, ranges, sites, names, shift)
    print(f'image {nso_path}: text {mod.text_end:#x} bytes, {len(ranges)} functions in the FDE table, shift {shift:#x}')
    checked = [r for r in rows if r[3] is not None]
    ok = sum(1 for r in checked if r[3])
    print(f'signatures: {ok} of {len(checked)} match' + ('' if ok == len(checked) else '  <- a low count means the shift is wrong; try --shift'))
    for r in rows: print(fmt(r))
    if flags['--dump']: dump(img, ranges, rows, around=around)
    if at: dump_at(img, at)
    if tsv:
        with open(tsv, 'w') as f:
            f.write('name\tat\tfunction\tsignature\tgate\tword\trelocatable\tnote\n')
            for name, at, fn, found, g, w, pi, note in rows:
                f.write('\t'.join(str(x) if x is not None else '' for x in (name, at, hex(fn) if fn is not None else None, found, hex(g) if g is not None else None, f'{w:08x}' if w is not None else None, pi, note)) + '\n')
        print('wrote', tsv)


if __name__ == '__main__': main(sys.argv[1:])
