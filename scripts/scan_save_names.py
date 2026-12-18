#!/usr/bin/env python3
"""Finds the backup RAM save names a Saturn or Sega CD disc writes, for the
rows of src/save_names.c. The build doesn't run it.

    scan_save_names.py extract ROM_DIR CACHE   # needs chdman for .chd
    scan_save_names.py scan CACHE

extract reads ROM_DIR/saturn and ROM_DIR/segacd and copies each disc's
system area and every file of its data track up to 2 MiB (code and
overlays; larger files are video and audio) into CACHE. scan reads only
CACHE and prints a line per disc: platform, Redump name, product number
and the names it writes, each name followed by '#' lines that give the
code showing it.

A name counts only when the disc's code is seen writing it:
- Saturn: the name is copied (a call with the name in R5 and the
  destination in R4, or a byte or word copy loop) into the same BupDir
  that is passed to BUP_Write, directly or through functions that pass
  their arguments on, or BUP_Write is given a BupDir stored on the disc.
- Sega CD: BRMWRITE is called with A0 at a file info on the disc, or at the
  buffer a name on the disc is copied into in the same file.
A name the code only reads, searches or compares, which includes other
games' names, is not counted.
"""

import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

PLATFORMS = ('saturn', 'segacd')
MAX_FILE = 2 * 1024 * 1024
SECTOR = 2048


# ---------------------------------------------------------------- disc access

def cue_data_track(cue_path):
    """The first track's file and its sector layout, from a cue sheet."""
    folder = os.path.dirname(cue_path)
    current = None
    with open(cue_path, encoding='latin-1') as f:
        for line in f:
            words = line.strip().split()
            if not words:
                continue
            if words[0] == 'FILE':
                current = line.strip()[5:].rsplit(' ', 1)[0].strip().strip('"')
            elif words[0] == 'TRACK' and len(words) >= 3:
                mode = words[2]
                if mode == 'AUDIO':
                    return None
                raw = 2352 if mode.endswith('2352') else 2048
                skip = {'MODE1/2352': 16, 'MODE2/2352': 24}.get(mode, 0)
                return os.path.join(folder, current), raw, skip
    return None


class Track:
    def __init__(self, path, raw, skip):
        self.f = open(path, 'rb')
        self.raw = raw
        self.skip = skip

    def sector(self, lba):
        self.f.seek(lba * self.raw + self.skip)
        return self.f.read(SECTOR)

    def read(self, lba, size):
        out = bytearray()
        n = (size + SECTOR - 1) // SECTOR
        for i in range(n):
            out += self.sector(lba + i)
        return bytes(out[:size])

    def close(self):
        self.f.close()


def iso_files(track):
    """Every file in the ISO 9660 tree: (path, lba, size)."""
    pvd = track.sector(16)
    if pvd[1:6] != b'CD001':
        return []
    root = pvd[156:156 + 34]
    out = []
    seen = set()

    def walk(lba, size, prefix):
        if lba in seen:
            return
        seen.add(lba)
        data = track.read(lba, size)
        pos = 0
        while pos < len(data):
            n = data[pos]
            if n == 0:
                pos = (pos // SECTOR + 1) * SECTOR
                continue
            rec = data[pos:pos + n]
            pos += n
            if len(rec) < 34:
                break
            elba = struct.unpack_from('<I', rec, 2)[0]
            esize = struct.unpack_from('<I', rec, 10)[0]
            flags = rec[25]
            name = rec[33:33 + rec[32]]
            if name in (b'\x00', b'\x01'):
                continue
            name = name.decode('latin-1').split(';')[0]
            if flags & 2:
                walk(elba, esize, prefix + name + '/')
            else:
                out.append((prefix + name, elba, esize))

    walk(struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0], '')
    return out


def safe(name):
    return re.sub(r'[^A-Za-z0-9._-]', '_', name)


def extract_disc(platform, disc, track, dest):
    os.makedirs(dest, exist_ok=True)
    head = track.read(0, 16 * SECTOR)
    with open(os.path.join(dest, 'SYSTEM_AREA'), 'wb') as f:
        f.write(head)
    files = []
    for i, (path, lba, size) in enumerate(iso_files(track)):
        kept = size <= MAX_FILE
        if kept:
            with open(os.path.join(dest, '%04d_%s' % (i, safe(path))), 'wb') as f:
                f.write(track.read(lba, size))
        files.append({'path': path, 'lba': lba, 'size': size, 'kept': kept, 'index': i})
    with open(os.path.join(dest, 'disc.json'), 'w') as f:
        json.dump({'platform': platform, 'disc': disc, 'files': files}, f, indent=1)


def discs(rom_dir, platform):
    for folder, dirs, names in os.walk(os.path.join(rom_dir, platform)):
        dirs.sort()
        for name in sorted(names):
            stem, ext = os.path.splitext(name)
            if ext.lower() in ('.chd', '.cue'):
                yield stem, os.path.join(folder, name), ext.lower()


def extract_one(job):
    platform, stem, path, ext, dest = job
    tmp = None
    try:
        if ext == '.chd':
            tmp = tempfile.mkdtemp(prefix='sigil-scan-')
            cue = os.path.join(tmp, 'disc.cue')
            subprocess.run(['chdman', 'extractcd', '-i', path, '-o', cue,
                            '-ob', os.path.join(tmp, 'track%t.bin'), '-sb', '-f'],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        else:
            cue = path
        located = cue_data_track(cue)
        if not located or not os.path.exists(located[0]):
            return 'no data track\t%s\t%s' % (platform, stem)
        track = Track(*located)
        extract_disc(platform, stem, track, dest)
        track.close()
        return 'extracted\t%s\t%s' % (platform, stem)
    finally:
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)


def extract(rom_dir, cache):
    from multiprocessing import Pool
    jobs = []
    for platform in PLATFORMS:
        for stem, path, ext in discs(rom_dir, platform):
            dest = os.path.join(cache, platform, safe(stem))
            if not os.path.exists(os.path.join(dest, 'disc.json')):
                jobs.append((platform, stem, path, ext, dest))
    with Pool(max(1, (os.cpu_count() or 2) // 2)) as pool:
        for line in pool.imap_unordered(extract_one, jobs):
            print(line, flush=True)


# ---------------------------------------------------------------- Saturn

# SEGA_BUP.H (johannes-fetz/joengine at cd84f41, SGL 3.02j): the BUP vector
# table's address is held at 0x6000354, and each call is the word at an
# offset into that table. BUP_Write(device, BupDir *tb, data, wmode) is
# +16; BupDir starts with filename[12].
BUP_VECTOR_POINTER = 0x06000354
BUP_WRITE = 16
SATURN_RAM = ((0x00200000, 0x00300000), (0x06000000, 0x06100000))


def ram_address(v):
    v &= 0xDFFFFFFF
    return v if any(lo <= v < hi for lo, hi in SATURN_RAM) else None


def c_string(data, off, limit=16):
    end = data.find(b'\0', off, off + limit + 1)
    if end < 0:
        return None
    s = data[off:end]
    return s.decode('ascii') if s and all(0x20 < b < 0x7F for b in s) else None


def save_name_prefix(s):
    """The fixed start of a name a game writes: a literal, or a format's text
    before its first conversion. None for anything that can't be a name."""
    if s is None:
        return None
    if '%' in s:
        s = s[:s.index('%')]
    elif len(s) > 11:
        return None
    return s if len(s) >= 4 and re.fullmatch(r'[A-Z0-9_\-]+', s) else None


class Value:
    """What a register holds, as far as straight-line code shows it."""
    __slots__ = ('kind', 'base', 'off')

    def __init__(self, kind, base, off=0):
        self.kind, self.base, self.off = kind, base, off

    def plus(self, n):
        return Value(self.kind, self.base, (self.off + n) & 0xFFFFFFFF)

    def key(self):
        return (self.kind, self.base, self.off)


def const(v):
    return Value('const', 0, v & 0xFFFFFFFF)


class Call:
    __slots__ = ('at', 'entry', 'target', 'args')

    def __init__(self, at, entry, target, args):
        self.at, self.entry, self.target, self.args = at, entry, target, args


class SH2Sweep:
    """A linear sweep of SH-2 code that follows constants, the BUP vector,
    a function's own arguments and unknown pointers with offsets through
    registers and stack slots. State starts over at rts and at each
    function start (see run). It records every subroutine call with its argument
    registers R4-R7 (the SH C calling convention; calls clobber R0-R7)."""

    def __init__(self, code, base):
        self.code, self.base = code, base
        self.calls, self.copies = [], []
        self.tokens = 0
        self.pools, self.halves = set(), set()
        self.data, self.data_halves = frozenset(), frozenset()

    def fresh(self):
        self.tokens += 1
        return Value('unknown', self.tokens)

    def word(self, addr):
        off = addr - self.base
        if 0 <= off <= len(self.code) - 4:
            return struct.unpack_from('>I', self.code, off)[0]
        return None

    def reset(self):
        self.mem = {}
        r = [self.fresh() for _ in range(16)]
        for i in range(4, 8):
            r[i] = Value('arg', i)
        return r

    def load(self, r, v):
        if v.kind == 'const' and (v.off & 0xDFFFFFFF) == BUP_VECTOR_POINTER:
            return Value('vector', 0)
        if v.kind == 'vector':
            return Value('bup', 0, v.off)
        known = self.mem.get(v.key())
        if known:
            return known
        return Value('from', 0, v.off) if v.kind == 'const' else self.fresh()

    def store(self, address, v):
        self.mem[address.key()] = v
        if v.kind == 'from':
            self.copies.append(Call(self.at, self.entry, None, [address, const(v.off)]))

    def run(self):
        """Three sweeps: the first finds the literal pools, which the later
        ones skip; the second finds the call targets; the third starts a
        function at each target that follows other code's end."""
        self.sweep(set())
        self.data = frozenset(self.pools)
        self.data_halves = frozenset(self.halves)
        self.sweep(set())
        targets = {c.target.off for c in self.calls if c.target.kind == 'const'}
        self.sweep({t for t in targets if self.starts_function(t)})

    def op_at(self, addr):
        off = addr - self.base
        return struct.unpack_from('>H', self.code, off)[0] if 0 <= off <= len(self.code) - 2 else None

    def starts_function(self, addr):
        """A call target that follows the end of other code: an rts and its
        delay slot (with a nop of padding or not), or a literal pool. Calls
        decoded from data target the middle of functions too."""
        if addr & 1:
            return False
        if self.op_at(addr - 4) in (0x000B, 0x002B):
            return True
        if self.op_at(addr - 2) == 0x0009 and self.op_at(addr - 6) in (0x000B, 0x002B):
            return True
        return (addr - 4) in self.pools or (addr - 6) in self.pools

    def sweep(self, entries):
        self.calls, self.copies = [], []
        r = self.reset()
        self.entry = self.base
        pc = 0
        delay = None
        code = self.code
        while pc + 2 <= len(code):
            op = struct.unpack_from('>H', code, pc)[0]
            addr = self.base + pc
            if (addr & ~3) in self.data or addr in self.data_halves:
                pc += 2
                continue
            if delay is None and addr in entries:
                r = self.reset()
                self.entry = addr
            pc += 2
            self.at = addr
            branch = self.step(op, addr, r)
            if delay is not None:
                kind, target = delay
                delay = None
                if kind == 'call':
                    self.calls.append(Call(addr - 2, self.entry, target, [r[4], r[5], r[6], r[7]]))
                    for i in range(8):
                        r[i] = self.fresh()
                elif kind == 'end':
                    r = self.reset()
                    self.entry = addr + 2
            if branch:
                delay = branch

    def step(self, op, addr, r):
        top = op >> 12
        n = (op >> 8) & 15
        m = (op >> 4) & 15
        low = op & 15
        if top == 0xD:
            pool = (addr & ~3) + 4 + (op & 0xFF) * 4
            self.pools.add(pool)
            w = self.word(pool)
            r[n] = const(w) if w is not None else self.fresh()
        elif top == 0x9:
            self.halves.add(addr + 4 + (op & 0xFF) * 2)
            off = addr + 4 + (op & 0xFF) * 2 - self.base
            if 0 <= off <= len(self.code) - 2:
                v = struct.unpack_from('>h', self.code, off)[0]
                r[n] = const(v)
            else:
                r[n] = self.fresh()
        elif top == 0xE:
            r[n] = const((op & 0xFF) - 256 if op & 0x80 else op & 0xFF)
        elif top == 0x7:
            r[n] = r[n].plus((op & 0xFF) - 256 if op & 0x80 else op & 0xFF)
        elif top == 0x6 and low == 3:
            r[n] = r[m]
        elif top == 0x6 and low in (0, 1, 2):
            r[n] = self.load(r, r[m])
        elif top == 0x6 and low in (4, 5, 6):
            r[n] = self.load(r, r[m])
            if n != m:
                r[m] = r[m].plus({4: 1, 5: 2, 6: 4}[low])
        elif top == 0x5:
            r[n] = self.load(r, r[m].plus(low * 4))
        elif top == 0x3 and low == 0xC:
            if r[m].kind == 'const':
                r[n] = r[n].plus(r[m].off)
            elif r[n].kind == 'const':
                r[n] = r[m].plus(r[n].off)
            else:
                r[n] = self.fresh()
        elif op & 0xFF00 == 0xC700:
            r[0] = const((addr & ~3) + 4 + (op & 0xFF) * 4)
        elif top == 0x4 and op & 0xFF == 0x0B:
            return ('call', r[n])
        elif top == 0x4 and op & 0xFF == 0x2B:
            return ('call', r[n])
        elif top == 0xB:
            d = op & 0xFFF
            return ('call', const(addr + 4 + 2 * (d - 0x1000 if d & 0x800 else d)))
        elif op == 0x000B or op == 0x002B:
            return ('end', None)
        elif top == 0x0 and low == 3 and m in (0, 2):
            return ('call', self.fresh())
        elif top == 0x1:
            self.store(r[n].plus(low * 4), r[m])
        elif top == 0x2 and low in (0, 1, 2):
            self.store(r[n], r[m])
        elif top == 0x2 and low in (4, 5, 6):
            r[n] = r[n].plus(-{4: 1, 5: 2, 6: 4}[low])
            self.store(r[n], r[m])
        elif top == 0x4 and low in (2, 3) and m <= 2:
            r[n] = r[n].plus(-4)
        elif top == 0x4 and low in (6, 7) and m <= 2:
            r[n] = r[n].plus(4)
        elif top == 0x0 and low in (4, 5, 6, 7, 8, 9, 0xB):
            pass
        elif top in (0x0, 0x3, 0x4, 0x6):
            r[n] = self.fresh()
        elif top == 0x2 and low in (9, 0xA, 0xB, 0xD):
            r[n] = self.fresh()
        elif top == 0x8 and n in (4, 5):
            r[0] = self.fresh()
        elif top == 0xC and n >= 4:
            r[0] = self.fresh()
        return None


def load_base(code, strings_at):
    """The address a file is loaded at, from the pointers its own code holds
    to the strings in it: the base that the most pointers agree on, if at
    least two do."""
    votes = {}
    starts = set(strings_at)
    if not starts:
        return None
    words = struct.unpack('>%dI' % (len(code) // 4), code[:len(code) // 4 * 4])
    for w in words:
        v = ram_address(w)
        if v is None:
            continue
        for s in starts:
            base = v - s
            if base & 3 == 0 and ram_address(base) is not None:
                votes[base] = votes.get(base, 0) + 1
    if not votes:
        return None
    best = max(votes, key=votes.get)
    return best if votes[best] >= 2 else None


def string_starts(code):
    return [m.start() for m in re.finditer(rb'(?<=\x00)[A-Z0-9_\-%]{4,15}\x00', code)
            if save_name_prefix(c_string(code, m.start()))]


def calls_bup(code):
    return any(struct.pack('>I', p) in code for p in (BUP_VECTOR_POINTER, BUP_VECTOR_POINTER | 0x20000000))


def saturn_product(system_area):
    field = system_area[0x20:0x30]
    if b'\0' in field:
        field = field[:field.index(b'\0')]
    v = field.rfind(b'V')
    if v >= 0:
        field = field[:v]
    return field.decode('latin-1').strip()


def saturn_scan(dest, disc):
    system = open(os.path.join(dest, 'SYSTEM_AREA'), 'rb').read()
    if not system.startswith(b'SEGA SEGASATURN'):
        return None, []
    product = saturn_product(system)
    first_read = struct.unpack_from('>I', system, 0xF0)[0]
    files = []
    for f in disc['files']:
        if f['kept']:
            with open(os.path.join(dest, '%04d_%s' % (f['index'], safe(f['path']))), 'rb') as fh:
                files.append((f['path'], fh.read(), f['index'] == 0 and '/' not in f['path']))
    images = []

    def string_at(address):
        a = ram_address(address)
        for _, base, code in images:
            if a is not None and base <= a < base + len(code):
                return c_string(code, a - base)
        return None

    calls = []
    swept = set()
    wanted = [i for i, (_, code, first) in enumerate(files) if first or calls_bup(code)]
    wrappers, setters = {}, {}
    while wanted:
        for i in wanted:
            swept.add(i)
            path, code, first = files[i]
            base = first_read if first else load_base(code, string_starts(code))
            if base is None:
                continue
            images.append((path, base, code))
            sweep = SH2Sweep(code, base)
            sweep.run()
            calls += [(path, c) for c in sweep.calls + sweep.copies]
        resolve_helpers(calls, wrappers, setters, lambda a: save_name_prefix(string_at(a)) is not None)
        entries = [struct.pack('>I', e) for e in wrappers]
        wanted = [i for i, (_, code, _) in enumerate(files)
                  if i not in swept and any(e in code for e in entries)]

    copies = {}
    for path, c in calls:
        for d, src in effective_copies(c, setters):
            if save_name_prefix(string_at(src)):
                copies.setdefault(value_key(path, c, d), []).append((c.at, src))
    found = {}
    for path, c in calls:
        for off, args in effective_bup(c, wrappers):
            if off != BUP_WRITE:
                continue
            tb = args[1]
            if tb.kind == 'const':
                prefix = save_name_prefix(string_at(tb.off))
                if prefix:
                    found.setdefault(prefix, []).append(
                        '%s 0x%08X: BUP_Write of the BupDir at 0x%08X' % (path, c.at, tb.off))
            for copy_at, src in copies.get(value_key(path, c, tb), []):
                prefix = save_name_prefix(string_at(src))
                if prefix:
                    found.setdefault(prefix, []).append(
                        '%s 0x%08X: 0x%08X copied to the BupDir that BUP_Write at 0x%08X writes'
                        % (path, copy_at, src, c.at))
    return product, sorted(found.items())


def value_key(path, call, v):
    if v.kind == 'arg':
        return (path, call.entry, v.kind, v.base, v.off)
    if v.kind == 'unknown':
        return (path, v.kind, v.base, v.off)
    return (v.kind, v.base, v.off)


def substitute(v, args):
    return args[v.base - 4].plus(v.off) if v.kind == 'arg' else v


def effective_bup(c, wrappers):
    """The BUP calls a call makes: directly, or through a function that
    passes its own arguments on to one."""
    if c.target is None:
        return []
    if c.target.kind == 'bup':
        return [(c.target.off, c.args)]
    if c.target.kind == 'const':
        return [(off, [substitute(v, c.args) for v in spec]) for off, spec in wrappers.get(c.target.off, ())]
    return []


def effective_copies(c, setters):
    """The (destination, string address) pairs a call copies: a call given a
    constant source in R5 and a destination in R4 (strcpy, memcpy, sprintf),
    a store of a value read from a constant address, or a call to a function
    that does either into one of its arguments."""
    out = []
    if c.args[1].kind == 'const':
        out.append((c.args[0], c.args[1].off))
    if c.target is not None and c.target.kind == 'const':
        out += [(substitute(d, c.args), src) for d, src in setters.get(c.target.off, ())]
    return out


def resolve_helpers(calls, wrappers, setters, is_name):
    """Finds the functions that pass one of their own arguments, unchanged,
    to a BUP call (wrappers) or copy a save name into one (setters)."""
    seen = {(e, off, tuple(v.key() for v in a)) for e, specs in wrappers.items() for off, a in specs}
    seen |= {(e, d.key(), src) for e, specs in setters.items() for d, src in specs}
    changed = True
    while changed:
        changed = False
        for _, c in calls:
            for off, args in effective_bup(c, wrappers):
                if any(v.kind == 'arg' for v in args) and all(v.off == 0 for v in args if v.kind == 'arg'):
                    key = (c.entry, off, tuple(v.key() for v in args))
                    if key not in seen:
                        seen.add(key)
                        wrappers.setdefault(c.entry, []).append((off, tuple(args)))
                        changed = True
            for d, src in effective_copies(c, setters):
                if d.kind == 'arg' and d.off == 0 and is_name(src):
                    key = (c.entry, d.key(), src)
                    if key not in seen:
                        seen.add(key)
                        setters.setdefault(c.entry, []).append((d, src))
                        changed = True


# ---------------------------------------------------------------- Sega CD

# bram.def.h (drojaazu/megadev at 6e4f822): the sub CPU's backup RAM calls
# go through the _BURAM vector at 0x5F16 with the function code in d0.
# BRMWRITE is 4; A0 points to the file info: filename[11], a mode byte
# (0x00 normal, 0xFF protected) and a u16 block count.
BRMWRITE = 4
JSR_BURAM = (b'\x4e\xb8\x5f\x16', b'\x4e\xb9\x00\x00\x5f\x16')


def segacd_name(data, off):
    """The 11-byte file name at `off` in a file info, if it is one: a mode
    byte of 0x00 or 0xFF follows it."""
    if off < 0 or off + 12 > len(data) or data[off + 11] not in (0x00, 0xFF):
        return None
    name = data[off:off + 11]
    return name.decode('ascii') if re.fullmatch(rb'[A-Z0-9_\-]{11}', name) else None


def segacd_sweep(data):
    """A pass over every even offset of 68000 code that follows A0, A1 and
    D0 through the few instructions that set up a backup RAM call: lea
    d16(pc), lea d16(An), moveq and move.w/move.l #imm to d0, and the
    (Am)+ to (An)+ moves that copy a name into a buffer. State starts over
    at rts. Returns the BRMWRITE calls with A0's value, and the copies as
    (destination, source) values. A value is ('pc', file offset) or
    ('reg', register, displacement)."""
    writes, copies = [], []
    a, d0 = {}, None
    for i in range(0, len(data) - 1, 2):
        op = struct.unpack_from('>H', data, i)[0]
        if op == 0x4E75:
            a, d0 = {}, None
        elif op & 0xF1FF == 0x41FA and i + 4 <= len(data):
            a[(op >> 9) & 7] = ('pc', i + 2 + struct.unpack_from('>h', data, i + 2)[0])
        elif op & 0xF1F8 == 0x41E8 and i + 4 <= len(data):
            a[(op >> 9) & 7] = ('reg', op & 7, struct.unpack_from('>h', data, i + 2)[0])
        elif op & 0xFF00 == 0x7000:
            d0 = op & 0xFF
        elif op in (0x303C, 0x203C) and i + 4 <= len(data):
            d0 = struct.unpack_from('>H' if op == 0x303C else '>I', data, i + 2)[0]
        elif (op >> 12) in (1, 2, 3) and (op >> 6) & 7 == 3 and (op >> 3) & 7 == 3:
            src, dst = a.get(op & 7), a.get((op >> 9) & 7)
            if src and dst:
                copies.append((dst, src))
        elif any(data.startswith(p, i) for p in JSR_BURAM):
            if d0 == BRMWRITE and 0 in a:
                writes.append((i, a[0]))
            d0 = None
    return writes, copies


def segacd_product(system_area):
    field = system_area[0x182:0x18E]
    if b'\0' in field:
        field = field[:field.index(b'\0')]
    return field.decode('latin-1').strip().replace(' ', '')


def segacd_scan(dest, disc):
    system = open(os.path.join(dest, 'SYSTEM_AREA'), 'rb').read()
    if not system.startswith(b'SEGADISCSYSTEM'):
        return None, []
    product = segacd_product(system)
    sources = [('system area', system)]
    for f in disc['files']:
        if f['kept']:
            with open(os.path.join(dest, '%04d_%s' % (f['index'], safe(f['path']))), 'rb') as fh:
                sources.append((f['path'], fh.read()))
    found = {}
    for path, data in sources:
        if not any(p in data for p in JSR_BURAM):
            continue
        writes, copies = segacd_sweep(data)
        for at, a0 in writes:
            if a0[0] == 'pc':
                name = segacd_name(data, a0[1])
                if name:
                    found.setdefault(name, []).append(
                        '%s 0x%X: BRMWRITE of the file info at 0x%X' % (path, at, a0[1]))
            for dst, src in copies:
                if dst == a0 and src[0] == 'pc':
                    name = segacd_name(data, src[1])
                    if name:
                        found.setdefault(name, []).append(
                            '%s 0x%X: BRMWRITE of the buffer %s that 0x%X is copied to'
                            % (path, at, dst, src[1]))
    return product, sorted(found.items())


SCANNERS = {'saturn': saturn_scan, 'segacd': segacd_scan}


def scan_one(dest):
    with open(os.path.join(dest, 'disc.json')) as f:
        disc = json.load(f)
    product, names = SCANNERS[disc['platform']](dest, disc)
    lines = ['%s\t%s\t%s\t%s' % (disc['platform'], disc['disc'], product, ' '.join(n for n, _ in names))]
    for n, why in names:
        lines += ['#\t%s\t%s' % (n, w) for w in sorted(set(why))]
    return '\n'.join(lines)


def scan(cache):
    """One line per disc: platform, disc, product number and the save names
    it writes, each followed by '#' lines giving the code that shows it."""
    from multiprocessing import Pool
    jobs = []
    for platform in sorted(SCANNERS):
        folder = os.path.join(cache, platform)
        if not os.path.isdir(folder):
            continue
        for name in sorted(os.listdir(folder)):
            dest = os.path.join(folder, name)
            if os.path.exists(os.path.join(dest, 'disc.json')):
                jobs.append(dest)
    with Pool(os.cpu_count() or 2) as pool:
        for text in pool.imap_unordered(scan_one, jobs):
            print(text, flush=True)


def main(argv):
    if len(argv) == 4 and argv[1] == 'extract':
        extract(argv[2], argv[3])
    elif len(argv) == 3 and argv[1] == 'scan':
        scan(argv[2])
    else:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
