# Adapted from TotK Recomp tools/cheats.py @ ae30a61 (MIT, Copyright (c) 2026 Valiantsin Dzerakh).
"""Cheat files to code patch sets: the code cheats of the mods' Atmosphere cheat files become patch sets of the lifted
game.

Lifted code cannot be written to while the game runs, so a cheat that writes instructions into main's .text is turned
into `site` lines (recomp/patches.py) when the game is lifted; the runtime (runtime/cheats.c) switches each cheat's set
from the in-game menu. A cheat that only writes data (heap, main's data, pointer chains, button conditions) needs no
patch: runtime/cheats.c runs it in its cheat VM.

  python tools/cheats.py --exefs <dir> [--mods <mods folder>] [--builtin <folder>] --patches <patch file>
                         --out <patch file> --status <file>

--builtin is the folder of the port's own cheat lists (tools/data/cheats, which runtime/cheats.c embeds): its
<build id>.txt goes first, as the mod "Built-in" (CHEATS_BUILTIN in runtime/cheats.h). The cheat files are <mod>/cheats/<build id>.txt in each folder of --mods (or the Atmosphere places of that folder,
as runtime/cheats.c finds them; the name's case does not matter), the build id the first 8 bytes of main's. Every mod's
file is built, switched on or off: the runtime decides which run. --out gets the --patches file followed by one set
per convertible cheat (`cheat_<hash>`, switch XCX_CHEAT_<HASH>, default off) and its sites. --status gets one line
per cheat, mods by name, cheats in file order, tab separated:

  <name hash> <content hash> <kind> <buttons> <note>

name hash: FNV-1a 32 of "<mod folder name>/<cheat name>" in UTF-8 (a name repeated in one file: name + "#2", "#3" ...),
8 upper-case hex digits, so two mods' cheats of one name are apart; content
hash: the same over the cheat's words, so the runtime sees an edited cheat that was not rebuilt. kind:
  code       instruction writes, a patch set
  key        instruction writes while buttons are held (8 mask / writes / 21 else / the original words / 20): a patch
             set the runtime switches on while the cheat is on and <buttons> (hex HidNpadButton mask) are held
  master     a {master} cheat with instruction writes: a set that is always on
  restore    writes only the original instructions (switching a cheat off restores them): nothing to do
  cave       writes only past main's image, a code cave other cheats branch into: its words go into theirs
  heading    no opcodes (a title or a group label)
  data       no instruction writes: the runtime's cheat VM
  mixed      instruction writes among other opcodes (button conditions, data): the runtime's cheat VM runs it and keeps
             its instruction writes in a shadow of the words it writes, and each state of those words that changes the
             code is a patch set (`cheat_<hash>_<n>`), on while the shadow holds that state. <note>: the words, as
             `<offset>:<initial>` (offsets in main, hex), then per set `#<n>:<value>,<value>...` in the words' order, `*`
             for a word whose value does not decide the set
  unsupported <note> says why
  combo      not a cheat: a combination set of code cheats of one file that replace the same instruction (combine()),
             on while all of them are; its name hash is the set's, <note> the members' name hashes
  clash      not a cheat: two code cheats (of any files) that replace the same instruction where nothing that runs with
             both on does what both do (clashes()), so only one of them can act; the runtime makes them one choice. Its
             name hash is FNV-1a 32 of "<key>+<key>", <note> the two cheats' name hashes, in patch file order
A code cheat that calls or jumps into a code cave it writes (words where main has zeros) gets the cave's body inlined
at the call site (an adrp in it encoded again for the site); a conditional skip of one store in the body (cbz wN, +8; str wN, ...) is dropped. Branches inside
the cave stay branches inside the inlined body (`<word>@<index>` words, recomp/patches.py), and a b or bl out of the
cave as its last word is encoded again for the site.

A cave that adds a constant from a literal load to a stored float (ldr sA, [xB, #o]; ldr sC, <label>; fadd sA, sA,
sC; str sA, [xB, #o]: Moon Jump adds 3.0 to the leader's height) is taken to step once per 30 fps frame, as cheats
written for the console do: the code such a cheat hooks runs a fixed number of times a frame, so above 30 fps it would
push faster. Its constant is multiplied by the patch page's +0x4c, 30 / frame rate (1.0 outside the 60 fps mode,
runtime/frame_rate.c), with the two registers it borrows saved on the stack around the load (pace_words()), so it pushes
at the console's pace at any frame rate. The shape alone decides: a cave of this shape on code that runs once per event
rather than per frame would be scaled too.

Standard library and recomp/ only.
"""
import argparse
import itertools
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'recomp'))
import flags  # noqa: E402
import hook_checks  # noqa: E402
from lifter import Lifter  # noqa: E402
from nso import Nso  # noqa: E402

CAVE_SPACE = 0x1000000   # how far past main's image a cave write may go
BUILTIN = 'Built-in'   # runtime/cheats.h CHEATS_BUILTIN: the name the built-in cheats' hashes take
BASE = 0x7000000000   # main's base in the layout (recomp/layout.py); only pc-relative decoding sees it
NOP = 0xD503201F
RET = 0xD65F03C0


def fnv(data):
    h = 0x811C9DC5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return f'{h:08X}'


def build_id(main):
    """The first 8 bytes of the NSO build id, as cheat files name themselves."""
    return Path(main).read_bytes()[0x40:0x48].hex().upper()


# ---- parsing

class Cheat:
    def __init__(self, name, master, line):
        self.name, self.master, self.line, self.words = name, master, line, []
        self.key = self.kind = self.note = ''
        self.buttons = 0
        self.sites = {}   # {offset: [words]}
        self.states = []   # a mixed cheat's patch sets: [{offset: [words]}], its note says when each is on
        self.writes = {}   # a code cheat's instruction writes {offset: word}, for combine()


def parse(text, mod):
    """Cheats in file order, keyed under the mod folder name; words that are not 8 hex digits are skipped."""
    out = []
    for no, raw in enumerate(text.splitlines(), 1):
        s = raw.strip()
        if len(s) >= 2 and s[0] in '[{' and s[-1] in ']}':
            out.append(Cheat(s[1:-1].strip(), s[0] == '{', no))
        elif out:
            for w in s.split():
                if len(w) == 8:
                    try:
                        out[-1].words.append(int(w, 16))
                    except ValueError:
                        pass
    seen = {}
    for c in out:
        n = seen[c.name] = seen.get(c.name, 0) + 1
        c.key = fnv((f'{mod}/' + (c.name if n == 1 else f'{c.name}#{n}')).encode())
    return out


TITLE = '0100453019AA8000'


def cheat_files(mods, bid):
    """[(mod folder name, cheat file)] of the folders of mods, by name: <mod>/cheats/<bid>.txt or its Atmosphere places
    (runtime/cheats.c, which also takes the first place), the file name in any case."""
    out = []
    for mod in sorted((d for d in mods.iterdir() if d.is_dir()), key=lambda d: d.name) if mods.is_dir() else []:
        for where in ('cheats', f'atmosphere/contents/{TITLE}/cheats', f'contents/{TITLE}/cheats', f'{TITLE}/cheats'):
            folder = mod / where
            if folder.is_dir():
                f = next((p for p in sorted(folder.iterdir()) if p.is_file() and p.name.lower() == f'{bid}.txt'.lower()),
                         None)
                if f:
                    out.append((mod.name, f))
                break
    return out


def ops(words):
    """[(type, [words])] of a cheat; type is the opcode nibble, 0xC0.. for the extended ones. ValueError when the last
    opcode is cut short."""
    out, i = [], 0
    while i < len(words):
        w = words[i]
        t = w >> 28
        width = (w >> 24) & 0xF
        if t in (0, 1):
            n = 4 if width == 8 else 3
        elif t in (2, 8):
            n = 1
        elif t == 3:
            n = 2 if (w >> 24) & 0xF == 0 else 1
        elif t in (4, 6):
            n = 3
        elif t in (5, 7):
            n = 2
        elif t == 9:
            n = 1 + ((2 if width == 8 else 1) if (w >> 8) & 0xF else 0)
        elif t == 0xA:
            n = 2 if (w >> 8) & 0xF in (2, 4, 5) else 1
        elif t == 0xC:   # the lengths of runtime/cheat_vm.c, op_len
            sub, n = (w >> 24) & 0xF, 1
            if sub == 0:   # C0: compare a register; the operand form decides the words
                x = (w >> 8) & 0xF
                n = 2 if x in (0, 2) else (3 if (w >> 20) & 0xF == 8 else 2) if x == 4 else 1
            elif sub == 4:   # C4: begin a keypress conditional with a 64-bit mask
                n = 3
            t = (w >> 24) & 0xFF
        else:
            t = (w >> 20) & 0xFFF
            n = 2 if t == 0xFFF and (w >> 8) & 0xF in (0, 2) else 1   # FFF: log; forms 0 and 2 take an address
        if i + n > len(words):
            raise ValueError(f'opcode {w:08X} is cut short')
        out.append((t, words[i:i + n]))
        i += n
    return out


def _nib(w, i):
    return (w >> (28 - 4 * i)) & 0xF


def _regs(t, w):
    """(read, written): the registers an opcode of runtime/cheat_vm.c run_one reads (as a value, an address or an
    offset) and writes."""
    n = [_nib(w, i) for i in range(8)]
    if t == 0:
        return {n[3]}, set()   # the offset register, added to every store's address
    if t == 1:
        return ({n[5]} if n[4] else set()), set()
    if t == 3:
        return (set(), {n[3]}) if (w >> 24) & 0xF == 0 else ({n[3]}, {n[3]})
    if t == 4:
        return set(), {n[3]}
    if t == 5:
        return ({n[3]} if n[4] == 1 else {n[5]} if n[4] in (2, 3) else set()), {n[3]}
    if t == 6:
        return {n[3]} | ({n[6]} if n[5] else set()), ({n[3]} if n[4] else set())
    if t == 7:
        return {n[3]}, {n[3]}
    if t == 9:
        right = set() if n[5] or n[2] in (7, 9) else {n[6]}   # 7 (not) and 9 (move) ignore the right operand
        return {n[4]} | right, {n[3]}
    if t == 0xA:   # store_addr: form 4 takes no base register (it still steps when n4 says so)
        base = {n[3]} if n[5] != 4 or n[4] else set()
        return {n[2]} | base | ({n[6]} if n[5] == 1 else set()), ({n[3]} if n[4] else set())
    if t == 0xC0:
        x = n[5]
        return {n[4]} | ({n[6]} if x == 5 else {n[7]} if x == 1 else {n[6]} if x == 2 else
                         {n[6], n[7]} if x == 3 else set()), set()
    if t == 0xC1:
        return ({n[5]} if n[6] == 1 else set()), ({n[3]} if n[6] in (0, 3) else set())
    if t == 0xC2:
        mask = {i for i in range(16) if w >> i & 1}
        return (mask if n[2] == 1 else set()), (mask if n[2] in (0, 3) else set())
    if t == 0xC3:
        i = w >> 4 & 0xFF
        return ({w & 0xF} if i >= 0x80 else set()), ({w & 0xF} if i < 0x80 else set())
    if t == 0xFFF:
        x = n[5]
        return ({n[6]} if x in (2, 3, 4) else set()) | ({n[7]} if x in (1, 3) else set()), set()
    return set(), set()


def _clears(t, words):
    """The registers an opcode sets to 0 whatever they held: 400R0000 00000000 00000000, and C1 and C2 in their clear
    form."""
    w = words[0]
    if t == 4 and words[1] == 0 and words[2] == 0:
        return {_nib(w, 3)}
    if t == 0xC1 and _nib(w, 6) == 3:
        return {_nib(w, 3)}
    if t == 0xC2 and _nib(w, 2) == 3:
        return {i for i in range(16) if w >> i & 1}
    return set()


def register_leaks(cheats):
    """[(earlier, later, register)]: a register a cheat can leave set that a later cheat of the same file reads before
    it writes it. The cheats of one file share registers within a run (runtime/cheat_vm.c cheat_run, 12 a second: the
    registers start at 0, then the master codes run, then the switched-on cheats in file order), and an opcode 0 adds
    its offset register to the address: a code write (04000000 ...) after a cheat that left r0 set goes to the wrong
    address and does nothing (Max Funds before Hover, #243). A cheat leaves a register set unless an unconditional
    opcode at its top level clears it after its last write. A later cheat's own write covers the reads after it in the
    same conditional block and the blocks inside it, not those after the block ends or in its Else. Any cheat may be
    on, so every earlier one counts. Not followed: values kept in the saved registers or statics (C1, C2, C3) and
    handed to a later cheat that way, and a loop counter, which a finished loop leaves at 0 but this counts as set."""
    order = [c for c in cheats if c.master] + [c for c in cheats if not c.master]
    left, out, found = {}, [], set()   # left: register -> the earliest cheat that can leave it set
    for c in order:
        try:
            os_ = ops(c.words)
        except ValueError:
            continue
        # written: the registers this cheat wrote on every way to here; entry: the set each open block started with
        written, entry, dirty = set(), [], set()
        for t, words in os_:
            read, wrote = _regs(t, words[0])
            for r in sorted(read - written):
                if r in left and (c.key, r) not in found:   # one finding per register and cheat
                    found.add((c.key, r))
                    out.append((left[r], c, r))
            written |= wrote
            dirty |= wrote
            if not entry:
                dirty -= _clears(t, words)
            if t in (1, 8, 0xC0, 0xC4):
                entry.append(set(written))
            elif t == 2 and entry:
                if _nib(words[0], 1) == 1:   # Else: back to what held when the block began
                    written = set(entry[-1])
                else:                         # End: the block's writes may not have run
                    written = entry.pop()
        for r in dirty:
            left.setdefault(r, c)
    return out


VM_TYPES = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xA, 0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xFF0, 0xFF1, 0xFFF}


def vm_ok(o):
    """None when runtime/cheats.c runs the opcode, else why not."""
    t, w = o
    if t not in VM_TYPES:
        return f'opcode {w[0]:08X} is not supported'
    if t == 5 and (w[0] >> 12) & 0xF > 1:
        return f'opcode {w[0]:08X} (load from a register offset) is not supported'
    if t == 0xA and (w[0] >> 8) & 0xF > 5:
        return f'opcode {w[0]:08X} is not supported'
    if t in (0, 1, 5, 6, 7, 9, 0xA) and (w[0] >> 24) & 0xF not in (1, 2, 4, 8):
        return f'opcode {w[0]:08X} has a bad width'
    return None


# ---- instruction writes

class Main:
    def __init__(self, path):
        n = Nso(str(path))
        self.image = bytes(n.image)
        n.image = self.image   # one copy of the image
        self.nso = n
        self.text = n.text   # (offset, size)
        self.code_end = n.rodata[0]   # .text and its padding up to .rodata, where code caves go
        self.lifter = Lifter(BASE, 'c')

    def in_text(self, off):
        return self.text[0] <= off < self.text[0] + self.text[1] and off % 4 == 0

    def beyond(self, off):
        """Past main's image, where cheats for this game keep their code caves (main + 0x4B17B70 for the 1.0.2 set):
        never run here, so read as zeros."""
        return len(self.image) <= off < len(self.image) + CAVE_SPACE and off % 4 == 0

    def in_code(self, off):
        return self.text[0] <= off < self.code_end and off % 4 == 0

    def word(self, off):
        return struct.unpack_from('<I', self.image, off)[0] if off + 4 <= len(self.image) else 0

    def lift(self, w, off):
        return self.lifter.lift(w, BASE + off)

    def effect(self, w, off):
        ins = self.lift(w, off)
        if ins.kind == 'op':
            return flags.effect(ins.code or '')
        if ins.kind == 'bcond':
            return flags.effect(ins.cond)
        return (False, None)


def code_writes(main, o, caves=()):
    """{offset: word} of an opcode 0 into main's code (.text and its padding; 4 or 8 bytes, no offset register in
    use), past main's image or into caves (own_caves), None for any other opcode; ValueError for a write into the code
    the patch cannot express."""
    t, w = o
    if t != 0 or (w[0] >> 20) & 0xF != 0:
        return None
    width = (w[0] >> 24) & 0xF
    off = ((w[0] & 0xFF) << 32) | w[1]
    if not (main.in_code(off - off % 4) or main.beyond(off - off % 4) or off - off % 4 in caves):
        return None
    if width == 4 and off % 4 == 0:
        return {off: w[2]}
    if width == 8 and off % 4 == 0:
        return {off: w[3], off + 4: w[2]}
    raise ValueError(f'a {width}-byte write into the code at main+{off:X}')


def own_caves(main, os_):
    """The words of main's image past its code (its read-only data, mostly) that a cheat writes as a code cave: the
    target of a b / bl the cheat itself writes into the code, the written words that follow it up to a b, br or ret,
    the written words a branch among them reaches and the constants its literal loads read. Most cheats keep their
    caves past main's image (Main.beyond); a weapon editor made with a spreadsheet keeps it at main+1744DA0 (#681). The
    game never runs those words, so the cave's words go to the branch's site like any other cave's (convert), and the
    cheat's other writes to the data stay data."""
    raw = {}
    for t, w in os_:
        if t == 0 and (w[0] >> 20) & 0xF == 0:
            width, off = (w[0] >> 24) & 0xF, ((w[0] & 0xFF) << 32) | w[1]
            if off % 4 == 0 and width == 4:
                raw[off] = w[2]
            elif off % 4 == 0 and width == 8:
                raw.update({off: w[3], off + 4: w[2]})
    data = {a for a in raw if a < len(main.image) and not main.in_code(a)}
    work = [b[1] for a, x in raw.items() if main.in_code(a) for b in [branch(x, a)] if b and b[1] in data]
    caves = set()
    while work:
        a = work.pop()
        while a in data and a not in caves:
            caves.add(a)
            x = raw[a]
            if x & 0x3B000000 == 0x18000000:   # a literal load: its constant, 4 or 8 bytes (ldr x / d)
                at = a + ((((x >> 5) & 0x7FFFF) ^ 0x40000) - 0x40000) * 4
                caves.update(k for k in (at, at + 4)[:1 + (x >> 30 == 1)] if k in data)
            t = local_target(x, a)
            if t is not None:
                work.append(t)
            # b, br, ret: no fall through, so what follows is not this cave's code
            if x & 0xFC000000 == 0x14000000 or x & 0xFFFFFC1F in (0xD61F0000, 0xD65F0000):
                break
            a += 4
    return caves


def branch(w, off):
    """(kind, target offset) of a b / bl word at off, else None."""
    if w & 0x7C000000 == 0x14000000:
        return ('bl' if w >> 31 else 'b', off + ((((w & 0x3FFFFFF) ^ 0x2000000) - 0x2000000) << 2))
    return None


def local_target(w, off):
    """Target of a b, b.cond, cbz / cbnz or tbz / tbnz at off, else None (bl: None)."""
    if w & 0xFC000000 == 0x14000000:
        return off + ((((w & 0x3FFFFFF) ^ 0x2000000) - 0x2000000) << 2)
    if w & 0xFF000010 == 0x54000000 or w & 0x7E000000 == 0x34000000:
        return off + ((((w >> 5) & 0x7FFFF) ^ 0x40000) - 0x40000 << 2)
    if w & 0x7E000000 == 0x36000000:
        return off + ((((w >> 5) & 0x3FFF) ^ 0x2000) - 0x2000 << 2)
    return None


def pc_relative(w):
    """adr / adrp, a literal load, or any branch: wrong once moved to another address."""
    return (w & 0x1F000000 == 0x10000000 or w & 0x3B000000 == 0x18000000 or w & 0x7C000000 == 0x14000000
            or w & 0xFE000000 in (0x54000000, 0x34000000, 0x36000000, 0xB4000000, 0xB6000000)
            or w & 0xFE000000 == 0xD6000000)


def skip_store(body, i):
    """body[i] is cbz / cbnz wN / xN, +8 and body[i + 1] a str of that register: the skip can go (the cheat stores
    only when the value is non-zero)."""
    w = body[i]
    if w & 0x7E000000 != 0x34000000 or (w >> 5) & 0x7FFFF != 2 or i + 1 >= len(body):
        return False
    s = body[i + 1]
    return s & 0x3B400000 == 0x39000000 and s & 0x1F == w & 0x1F   # str (unsigned offset), same Rt


def fmov_imm8(bits, double):
    """The imm8 of fmov s / d, #imm for the float with these bits, None when it has none."""
    import math
    v = struct.unpack('<d' if double else '<f', struct.pack('<Q' if double else '<I', bits))[0]
    for imm8 in range(256):
        sign, b, cd, frac = imm8 >> 7, imm8 >> 6 & 1, imm8 >> 4 & 3, imm8 & 0xF
        x = (-1) ** sign * (1 + frac / 16) * 2.0 ** (((b ^ 1) << 2 | cd) - 3)
        if x == v and not math.isnan(v):
            return imm8
    return None


def literal(x, a, writes, main):
    """The words that put a literal load's constant (ldr w / x / s / d, <label>, the label a cave word) into its
    register without reading memory; None when x is no literal load. ValueError when the constant cannot be built.
    A word the cheat does not write holds main's own (zeros past main's image)."""
    if x & 0x3B000000 != 0x18000000:
        return None
    opc, simd, rt = x >> 30, x >> 26 & 1, x & 0x1F
    at = a + ((((x >> 5) & 0x7FFFF) ^ 0x40000) - 0x40000) * 4
    lo, hi = writes.get(at, main.word(at)), writes.get(at + 4, main.word(at + 4))
    if simd and opc in (0, 1):
        bits = lo if opc == 0 else hi << 32 | lo
        if bits == 0:
            return [(0x9E6703E0 if opc else 0x1E2703E0) | rt]   # fmov s / d, wzr / xzr
        fadd = (0x1E602800 if opc else 0x1E202800) | rt << 16 | rt << 5 | rt   # fadd rt, rt, rt: doubles it
        v = struct.unpack('<d' if opc else '<f', struct.pack('<Q' if opc else '<I', bits))[0]
        for k in range(16):   # fmov's range is 0.125 .. 31; a larger constant is a smaller one doubled k times
            raw = struct.unpack('<Q' if opc else '<I', struct.pack('<d' if opc else '<f', v / 2 ** k))[0]
            imm8 = fmov_imm8(raw, opc == 1)
            if imm8 is not None:
                return [(0x1E601000 if opc else 0x1E201000) | imm8 << 13 | rt] + [fadd] * k
        raise ValueError(f'the code cave loads a float at main+{at:X} that fmov cannot make')
    if not simd and opc in (0, 1):
        v, n = (lo, 2) if opc == 0 else (hi << 32 | lo, 4)
        sf = opc << 31
        out = [sf | 0x52800000 | (v & 0xFFFF) << 5 | rt]   # movz
        out += [sf | 0x72800000 | k << 21 | (v >> 16 * k & 0xFFFF) << 5 | rt for k in range(1, n) if v >> 16 * k & 0xFFFF]
        return out
    raise ValueError(f'the code cave has a literal load {x:08X} that cannot be rebuilt')


STEP = 0x4C   # the patch page's 30 / frame rate (recomp/patches.py @page, runtime/frame_rate.c)


def per_frame_add(words, i):
    """Whether words[i], a literal load of a float (ldr sC, <label>), is the step of a stored float the cave adds it to
    each run: fadd sA, sA, sC (either order, sA not sC) within the next three words, right before str sA, [xB, #o],
    where sA last got its value from ldr sA, [xB, #o]. sC must not be written in between. A word that may write sA or sC
    and is not one of these (any word whose first register field names it, but a str) ends the match: an unclear cave
    keeps its constant."""
    def writes(w, r):
        return w & 0x1F == r and w & 0xFFC00000 != 0xBD000000   # not str s
    x = words[i]
    if x & 0xFF000000 != 0x1C000000:   # ldr s, literal
        return False
    c = x & 0x1F
    for j in range(i + 1, min(i + 4, len(words) - 1)):
        w = words[j]
        if w & 0xFFE0FC00 == 0x1E202800:   # fadd s
            d, n, m = w & 0x1F, w >> 5 & 0x1F, w >> 16 & 0x1F
            if d == c or (n, m) not in ((d, c), (c, d)):
                return False
            st = words[j + 1]
            if st & 0xFFC0001F != 0xBD000000 | d:   # str sA, [xB, #o]
                return False
            ld = 0xBD400000 | (st & 0x3FFFE0) | d   # ldr sA, [xB, #o]
            last = next((words[k] for k in range(j - 1, -1, -1) if k != i and writes(words[k], d)), None)
            return last == ld
        if writes(w, c):
            return False
    return False


def pace_words(c, d):
    """The words that multiply sC by the patch page's 30 / frame rate, keeping every other register: a vector register
    (the lowest of v16-v18 that is neither sC nor sA = d) and x9, saved whole below sp and loaded back."""
    t = next(r for r in (16, 17, 18) if r not in (c, d))
    return [0x3C9E0FE0 | t,              # str qT, [sp, #-32]!
            0xF9000BE9,                  # str x9, [sp, #16]
            '@page:x9',                  # adrp x9, <patch page>
            0xBD400120 | STEP // 4 << 10 | t,   # ldr sT, [x9, #0x4c]
            0x1E200800 | t << 16 | c << 5 | c,  # fmul sC, sC, sT
            0xF9400BE9,                  # ldr x9, [sp, #16]
            0x3CC207E0 | t]              # ldr qT, [sp], #32


def cave_body(writes, caves, start, back, call):
    """([(address, word)], exits) of the cave entered at start: the words that run, followed through its branches
    inside the cave, in address order (so a word that falls through is followed by the next one); exits: the addresses
    of the words that leave it, its ret (call) or a b to back."""
    seen, exits, work = set(), set(), [start]
    while work:
        a = work.pop()
        while a not in seen:
            if a not in caves:
                raise ValueError(f'the cheat branches to main+{a:X}, which it does not write')
            seen.add(a)
            if len(seen) > 64:
                raise ValueError('a code cave of more than 64 instructions')
            w = writes[a]
            b = branch(w, a)
            if (call and w == RET) or (not call and b and b[0] == 'b' and b[1] == back):
                exits.add(a)
                break
            t = local_target(w, a)
            if t is not None and t in caves:
                work.append(t)
                if w & 0xFC000000 == 0x14000000:   # b: no fall through
                    break
            elif b and b[0] == 'b' or w & 0xFFFFFC1F in (0xD61F0000, 0xD65F0000):   # b, br, ret elsewhere: convert()
                break
            a += 4
    return sorted((a, writes[a]) for a in seen), exits


def convert(main, writes, shared=None):
    """{offset: [replacement words]} of a set of instruction writes; ValueError when it cannot. shared: cave words
    other cheats of the file always write (the "must be on" ones), under the cheat's own."""
    own = writes
    writes = dict(shared or {})
    writes.update(own)
    caves = {a for a in writes if main.word(a) == 0 or not main.in_code(a)}   # past the code: own_caves, beyond
    sites = {}
    for a, w in sorted(own.items()):
        if a in caves or w == main.word(a):
            continue
        if not main.in_text(a):
            raise ValueError(f'main+{a:X} is past the end of the code')
        b = branch(w, a)
        local = False
        if b and b[1] not in caves and not main.in_text(b[1]):
            # past main's code: no game function there, and the cheat writes no cave to build in there (rt_dispatch
            # would stop)
            raise ValueError(f'the cheat branches to main+{b[1]:X}, outside the code, which it does not write')
        if b and b[1] in caves:
            # the cave's body in place of the site; its branches inside it become <word>@<index> (recomp/patches.py),
            # one to its end (the ret of a bl cave, the b back of a b cave) goes on past the site
            body, exits = cave_body(writes, caves, b[1], a + 4, b[0] == 'bl')
            if body and body[-1][0] in exits:
                body = body[:-1]   # the last exit: falling off the end does the same
            inside = {at for at, _ in body}
            out, index, END = [], {}, -1
            words = [x for _, x in body]
            for i, (at, x) in enumerate(body):
                index[at] = len(out)
                if skip_store(words, i):
                    continue
                if at in exits:   # on past the site
                    out.append(('to', 0x14000000, END))
                    continue
                lit = literal(x, at, writes, main)
                if lit is not None:
                    out += lit
                    if per_frame_add(words, i):
                        j = next(k for k in range(i + 1, len(words)) if words[k] & 0xFFE0FC00 == 0x1E202800)
                        out += pace_words(x & 0x1F, words[j] & 0x1F)
                    continue
                t = local_target(x, at)
                if t is not None and (t in inside or t in exits):
                    out.append(('to', x, t if t in inside else END))
                    continue
                if i == len(body) - 1 and branch(x, at):
                    # a b / bl out of the cave as its last word: encoded again for the site's address
                    to = branch(x, at)[1]
                    if not main.in_text(to):
                        # A target past main's code is an address of the build the cheat was written for. A cave
                        # that ends by calling it in place of the bl it replaced runs that bl: the original's target
                        # is this build's address of the function (a cheat for 1.0.2 calls main+1741E60, which
                        # 2.0.0 has at main+1732120).
                        orig = branch(main.word(a), a)
                        if not (orig and orig[0] == 'bl' == branch(x, at)[0]):
                            raise ValueError(f'the code cave at main+{b[1]:X} branches to main+{to:X}, outside the '
                                             'code of this version of the game')
                        to = orig[1]
                    out.append(x & 0xFC000000 | ((to - a) >> 2) & 0x3FFFFFF)
                    continue
                if x & 0x9F000000 == 0x90000000:   # adrp: the same page, from the site
                    imm = ((x >> 3 & 0x1FFFFC | x >> 29 & 3) ^ 0x100000) - 0x100000
                    page = (at >> 12) + imm - (a >> 12)
                    out.append(x & 0x9F00001F | (page & 3) << 29 | (page >> 2 & 0x7FFFF) << 5)
                    continue
                if pc_relative(x):
                    raise ValueError(f'the code cave at main+{b[1]:X} has a pc-relative instruction ({x:08X}) or '
                                     'a branch out of it')
                out.append(x)
            index[END] = len(out)
            out = [('to', x[1], index[x[2]]) if isinstance(x, tuple) else x for x in out]
            local = any(isinstance(x, tuple) for x in out)
            repl = out or [NOP]
        else:
            repl = [w]
        orig = main.word(a)
        kind = main.lift(orig, a).kind
        if kind not in ('op', 'bl', 'b', 'bcond'):
            raise ValueError(f'main+{a:X} is a {kind}, which a patch cannot replace')
        tail = repl[-1]
        last = main.lift(tail[1] if isinstance(tail, tuple) else tail, a).kind
        if last not in ('op', 'bl', 'b', 'bcond', 'ret'):
            raise ValueError(f'main+{a:X} gets a {last}')
        if local:
            # recomp/gen.py lifts the cave on c->nzcv, as the guest keeps flags, and carries the function's flags
            # through it where the original instruction or the cave's last branch uses them (Emitter.packed)
            if last == 'bl' and main.effect(orig, a) != (False, None):
                raise ValueError(f'main+{a:X}: the code cave ends in a call in place of an instruction that uses '
                                 'the CPU flags')
            sites[a] = repl
            continue
        want = main.effect(orig, a)[1]
        got = [e[1] for e in (main.effect(x, a) for x in repl if not isinstance(x, str)) if e[1]]
        if (got[0] if got else None) != want or len(got) > 1:
            # a nop over adds / subs Rd, Rd, #imm: subtract 0 instead, the flags still written and Rd unchanged
            if repl == [NOP] and orig & 0x1F000000 == 0x11000000 and orig & 0x20000000 and \
                    orig & 0x1F == (orig >> 5) & 0x1F:
                repl = [orig & ~0x003FFC00]
            else:
                raise ValueError(f'main+{a:X}: the cheat changes the CPU flags differently from the game')
        sites[a] = repl
    return sites


def cave_words(main, cheats):
    """{offset: word} the cave-only cheats of the files write past main's image ("MUST BE ON"), in file order."""
    out = {}
    for c in cheats:
        try:
            cw = [code_writes(main, o) for o in ops(c.words)]
        except ValueError:
            continue
        writes = {k: v for x in cw if x for k, v in x.items()}
        if writes and all(x is not None for x in cw) and all(main.beyond(a) for a in writes):
            out.update(writes)
    return out


def classify(main, c, shared=None):
    try:
        os_ = ops(c.words)
    except ValueError as e:
        c.kind, c.note = 'unsupported', str(e)
        return
    os_ = [o for o in os_ if not (o[0] == 2 and len(os_) == 1)]   # [Link] 20000000: a label
    if all(o[0] in (0xFF0, 0xFF1) for o in os_):   # a note between cheats, pause / resume only
        os_ = []
    if not os_:
        c.kind = 'heading'
        return
    extra = own_caves(main, os_)
    cave = lambda a: main.beyond(a) or a in extra  # noqa: E731
    try:
        cw = [code_writes(main, o, extra) for o in os_]
    except ValueError as e:
        c.kind, c.note = 'unsupported', str(e)
        return
    if not any(x is not None for x in cw):
        bad = next((r for r in map(vm_ok, os_) if r), None)
        c.kind, c.note = ('unsupported', bad) if bad else ('data', '')
        return
    try:
        if all(x is not None for x in cw):
            writes = {k: v for x in cw for k, v in x.items()}
            if all(cave(a) for a in writes):
                c.kind = 'cave'   # only fills a code cave: the cheats that branch there take its words
                return
            if all(main.word(a) == w for a, w in writes.items()):
                c.kind = 'restore'
                return
            stray = sorted(a for a, w in writes.items() if main.word(a) != w and not cave(a))
            if c.master and len(stray) * 10 <= len(writes):
                # a master code that restores the original code but for a few words: those are another cheat's value or
                # an instruction this build changed, and a master set is always on, so they are left out
                c.kind, c.note = 'restore', 'left out, as not the original here: ' + ', '.join(f'main+{a:X}' for a in stray)
                return
            c.sites, c.kind = convert(main, writes, shared), 'master' if c.master else 'code'
            c.writes = writes
            return
        # 8 mask, writes, 21000000, the original words, 20000000
        t = [o[0] for o in os_]
        els = next((i for i, o in enumerate(os_) if o[0] == 2 and (o[1][0] >> 24) & 0xF == 1), -1)
        if (t[0] == 8 and t[-1] == 2 and (os_[-1][1][0] >> 24) & 0xF == 0 and els > 1
                and all(x is not None for x in cw[1:els] + cw[els + 1:-1])):
            on = {k: v for x in cw[1:els] for k, v in x.items()}
            off = {k: v for x in cw[els + 1:-1] for k, v in x.items()}
            if set(off) == set(on) and all(main.word(a) == w for a, w in off.items()):
                c.sites, c.kind, c.buttons = convert(main, on, shared), 'key', os_[0][1][0] & 0x0FFFFFFF
                return
        # the original words, 8 mask, writes, 20000000: the same switch, written restore-first
        k8 = next((i for i, x in enumerate(t) if x == 8), -1)
        if (k8 > 0 and t[-1] == 2 and (os_[-1][1][0] >> 24) & 0xF == 0 and t.count(8) == 1 and 2 not in t[:-1]
                and all(x is not None for x in cw[:k8] + cw[k8 + 1:-1])):
            off = {k: v for x in cw[:k8] for k, v in x.items()}
            on = {k: v for x in cw[k8 + 1:-1] for k, v in x.items()}
            if set(off) == {a for a in on if not cave(a)} and all(main.word(a) == w for a, w in off.items()):
                c.sites, c.kind, c.buttons = convert(main, on, shared), 'key', os_[k8][1][0] & 0x0FFFFFFF
                return
        mixed(main, c, os_, cw, shared, cave)
    except ValueError as e:
        c.kind, c.note, c.sites = 'unsupported', str(e), {}


MAX_STATES = 256


def mixed(main, c, os_, cw, shared, cave=None):
    """A cheat whose instruction writes sit among other opcodes: the runtime's VM runs it, its instruction writes
    going to a shadow (runtime/cheats.c), and every state of the written words that changes the code gets a patch set.
    A word written with one value only in a code cave counts as written: a cave is filled with the branch into it, in
    one pass of the VM, so it holds that value whenever the code reaches it. cave: whether a word is a code cave
    (Main.beyond, or one of own_caves)."""
    cave = cave or main.beyond
    bad = next((r for o, x in zip(os_, cw) if x is None for r in [vm_ok(o)] if r), None)
    if bad:
        raise ValueError(bad)
    values = {}
    for x in cw:
        for a, w in (x or {}).items():
            values.setdefault(a, [])
            if w not in values[a]:
                values[a].append(w)
    words = sorted(values)
    init = {a: shared.get(a, main.word(a)) for a in words}
    fixed = {a for a in words if cave(a) and len(values[a]) == 1}
    vary = [a for a in words if a not in fixed]
    cands = [[init[a]] + [w for w in values[a] if w != init[a]] for a in vary]
    n = 1
    for x in cands:
        n *= len(x)
    if n > MAX_STATES:
        raise ValueError(f'its instruction writes have {n} states, more than {MAX_STATES}')
    sets, table, err = [], [], None
    for k in range(n):
        state, q = {}, k
        for a, x in zip(vary, cands):
            state[a] = x[q % len(x)]
            q //= len(x)
        writes = {a: values[a][0] for a in fixed}
        writes.update({a: w for a, w in state.items() if not (cave(a) and w == main.word(a))})   # not written yet
        if all(w == main.word(a) for a, w in writes.items() if not cave(a)):
            continue   # the game's own code: no set
        try:
            sites = convert(main, writes, shared)
        except ValueError as e:
            err = err or e   # a state the cheat does not reach (a branch into a cave word not written yet)
            continue
        if sites not in sets:
            sets.append(sites)
        table.append((sets.index(sites), state))
    if not sets:
        raise err or ValueError('it writes no instruction that changes the code')
    c.kind, c.states = 'mixed', sets
    c.note = ' '.join(f'{a:X}:{init[a]:X}' for a in words) + ' ' + ' '.join(
        f'#{k + 1}:' + ','.join(f'{st[a]:X}' if a in st else '*' for a in words) for k, st in table)


def leave_out_refused(c):
    """A cheat that changes an instruction one of the port's hooks needs: gen.py would refuse its patch, and Setup would
    then build the game without any code cheat. It alone becomes unsupported, with the reason."""
    why = hook_checks.refusal({a for group in (c.sites, *c.states) for a in group})
    if why:
        c.kind, c.note, c.buttons = 'unsupported', f'it changes code the port itself hooks ({why})', 0
        c.sites, c.states, c.writes = {}, [], {}


MAX_SHARERS = 8   # code cheats of one file at one site that combine() tries every subset of


def combine(main, cheats, shared):
    """[(key, [member cheats], offset, words)]: the combination sets of code cheats of one file that replace the same
    instruction. Only one alternative of a site runs (the first switched-on one in the patch file), so of two cheats
    that branch into one code cave there, such as Infinite HP and Infinite TP (each fills in its own store of the cave),
    only the first would act. A combination is the cave with the writes of all its members, on while they all are; the
    runtime switches it (runtime/cheats.c apply_sets). Members whose writes disagree on a word don't combine (Damage
    Dealt x4 and x16), and a combination is left out where the alternative that runs without it has the same words.
    The list is in the order the sites need: larger combinations first."""
    at = {}
    for c in cheats:
        if c.kind == 'code':
            for a in c.sites:
                at.setdefault(a, []).append(c)
    out = []
    for a, users in sorted(at.items()):
        users = users[:MAX_SHARERS]
        made = []   # (members, words), by size
        for size in range(2, len(users) + 1):
            for group in itertools.combinations(users, size):
                writes = {}
                if any(writes.setdefault(o, w) != w for c in group for o, w in c.writes.items()):
                    continue
                try:
                    words = convert(main, writes, shared).get(a)
                except ValueError:
                    continue
                if words is None:
                    continue
                inner = [m for m in made if set(m[0]) < set(group)]
                runs = max(inner, key=lambda m: len(m[0]))[1] if inner else group[0].sites[a]
                if words != runs:
                    made.append((group, words))
        for group, words in sorted(made, key=lambda m: -len(m[0])):
            out.append((fnv(('+'.join(c.key for c in group) + f'@{a:X}').encode()), list(group), a, words))
    return out


def clashes(main, cheats, combos, shared=None):
    """[(a, b)]: the pairs of code cheats, a before b in the patch file, that cannot act together. A site runs only
    its first switched-on alternative, so where two cheats replace one instruction and nothing that runs with both
    on does what both do, one of them silently does nothing: Damage Dealt x4 and One-Hit Kill (their caves set one
    word to different values), or the steps of one cheat such as EXP x5 and EXP x10. A pair is fine at a site where
    both have the same words, where a combination of the two of them runs (combine(); a larger one needs a third
    cheat on), or where the first one's words already do what both do (Infinite HP and Damage Dealt x4 share a
    branch into the cave, whose rest Infinite HP fills in). Cheats of different files count too: their sites share
    the patch file. The runtime lets only one of a pair be on (runtime/cheats.c clash_off). combos: combine()'s
    lists, all files."""
    both = [(a, {c.key for c in members}) for _, members, a, _ in combos]
    code = [c for c in cheats if c.kind == 'code']
    out = []
    for i, x in enumerate(code):
        for y in code[i + 1:]:
            for a in sorted(x.sites.keys() & y.sites.keys()):
                if x.sites[a] == y.sites[a] or any(site == a and keys == {x.key, y.key} for site, keys in both):
                    continue
                writes = dict(x.writes)
                if any(writes.setdefault(o, w) != w for o, w in y.writes.items()):
                    out.append((x, y))
                    break
                try:
                    words = convert(main, writes, shared).get(a)
                except ValueError:
                    words = None
                if words != x.sites[a]:
                    out.append((x, y))
                    break
    return out


def site_line(name, main, a, repl):
    words = ' '.join(f'{w[1]:08x}@{w[2]}' if isinstance(w, tuple) else w if isinstance(w, str) else f'{w:08x}'
                     for w in repl)
    return f'site {name} main {a:x} {main.word(a):08x} {words}'


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--exefs', type=Path, required=True)
    ap.add_argument('--mods', type=Path, help='the mods folder, omitted for built-in cheats only')
    ap.add_argument('--builtin', type=Path, help='the folder of the built-in cheat lists (tools/data/cheats)')
    ap.add_argument('--patches', type=Path, required=True, help='the game version\'s patch file')
    ap.add_argument('--out', type=Path, required=True, help='the patch file with the cheats added')
    ap.add_argument('--status', type=Path, required=True)
    args = ap.parse_args()
    sys.stdout.reconfigure(errors='replace')   # cheat names in a console without their characters
    m = Main(args.exefs / 'main')
    text = args.patches.read_text()
    bid = build_id(args.exefs / 'main')
    own = args.builtin / f'{bid}.txt' if args.builtin else None
    files = ([(BUILTIN, own)] if own and own.is_file() else []) + (cheat_files(args.mods, bid) if args.mods else [])
    per_file = [parse(f.read_text(encoding='utf-8-sig', errors='replace'), mod) for mod, f in files]
    cheats = [c for file in per_file for c in file]
    shared = cave_words(m, cheats)
    sets, sites, status = [], [], []
    for c in cheats:
        classify(m, c, shared)
        if bid == hook_checks.BUILD[:16].upper():   # Setup's one build, and the only one that gets the hooks
            leave_out_refused(c)
        label = c.name.encode('ascii', 'replace').decode()   # recomp/patches.py reads the file as ASCII
        groups = [('', c.sites)] if c.sites else [(f'_{k + 1}', st) for k, st in enumerate(c.states)]
        for suffix, group in groups:
            name = f'cheat_{c.key.lower()}{suffix}'
            sets.append(f'set {name} XCX_CHEAT_{c.key}{suffix.upper()} {1 if c.kind == "master" else 0}   # {label}')
            for a, repl in sorted(group.items()):
                sites.append(site_line(name, m, a, repl))
        content = fnv(' '.join(f'{w:08X}' for w in c.words).encode())
        note = c.note.replace('\t', ' ')
        status.append(f'{c.key}\t{content}\t{c.kind}\t{c.buttons:X}\t{note}')
        print(f'cheats: {c.kind:11} {c.name}' + (f' ({note})' if note else ''))
    # combinations go first: a site runs its first switched-on alternative
    combos = [x for file in per_file for x in combine(m, file, shared)]
    for key, members, a, repl in combos:
        name = f'cheat_{key.lower()}'
        sets.append(f'set {name} XCX_CHEAT_{key} 0   # combination at main+{a:X}: '
                    + ', '.join(c.name.encode('ascii', 'replace').decode() for c in members))
        status.append(f'{key}\t{key}\tcombo\t0\t' + ' '.join(c.key for c in members))
    sites[:0] = [site_line(f'cheat_{key.lower()}', m, a, repl) for key, _, a, repl in combos]
    if combos:
        print(f'cheats: {len(combos)} combinations of cheats that replace the same instruction')
    pairs = clashes(m, cheats, combos, shared)
    for a, b in pairs:
        key = fnv(f'{a.key}+{b.key}'.encode())
        status.append(f'{key}\t{key}\tclash\t0\t{a.key} {b.key}')
    if pairs:
        print(f'cheats: {len(pairs)} pairs of cheats that cannot act together (one choice in the menu)')
    if sets:
        text += ('\n# Cheats of the mods folder (tools/cheats.py)\n' + '\n'.join(sets) + '\n' + '\n'.join(sites) + '\n')
    args.out.write_text(text)
    args.status.parent.mkdir(parents=True, exist_ok=True)
    args.status.write_text('\n'.join(status) + ('\n' if status else ''), encoding='utf-8')
    kinds = {}
    for c in cheats:
        kinds[c.kind] = kinds.get(c.kind, 0) + 1
    print(f'cheats: {len(cheats)} in {len(files)} files ({", ".join(mod for mod, _ in files) or "none"}): '
          + ', '.join(f'{n} {k}' for k, n in sorted(kinds.items())) + f'; {len(sites)} sites')


if __name__ == '__main__':
    main()
