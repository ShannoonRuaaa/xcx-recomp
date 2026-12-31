# Adapted from LAS Recomp tools/gen.py @ da35b83 (MIT, Copyright (c) 2026 Peiikai).
"""Generate C for the ExeFS modules: function discovery, then parallel emission into chunked C files.

Usage: gen.py --exefs build/extracted/upd/exefs --out generated/upd [--modules main,subsdk0,sdk] [--jobs N]
              [--limit N] [--chunk-fns N] [--chunk-bytes B] [--big-fn B] [--patches FILE] [--emit-cache]

Output, under --out:
  layout.h, layout.json        module bases (recomp/layout.py)
  <mod>/<mod>_NNNN.c           one `void f_<addr>(Cpu *c)` per guest function, about --chunk-bytes of C per file
  <mod>/<mod>_table.c          sorted <mod>_fn_addrs[] / <mod>_fn_ptrs[] / <mod>_fn_count for rt_dispatch
  <mod>/manifest.json          chunk list, function count, statistics and timings
  patches.h                    code patch sets for the runtime (recomp/patches.py; no sets without --patches)
  <mod>/.emit-cache.json       with --emit-cache: a key and the statistics per chunk, to skip unchanged chunks

Function discovery runs in this process, vectorised over the module's .text words. Function starts are the module
seeds (.eh_frame_hdr, exported FUNC symbols, RELATIVE relocation targets), every BL target, and code addresses
materialised by ADR or ADRP+ADD (except an ADR that anchors a jump table: one with a `br` in the next 16
instructions, or one an ADD register form uses as its base right after). A function is [start, next start). A direct branch whose target lies outside its
function makes the target a new start, until no new start appears.

Emission runs in worker processes, one chunk per task. Each worker loads the modules itself, lifts one function at a
time and resolves its jump tables (recomp/jumptables.py), so memory per worker does not grow with the module.
Chunks are sized from a per-instruction estimate of the C they produce, so their names and contents only depend on
the input; a chunk whose text did not change is not rewritten and keeps its mtime.

Workers default to one per core, at most as many as fit the memory a new process can commit (worker_budget()). A
worker that runs out of memory makes the run retry the chunks left with half the workers; out of memory with one
worker, the run exits with EXIT_MEMORY.
"""
import os

# numpy's OpenBLAS commits about 32 MiB of thread buffers per core (up to its 24 threads) as soon as numpy loads. The
# lifter does no linear algebra, and with one worker per core that commit grew with the square of the core count
# (#197). Spawned workers inherit the setting.
os.environ.setdefault('OPENBLAS_NUM_THREADS', '1')

import argparse  # noqa: E402
import ctypes  # noqa: E402
import hashlib  # noqa: E402
import json  # noqa: E402
import multiprocessing as mp  # noqa: E402
import re  # noqa: E402
import sys  # noqa: E402
import time  # noqa: E402
from collections import Counter  # noqa: E402
from pathlib import Path  # noqa: E402

import numpy as np  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
sys.path.insert(0, str(ROOT / 'recomp'))

import flags  # noqa: E402
import mod_menu  # noqa: E402
import appendage  # noqa: E402
import save_pages  # noqa: E402
import battle_results  # noqa: E402
import battle_spoils  # noqa: E402
import field  # noqa: E402
import battle_music  # noqa: E402
import saves_ask  # noqa: E402
import stack_size  # noqa: E402
import squad_position  # noqa: E402
import dev_warp  # noqa: E402
import cloth_step  # noqa: E402
import grass_empty  # noqa: E402
import render_lists  # noqa: E402
import enemy_index  # noqa: E402
import layout_files  # noqa: E402
import file_cancel  # noqa: E402
import load_menu  # noqa: E402
import tutorials  # noqa: E402
import romfs_mods  # noqa: E402
import avatar_hair  # noqa: E402
import avatar_beard  # noqa: E402
import mod_state  # noqa: E402
import native_ui  # noqa: E402
import regions  # noqa: E402
import session_test  # noqa: E402
import coop_hooks  # noqa: E402
import jumptables  # noqa: E402
import patches  # noqa: E402
import regs  # noqa: E402
import vlocals  # noqa: E402
from check_content import GENERATED_MARKER  # noqa: E402
from layout import layout, write as write_layout  # noqa: E402
from lifter import Insn, hx  # noqa: E402
from module import Module  # noqa: E402

TERMINATORS = ('b', 'br', 'ret', 'trap')


class Local:
    """A lifted b / b.cond / cbz / tbz of a patch replacement that goes to word `to` of the same replacement
    (recomp/patches.py, <word>@<index>); its own target is meaningless there."""
    __slots__ = ('kind', 'code', 'target', 'cond', 'to')

    def __init__(self, ins, to):
        self.kind, self.code, self.target, self.cond, self.to = ins.kind, ins.code, None, ins.cond, to
MUSTTAIL = '__attribute__((musttail)) return'

# Estimated bytes of C per instruction, by class, for chunking (estimate_sizes()).
# Least squares over every function of main, subsdk0 and sdk (1.2.1) gives 62 / 75 / 48 bytes per instruction, 38
# per function and 4.5 per instruction of a function with a `br` (switches; the all-label fallback costs about 60
# per instruction but is rare); the median error per function is 7 %.
EST_INT = 62
EST_SIMD = 75
EST_SIMD_LDST = 48
EST_FN = 38          # per function: signature, FN_ENTER, closing brace
EST_BR_LABELS = 10   # per instruction of a function with a `br`: switch cases, or labels if it falls back


def fn_head(name, static=False):
    """The head of a generated function: callers pass the plain Cpu pointer, and the body works with it rebased behind an
    empty asm (runtime/cpu.h rt_cpu_rebase), so x0-x30 and sp take 8-bit displacements. (Based on TotK Recomp.)"""
    return f'{"static " if static else ""}void {name}(Cpu *c_) {{ Cpu *const c = rt_cpu_rebase(c_);'


def fname(a):
    return f'f_{a:x}'


def header(what):
    return f'// {GENERATED_MARKER}: {what}, generated by recomp/gen.py from game code. Do not edit or commit.\n'


# ------------------------------------------------------------------------------------------------ discovery

def _sext(v, n):
    v = v.astype(np.int64)
    return np.where(v & (1 << (n - 1)), v - (1 << n), v)


def discover(mod, extra=()):
    """Function starts of mod as a sorted int64 array of word indices into mod.words, plus discovery statistics.
    extra: more function starts (absolute addresses), the targets of the calls in patch replacements."""
    w = mod.words
    n = len(w)

    def idx(mask):
        return np.flatnonzero(mask).astype(np.int64)

    seeds = (np.asarray(mod.seeds(), dtype=np.int64) - mod.lo) >> 2

    # B and BL: imm26. BL targets are function starts; B targets join the fixpoint below.
    b_all = idx((w & 0x7C000000) == 0x14000000)
    imm = _sext(w[b_all] & 0x03FFFFFF, 26)
    is_bl = (w[b_all] >> 31).astype(bool)
    bl_tgt = b_all[is_bl] + imm[is_bl]
    br_src, br_tgt = [b_all[~is_bl]], [b_all[~is_bl] + imm[~is_bl]]
    # B.cond (the lifter accepts o1 = 1 too), CBZ/CBNZ: imm19 at bit 5. TBZ/TBNZ: imm14 at bit 5.
    for mask, val, nb in ((0xFE000010, 0x54000000, 19), (0x7E000000, 0x34000000, 19), (0x7E000000, 0x36000000, 14)):
        s = idx((w & mask) == val)
        br_src.append(s)
        br_tgt.append(s + _sext((w[s] >> 5) & ((1 << nb) - 1), nb))
    br_src, br_tgt = np.concatenate(br_src), np.concatenate(br_tgt)
    ok = (br_tgt >= 0) & (br_tgt < n)
    br_src, br_tgt = br_src[ok], br_tgt[ok]

    # ADR: pc + imm21. ADRP: page + (imm21 << 12), then ADD (imm, 64-bit, unshifted) of the same register within
    # 8 instructions. Targets must be aligned and in .text.
    def imm21(s):
        v = w[s]
        return _sext(((v >> 5) & 0x7FFFF) << 2 | ((v >> 29) & 3), 21)

    pc0 = np.int64(mod.lo)
    adr = idx((w & 0x9F000000) == 0x10000000)
    # Clang's jump tables add a table entry to an ADR anchor, the first case block, then `br`. That anchor is not a
    # function (it would split the switch): an ADR with a `br` in the next 16 instructions is not a seed, nor is one
    # whose register is the base of an ADD (shifted or extended register) in the next 4 instructions
    # (`adr xA, L; ldrb wO, [..]; add xA, xA, wO, lsl #2`), however far the scheduler moved the `br`.
    br = idx((w & 0xFFFFFC1F) == 0xD61F0000)
    nxt = np.searchsorted(br, adr)
    has_br = nxt < len(br)
    near = np.zeros(len(adr), dtype=bool)
    near[has_br] = br[nxt[has_br]] - adr[has_br] <= 16
    rd = w[adr] & 31
    for k in range(1, 5):
        x = w[np.minimum(adr + k, n - 1)]
        near |= (((x & 0xFF200000) == 0x8B000000) | ((x & 0xFFE00000) == 0x8B200000)) & (((x >> 5) & 31) == rd)
    adr = adr[~near]
    adr_bytes = pc0 + adr * 4 + imm21(adr)
    is_adrp = (w & 0x9F000000) == 0x90000000
    add = idx((w & 0xFFC00000) == 0x91000000)
    rn = ((w[add] >> 5) & 31).astype(np.int64)
    found = np.full(len(add), -1, dtype=np.int64)
    for k in range(1, 9):
        p = add - k
        cand = (found < 0) & (p >= 0)
        pc = np.where(cand, p, 0)
        cand &= is_adrp[pc] & ((w[pc] & 31).astype(np.int64) == rn)
        found[cand] = p[cand]
    hit = found >= 0
    p = found[hit]
    page = ((pc0 + p * 4) & ~np.int64(0xFFF)) + (imm21(p) << 12)
    add_bytes = page + ((w[add[hit]] >> 10) & 0xFFF).astype(np.int64)
    mat = np.concatenate([adr_bytes, add_bytes])
    mat = mat[(mat >= mod.lo) & (mat < mod.hi) & (mat % 4 == 0)]
    mat = (mat - pc0) >> 2

    bl_tgt = bl_tgt[(bl_tgt >= 0) & (bl_tgt < n)]
    more = np.array([(a - pc0) >> 2 for a in extra if mod.lo <= a < mod.hi and a % 4 == 0], dtype=np.int64)
    starts = np.unique(np.concatenate([seeds, bl_tgt, mat, more]))
    stats = {'seeds': int(len(seeds)), 'bl_targets': int(len(np.unique(bl_tgt))),
             'materialised_targets': int(len(np.unique(mat))), 'initial_starts': int(len(starts))}

    rounds = 0
    while True:
        rounds += 1
        f = np.searchsorted(starts, br_src, side='right') - 1
        live = f >= 0
        f = np.where(live, f, 0)
        lo = starts[f]
        hi = np.where(f + 1 < len(starts), starts[np.minimum(f + 1, len(starts) - 1)], n)
        out = live & ((br_tgt < lo) | (br_tgt >= hi))
        new = np.setdiff1d(br_tgt[out], starts, assume_unique=False)
        if not len(new):
            break
        starts = np.union1d(starts, new)
    stats['rounds'] = rounds
    stats['functions'] = int(len(starts))
    return starts, stats


def estimate_sizes(mod, starts):
    """Estimated bytes of C per function (for chunking only; the manifest records the real sizes)."""
    w = mod.words
    cost = np.full(len(w), EST_INT, dtype=np.int64)
    cost[(w & 0x0E000000) == 0x0E000000] = EST_SIMD                    # FP/AdvSIMD data processing
    cost[((w & 0x0A000000) == 0x08000000) & (((w >> 26) & 1) == 1)] = EST_SIMD_LDST  # FP/SIMD load/store
    has_br = np.zeros(len(w), dtype=np.int64)
    has_br[np.flatnonzero((w & 0xFFFFFC1F) == 0xD61F0000)] = 1           # BR Xn
    csum = np.concatenate([[0], np.cumsum(cost)])
    bsum = np.concatenate([[0], np.cumsum(has_br)])
    ends = np.append(starts[1:], len(w))
    size = csum[ends] - csum[starts] + EST_FN
    with_br = (bsum[ends] - bsum[starts]) > 0
    size[with_br] += (ends[with_br] - starts[with_br]) * EST_BR_LABELS
    return size


def partition(est, max_fns, max_bytes, big_fn):
    """Contiguous [i0, i1) function ranges: at most max_fns functions and about max_bytes of C each; a function
    estimated above big_fn gets a file of its own so large functions compile in parallel."""
    chunks, i0, size = [], 0, 0
    for i, s in enumerate(est.tolist()):
        if s > big_fn:
            if i > i0:
                chunks.append((i0, i))
            chunks.append((i, i + 1))
            i0, size = i + 1, 0
            continue
        if i > i0 and (i - i0 >= max_fns or size + s > max_bytes):
            chunks.append((i0, i))
            i0, size = i, 0
        size += s
    if len(est) > i0:
        chunks.append((i0, len(est)))
    return chunks


# ------------------------------------------------------------------------------------------------ emission

class Emitter:
    """C for the functions of one module. starts is the set of every function start of the module."""

    def __init__(self, mod, starts, patched=None, reg_locals=regs.LOCALS, callee_saved=True, spins=None, mod_menu_hook=False,
                 v_locals=vlocals.LOCALS):
        # Everything the emitted text depends on is also in the --emit-cache keys (generator_key, module_key,
        # chunk_key): a new argument goes into opts in main(), or into chunk_key.
        self.mod_menu_hook = mod_menu_hook and mod.name == "main"
        self.avatar_hair = avatar_hair.verified(mod)
        self.avatar_beard = avatar_beard.verified(mod)
        self.mod = mod
        self.battle_results = battle_results.verified(mod)
        self.battle_spoils = battle_spoils.verified(mod)
        self.field = field.verified(mod)
        self.battle_music = battle_music.verified(mod)
        self.saves_ask = saves_ask.verified(mod)
        self.stack_size = stack_size.verified(mod)
        self.squad_position = squad_position.verified(mod)
        self.appendage = appendage.verified(mod)
        self.save_pages = save_pages.verified(mod)
        self.file_cancel = file_cancel.verified(mod)
        self.load_menu = load_menu.verified(mod)
        self.tutorials = tutorials.verified(mod)
        self.dev_warp = dev_warp.verified(mod)
        self.cloth_step = cloth_step.verified(mod)
        self.grass_empty = grass_empty.verified(mod)
        self.render_lists = render_lists.verified(mod)
        self.layout_files = layout_files.verified(mod)
        self.enemy_index = enemy_index.verified(mod)
        self.romfs_mods = romfs_mods.verified(mod)
        self.mod_state = mod_state.verified(mod)
        self.regions = regions.verified(mod)
        self.session_test = session_test.verified(mod)
        self.coop_hooks = coop_hooks.verified(mod)
        self.native_ui = native_ui.verified(mod)
        self.starts = starts
        self.patched = patched or {}   # {address: (set index, [replacement words])} (recomp/patches.py)
        self.spins = spins or {}       # {spin wait back-edge: its head} (recomp/patches.py `spin`)
        self.reg_locals = reg_locals   # recomp/regs.py: registers per function in C locals
        self.kept = regs.CALLEE_SAVED if callee_saved else frozenset()   # not reloaded after a call
        self.v_locals = v_locals   # recomp/vlocals.py: V registers per function in C locals (0: all in c->v)
        self.uses_patches = False
        self.uses_patch_math = False
        self.stats = Counter()
        self.unsupported = Counter()

    def scan(self, insns, entry, end):
        """Labels and jump tables of one function: {pc: sorted targets} for resolved tables, 'all' for an
        unresolved computed br."""
        mod, labels, tables = self.mod, set(), {}
        for i, ins in enumerate(insns):
            k = ins.kind
            if k in ('b', 'bcond'):
                if entry <= ins.target < end:
                    labels.add(ins.target)
            elif k == 'br':
                a = entry + 4 * i
                jt = jumptables.resolve(mod, a, entry, end)
                if jt:
                    tables[a] = jt
                    labels.update(jt)
                    self.stats['jump_tables'] += 1
                    self.stats['jump_table_targets'] += len(jt)
                elif jumptables.is_computed(mod, a, entry):
                    tables[a] = 'all'
                    self.stats['all_label_fallbacks'] += 1
                else:
                    self.stats['br_dispatch'] += 1
            elif k == 'trap':
                self.stats['traps'] += 1
                c = ins.code
                if c.startswith('rt_udf') and '/*' in c:
                    self.stats['unsupported'] += 1
                    msg = c[c.index('/*') + 2:c.rindex('*/')].strip()
                    self.unsupported[re.sub(r'\b[0-9a-f]{8}\b', '', msg).strip()] += 1
            elif k == 'asm':
                raise ValueError(f'{entry + 4 * i:#x}: asm instruction from the portable lifter')
        for a in self.patched:   # a replacement's branch into the function needs its label
            if entry <= a < end:
                for words in self.replacements(a):
                    r = words[-1]
                    if r.kind in ('b', 'bcond') and not isinstance(r, Local) and entry <= r.target < end:
                        labels.add(r.target)
        return labels, tables

    def replacements(self, a):
        """The lifted words of each alternative of the patched site a, in set order. Only the last word of an
        alternative may branch out of it (bl, blr, b, b.cond / cbz / tbz, ret, br); a word with @<index>
        (recomp/patches.py) branches inside it and lifts as a Local."""
        out = []
        for _, words in self.patched[a]:
            lifted = []
            for w in words:
                if isinstance(w, tuple) and w[0] == 'call':
                    lifted.append(Insn('op', code=patches.emit_call_c(w)))
                elif isinstance(w, tuple):   # ('to', word, index)
                    r = self.mod.lifter.lift(w[1], a)
                    if r.kind not in ('b', 'bcond'):
                        raise patches.PatchError(f'{a:#x}: replacement word {w[1]:08x}@{w[2]} is a {r.kind}')
                    lifted.append(Local(r, w[2]))
                else:
                    lifted.append(self.mod.lifter.lift(w, a))
            for j, r in enumerate(lifted):
                last = j == len(lifted) - 1
                if r.kind != 'op' and not isinstance(r, Local) and not (last and r.kind in ('bl', 'blr', 'b', 'bcond', 'ret', 'br')):
                    w = words[j]
                    raise patches.PatchError(f'{a:#x}: replacement word {w:08x} is a {r.kind}')
            out.append(lifted)
        return out

    def packed(self, ins, a):
        """Whether the site a carries its flags through c->nzcv: it has a self-contained alternative (a code cave with
        its own branches, lifted on c->nzcv as the guest keeps flags) and the flags matter across it, as the original
        instruction or the alternative's last word uses them. patch() then copies the function's flags into c->nzcv
        before the alternatives and back into F.nz after them, and the site counts as reading and writing packed
        flags (patched_effect)."""
        alts = self.replacements(a)
        if not any(isinstance(r, Local) for words in alts for r in words):
            return False
        own = flags.effect(ins.cond) if ins.kind == 'bcond' else flags.effect(ins.code or '')
        last = [w[-1] for w in alts if any(isinstance(r, Local) for r in w)]
        return bool(own[0] or own[1] or any(r.kind == 'bcond' and not isinstance(r, Local) and flags.effect(r.cond)[0]
                                            for r in last))

    def flow(self, insns, entry, end, tables):
        """Successors of each instruction inside the function [entry, end). Index len(insns) stands for falling
        through into the next function and has none. A patched site has the successors of all its alternatives."""
        def idx(t):
            return [(t - entry) // 4] if entry <= t < end else []

        def of(ins, i):
            k = ins.kind
            if k in ('op', 'bl', 'blr') or isinstance(ins, Local):   # a Local leaves its site only to the next word
                return [i + 1]
            if k == 'b':
                return idx(ins.target)
            if k == 'bcond':
                return idx(ins.target) + [i + 1]
            if k == 'br':
                jt = tables.get(entry + 4 * i)
                return [t for x in jt for t in idx(x)] if jt and jt != 'all' else []
            return []   # ret, trap

        succ = []
        for i, ins in enumerate(insns):
            s = of(ins, i)
            a = entry + 4 * i
            if a in self.patched:
                for words in self.replacements(a):
                    s += [t for t in of(words[-1], i) if t not in s]
            succ.append(s)
        succ.append([])
        return succ

    def flag_plan(self, insns, entry, end, tables, succ):
        """recomp/flags.py plan for the function: each instruction's flag use over the flow succ (flow())."""
        n = len(insns)
        calls, effects, exits = set(), [], {n}
        for i, ins in enumerate(insns):
            k, a = ins.kind, entry + 4 * i
            if k in ('bl', 'blr'):
                calls.add(i)
            elif k in ('b', 'bcond') and not entry <= ins.target < end:
                exits.add(i)
            elif k == 'br':
                exits.add(i)   # through rt_dispatch, also a table's default
            if a in self.patched:
                effects.append(self.patched_effect(ins, a))
                for words in self.replacements(a):
                    r = words[-1]
                    if r.kind in ('bl', 'blr'):
                        calls.add(i)
                    elif r.kind == 'br' or (r.kind in ('b', 'bcond') and not isinstance(r, Local)
                                            and not entry <= r.target < end):
                        exits.add(i)
            else:
                effects.append(flags.effect(ins.cond if k == 'bcond' else ins.code or ''))
        effects.append((False, None))
        return flags.plan(effects, succ, calls, exits)

    def patched_effect(self, ins, a):
        """Flag effect of a patched site: every alternative (the original and each replacement) must write the same
        flags, in at most one word each; the site reads flags when any alternative does (a b.cond reads them)."""
        alts = []
        if self.packed(ins, a):
            # every alternative runs on c->nzcv, the flags copied in before and out after (patch()): one packed read
            # and write. A call in the site would come between the cave's flags and the copy out.
            if ins.kind == 'bl' or any(w[-1].kind in ('bl', 'blr') for w in self.replacements(a)):
                raise patches.PatchError(f'{a:#x}: a patched call whose site carries flags')
            return True, 'nz'
        # a self-contained alternative that is not packed keeps its flags in c->nzcv: the function's pass it untouched
        mine = [w for w in self.replacements(a) if not any(isinstance(r, Local) for r in w)]
        for words in [[ins]] + mine:
            fx = [flags.effect(w.code or '') if w.kind == 'op' else flags.effect(w.cond) for w in words
                  if w.kind in ('op', 'bcond')]
            fx = [e for e in fx if e[0] or e[1]]
            if len(fx) > 1:
                raise patches.PatchError(f'{a:#x}: several flag-using words in one alternative')
            alts.append(fx[0] if fx else (False, None))
        if any(e[1] != alts[0][1] for e in alts):
            raise patches.PatchError(f'{a:#x}: the alternatives write different flags ({[e[1] for e in alts]})')
        reads = any(e[0] for e in alts)
        if (alts[0][1] or reads) and (ins.kind == 'bl' or any(w[-1].kind in ('bl', 'blr') for w in mine)):
            raise patches.PatchError(f'{a:#x}: a patched call that uses flags')
        return reads, alts[0][1]

    def function(self, entry, end):
        """(lines of C, referenced function starts) for the guest function [entry, end)."""
        mod, starts = self.mod, self.starts
        insns = [mod.lift(a) for a in range(entry, end, 4)]
        labels, tables = self.scan(insns, entry, end)
        refs = set()
        all_labels = 'all' in tables.values()
        if all_labels:
            labels = set(range(entry, end, 4))
        # An unresolved computed br re-enters the function through fb_<entry>, a C function of its own, which local
        # flags would not survive; such functions keep NZCV in c->nzcv.
        # The same holds for registers in locals (recomp/regs.py): fb_<entry> keeps them in the Cpu too.
        local = not all_labels
        spill, reload, reload_call = (regs.SPILL, regs.RELOAD, regs.RELOAD_CALL) if local else ('', '', '')
        succ = self.flow(insns, entry, end, tables) if local else None
        if self.mod_menu_hook and entry == mod_menu.ENTRY:
            if not local or not entry <= mod_menu.HANDLED < end:
                raise ValueError('Mod menu: selection function contract changed')
            labels.add(mod_menu.HANDLED)
            succ[(mod_menu.SITE - entry) // 4].append((mod_menu.HANDLED - entry) // 4)
        for site, target in grass_empty.edges(mod, entry, end) if self.grass_empty else ():
            labels.add(target)   # the hooks' jumps (recomp/grass_empty.py): labels to land on, edges for the planners
            if succ is not None:
                succ[(site - entry) // 4].append((target - entry) // 4)
        fp = self.flag_plan(insns, entry, end, tables, succ) if local else None
        if fp and fp.used:
            self.stats['local_flag_functions'] += 1
            self.stats['flag_reads_direct'] += sum(1 for k in fp.reader if k and k != 'nz')
            self.stats['flag_reads_packed'] += sum(1 for k in fp.reader if k == 'nz')
            self.stats['flag_entry_functions'] += fp.entry
            self.stats['flag_entry_reads'] += fp.entry_read
            self.stats['flag_reads_after_call'] += fp.after_call
            self.stats['flag_publishing_exits'] += sum(1 for k in fp.exit if k)

        def fx(i, code):
            return fp.rewrite(i, code) if fp and fp.used else code

        def publish(i):
            return fp.publish(i) if fp and fp.used else ''

        def jump(t, i):
            if entry <= t < end:
                return f'goto L_{t:x};'
            if t in starts:
                refs.add(t)
                return f'{publish(i)}{spill}{MUSTTAIL} {fname(t)}(c);'
            self.stats['external_branches'] += 1
            return f'{publish(i)}{spill}c->pc = {hx(t)}; {MUSTTAIL} rt_dispatch(c);'

        if all_labels:
            # An unresolved computed br re-enters the function through fb_<entry>, which switches on c->pc to any
            # instruction. A goto to a shared dispatch block inside the body instead turns every instruction into
            # a loop header, and clang's loop passes then take tens of seconds on one function.
            if self.save_pages and save_pages.entry(mod, entry):
                raise ValueError(f'Save pages: hook site {entry:#x} is in a function with an unresolved jump')
            if self.battle_results and battle_results.entry(mod, entry):
                raise ValueError(f'Battle results: hook site {entry:#x} is in a function with an unresolved jump')
            if self.battle_spoils and battle_spoils.entry(mod, entry):
                raise ValueError(f'Battle spoils: hook site {entry:#x} is in a function with an unresolved jump')
            if self.field and field.entry(mod, entry):
                raise ValueError(f'field hooks: hook site {entry:#x} is in a function with an unresolved jump')
            if self.battle_music and battle_music.entry(mod, entry):
                raise ValueError(f'Battle music: hook site {entry:#x} is in a function with an unresolved jump')
            if self.squad_position and squad_position.entry(mod, entry):
                raise ValueError(f'Party AI Positioning: hook site {entry:#x} is in a function with an unresolved jump')
            if self.file_cancel and file_cancel.entry(mod, entry):
                raise ValueError(f'File cancel: hook site {entry:#x} is in a function with an unresolved jump')
            if self.load_menu and load_menu.entry(mod, entry):
                raise ValueError(f'Load menu: hook site {entry:#x} is in a function with an unresolved jump')
            if self.tutorials and tutorials.entry(mod, entry):
                raise ValueError(f'Tutorials: hook site {entry:#x} is in a function with an unresolved jump')
            if self.dev_warp and dev_warp.entry(mod, entry):
                raise ValueError(f'Dev warp: hook site {entry:#x} is in a function with an unresolved jump')
            if self.mod_state and mod_state.entry(mod, entry):
                raise ValueError(f'Mod state: hook site {entry:#x} is in a function with an unresolved jump')
            if self.render_lists and render_lists.entry(mod, entry):
                raise ValueError(f'Render lists: hook site {entry:#x} is in a function with an unresolved jump')
            if self.layout_files and layout_files.entry(mod, entry):
                raise ValueError(f'Layout files: hook site {entry:#x} is in a function with an unresolved jump')
            if self.regions and regions.entry(mod, entry):
                raise ValueError(f'Regions: hook site {entry:#x} is in a function with an unresolved jump')
            if self.avatar_hair and avatar_hair.entry(mod, entry):
                raise ValueError(f'Avatar hair: hook site {entry:#x} is in a function with an unresolved jump')
            if self.avatar_beard and avatar_beard.entry(mod, entry):
                raise ValueError(f'Avatar beard: hook site {entry:#x} is in a function with an unresolved jump')
            if self.session_test and session_test.entry(mod, entry):
                raise ValueError(f'Session test: hook site {entry:#x} is in a function with an unresolved jump')
            if self.coop_hooks and coop_hooks.entry(mod, entry):
                raise ValueError(f'Co-op session: hook site {entry:#x} is in a function with an unresolved jump')
            if self.cloth_step and cloth_step.entry(mod, entry):
                raise ValueError(f'Cloth step: hook site {entry:#x} is in a function with an unresolved jump')
            if self.native_ui and native_ui.entry(mod, entry):
                raise ValueError(f'Native UI: hook site {entry:#x} is in a function with an unresolved jump')
            fb = f'fb_{entry:x}'
            cases = ' '.join(f'case {hx(t)}: goto L_{t:x};' for t in range(entry, end, 4))
            redispatch = f'{MUSTTAIL} {fb}(c);'
            out = [f'static void {fb}(Cpu *c);',
                   fn_head(fname(entry)), f'    FN_ENTER({hx(entry)});', f'    c->pc = {hx(entry)};',
                   f'    {redispatch}', '}',
                   fn_head(fb, static=True), f'    switch (c->pc) {{ {cases} default: break; }}',
                   f'    {MUSTTAIL} rt_dispatch(c);']
        else:
            redispatch = f'{MUSTTAIL} rt_dispatch(c);'
            out = [fn_head(fname(entry)), f'    FN_ENTER({hx(entry)});']
            if self.battle_results and (hook := battle_results.entry(mod, entry)):
                out.append('    ' + hook)
            if self.battle_spoils and (hook := battle_spoils.entry(mod, entry)):
                out.append('    ' + hook)
            if self.field and (hook := field.entry(mod, entry)):
                out.append('    ' + hook)
            if self.battle_music and (hook := battle_music.entry(mod, entry)):
                out.append('    ' + hook)
            if self.squad_position and (hook := squad_position.entry(mod, entry)):
                out.append('    ' + hook)
            if self.appendage and (hook := appendage.entry(mod, entry)):
                out.append('    ' + hook)
            if self.save_pages and (hook := save_pages.entry(mod, entry)):
                out.append('    ' + hook)
            if self.file_cancel and (hook := file_cancel.entry(mod, entry)):
                out.append('    ' + hook)
            if self.load_menu and (hook := load_menu.entry(mod, entry)):
                out.append('    ' + hook)
            if self.tutorials and (hook := tutorials.entry(mod, entry)):
                out.append('    ' + hook)
            if self.dev_warp and (hook := dev_warp.entry(mod, entry)):
                out.append('    ' + hook)
            if self.render_lists and (hook := render_lists.entry(mod, entry)):
                out.append('    ' + hook)
            if self.layout_files and (hook := layout_files.entry(mod, entry)):
                out.append('    ' + hook)
            if self.mod_state and (hook := mod_state.entry(mod, entry)):
                out.append('    ' + hook)
            if self.regions and (hook := regions.entry(mod, entry)):
                out.append('    ' + hook)
            if self.avatar_hair and (hook := avatar_hair.entry(mod, entry)):
                out.append('    ' + hook)
            if self.avatar_beard and (hook := avatar_beard.entry(mod, entry)):
                out.append('    ' + hook)
            if self.session_test and (hook := session_test.entry(mod, entry)):
                out.append('    ' + hook)
            if self.coop_hooks and (hook := coop_hooks.entry(mod, entry)):
                out.append('    ' + hook)
            if self.cloth_step and (hook := cloth_step.entry(mod, entry)):
                out.append('    ' + hook)
            if self.native_ui and (hook := native_ui.entry(mod, entry)):
                out.append('    ' + hook)
            if fp.used:
                out.append('    ' + fp.decl())

        if self.mod_menu_hook and entry == mod_menu.ROW_HANDLER:
            out.append('    if (rt_mod_menu_row(c)) return;')
        if self.mod_menu_hook and entry == mod_menu.INTEL_HANDLER:
            out.append('    if (rt_mod_screen_row(c)) return;')
        if self.mod_menu_hook and entry in mod_menu.LIFETIME:
            out.append('    rt_mod_menu_invalidate();')
        if self.mod_menu_hook and entry == mod_menu.LABEL_ENTRY:
            out.append('    uint64_t menu_label = rt_mod_menu_label(c->x[0], c->x[1], c->x[2], c->x[3]);')

        def call(t, a):
            if t in starts:
                refs.add(t)
                invoke = appendage.call(mod, a, t) if self.appendage else f'{fname(t)}(c);'
                if self.regions and (hook := regions.call(mod, a, t)):
                    invoke = hook
                if self.coop_hooks and (hook := coop_hooks.call(mod, a, t)):
                    invoke = hook
                return f'c->x[30] = {hx(a + 4)}; {spill}{invoke}{reload_call}'
            self.stats['external_calls'] += 1
            return f'c->x[30] = {hx(a + 4)}; {spill}c->pc = {hx(t)}; rt_dispatch(c);{reload_call}'

        def op(i, code):
            code = fx(i, code)
            return f'{spill}{code}{reload}' if regs.ESCAPE.search(code) else code

        def raw(code):
            """An op of a self-contained alternative: its flags in c->nzcv, as the guest keeps them."""
            return f'{spill}{code}{reload}' if regs.ESCAPE.search(code) else code

        def one(i, r, a, local=None, out=''):
            """C of one lifted word of a patched site. local: the label prefix of a self-contained alternative. out: in
            a packed site (Emitter.packed), the copy of c->nzcv into F before a branch out of it (' ' when the function
            has no F); its words then all run on c->nzcv."""
            if local is not None:
                if isinstance(r, Local):
                    to = f'goto {local}{r.to};'
                    return to if r.kind == 'b' else f'if ({r.cond}) {{ {to} }}'
                if r.kind == 'op':
                    return raw(r.code)
            if out:
                if r.kind == 'op':
                    return raw(r.code)
                if r.kind == 'b':
                    return f'{out} {jump(r.target, i)}'
                if r.kind == 'bcond':
                    return f'if ({r.cond}) {{ {out} {jump(r.target, i)} }}'
                if r.kind == 'ret':
                    return f'{spill}return;'
                raise patches.PatchError(f'{a:#x}: packed site word is a {r.kind}')
            if r.kind == 'op':
                return op(i, r.code)
            if r.kind == 'bl':
                return call(r.target, a)
            if r.kind == 'blr':   # a replacement's last word only: a call through rt_dispatch that returns after the site
                return f'c->pc = {r.target}; c->x[30] = {hx(a + 4)}; {spill}rt_dispatch(c);{reload_call}'
            if r.kind == 'b':
                return jump(r.target, i)
            if r.kind == 'bcond':
                return f'if ({fx(i, r.cond)}) {{ {jump(r.target, i)} }}'
            if r.kind == 'ret':
                return f'{spill}return;'
            if r.kind == 'br':   # a replacement's last word only: through rt_dispatch, as an unlisted br
                return f'{publish(i)}{spill}c->pc = {r.target}; {MUSTTAIL} rt_dispatch(c);'
            raise patches.PatchError(f'{a:#x}: patched instruction is a {r.kind}')

        def patch(i, ins, a):
            """if (switch) { replacement } else if ... else { original } for a patched site (recomp/patches.py)."""
            if ins.kind not in ('op', 'bl', 'b', 'bcond'):
                raise patches.PatchError(f'{a:#x}: patched instruction is a {ins.kind}')
            pack = self.packed(ins, a)
            # a packed site: the function's flags into c->nzcv, every alternative on them, then back into F.nz (none of
            # it when the function keeps its flags in c->nzcv anyway)
            on_f = pack and fp and fp.used
            out = 'F.nz = c->nzcv;' if on_f else ' ' if pack else ''
            line = f'    c->nzcv = fnz_{fp.reader[i]}(&F);' if on_f and fp.reader[i] else '   '
            for (k, _), words in zip(self.patched[a], self.replacements(a)):
                if any(isinstance(r, Local) for r in words):   # labels P_<site>_<set>_<word>
                    local = f'P_{a:x}_{k}_'
                    to = {r.to for r in words if isinstance(r, Local)}
                    text = ' '.join((f'{local}{j}:; ' if j in to else '') +
                                    one(i, r, a, local, out)
                                    for j, r in enumerate(words))
                    if len(words) in to:
                        text += f' {local}{len(words)}:;'
                else:
                    text = ' '.join(one(i, r, a, None, out) for r in words)
                if on_f and words[-1].kind not in ('b', 'br', 'ret'):
                    text += f' {out}'
                line += f' if (rt_patch_on[{k}]) {{ {text} }} else'
            self.uses_patches = True
            if any(isinstance(w, tuple) and w[0] == 'call' for _, raw in self.patched[a] for w in raw):
                self.uses_patch_math = True
            self.stats['patched_sites'] += 1
            orig = one(i, ins, a, None, out)
            if on_f and ins.kind != 'b':
                orig += f' {out}'
            return f'{line} {{ {orig} }}'

        body = []   # (instruction index or None for a label, line); a line belongs to the instruction it lifts

        def emit(i, line):
            body.append((i, line))

        def fcmp_cond(i):
            """A B.cond right after an FCMP/FCMPE tests the FCMP's operands directly (recomp/flags.py fcmp_cond) when
            only the FCMP reaches it and nothing runs between them: the function keeps its flags local, and the last
            line emitted is the FCMP's plain op line and the only line of it, so no label (a branch target, a jump
            table case), patch site or generator hook sits on either word. The FCMP still writes the packed flags for
            any other reader; None keeps the B.cond on them. (Based on TotK Recomp.)"""
            if not (fp and fp.used) or i == 0 or insns[i - 1].kind != 'op' or len(body) < 1:
                return None
            if body[-1] != (i - 1, '    ' + op(i - 1, insns[i - 1].code)) or (len(body) > 1 and body[-2][0] == i - 1):
                return None
            e = flags.fcmp_cond(insns[i - 1].code or '', insns[i].cond)
            if e:
                self.stats['fcmp_bcond_direct'] += 1
            return e

        k = None
        for i, ins in enumerate(insns):
            a = entry + 4 * i
            if a in labels:
                emit(None, f'L_{a:x}:;')
            if self.mod_menu_hook and a == mod_menu.SITE:
                # Read X19 through the register planner; the borrowed pointer never leaves this call.
                emit(i, f'    if (rt_mod_menu_select(c->x[19])) goto L_{mod_menu.HANDLED:x};')
            k = ins.kind
            if self.mod_menu_hook and a == mod_menu.BUILD_LABEL:
                emit(i, "    c->x[3] = rt_mod_menu_message(c->x[0], c->x[1], c->x[23], c->x[21], c->x[3]);")
            if self.mod_menu_hook and a == mod_menu.INSTALL:
                emit(i, '    rt_mod_menu_install(c->x[19]);')
            if self.mod_menu_hook and a == mod_menu.LABEL_TAIL:
                emit(i, f'    if (menu_label) {{ c->x[1] = menu_label; {jump(mod_menu.RAW_SETTER,i)} }}')
            if self.save_pages and (hook := save_pages.site(self.mod, a)):
                emit(i, '    ' + hook)
            if self.saves_ask and (hook := saves_ask.site(self.mod, a)):
                emit(i, '    ' + hook)
            if a in self.patched:
                emit(i, patch(i, ins, a))
            elif k == 'op':
                emit(i, '    ' + op(i, ins.code))
                if self.romfs_mods and (hook := romfs_mods.after(mod, a)):
                    emit(i, '    ' + hook)   # read and written through the register planner, like the op
                if self.avatar_hair and (hook := avatar_hair.after(mod, a)):
                    emit(i, '    ' + hook)
                if self.mod_state and (hook := mod_state.after(mod, a)):
                    emit(i, '    ' + hook)
                if self.regions and (hook := regions.after(mod, a)):
                    emit(i, '    ' + hook)
                if self.enemy_index and (hook := enemy_index.after(mod, a)):
                    emit(i, '    ' + hook)
                if self.avatar_beard and (hook := avatar_beard.after(mod, a)):
                    emit(i, '    ' + hook)
                if self.grass_empty and (hook := grass_empty.after(mod, a)):
                    emit(i, '    ' + hook)
                if self.stack_size and (hook := stack_size.after(mod, a)):
                    emit(i, '    ' + hook)
                if self.field and (hook := field.after(mod, a)):
                    emit(i, '    ' + hook)
            elif k == 'trap':
                emit(i, f'    {spill}{fx(i, ins.code)}')
            elif k in ('b', 'bcond'):
                j = jump(ins.target, i)
                if self.spins.get(a) == ins.target and entry <= ins.target < end:
                    j = f'rt_spin_gate(c, {hx(ins.target)}); {j}'   # a pass of a spin wait
                    self.stats['spin_gates'] += 1
                emit(i, '    ' + j if k == 'b' else f'    if ({fx(i, fcmp_cond(i) or ins.cond)}) {{ {j} }}')
            elif k == 'bl':
                emit(i, '    ' + call(ins.target, a))
            elif k == 'blr':
                emit(i, f'    c->pc = {ins.target}; c->x[30] = {hx(a + 4)}; {spill}rt_dispatch(c);{reload_call}')
            elif k == 'br':
                jt = tables.get(a)
                if jt == 'all':
                    emit(i, f'    c->pc = {ins.target}; {redispatch}')
                elif jt:
                    cases = ' '.join(f'case {hx(t)}: goto L_{t:x};' for t in jt)
                    emit(i, f'    switch ({ins.target}) {{ {cases} default: break; }}')
                    emit(i, f'    {publish(i)}{spill}c->pc = {ins.target}; {redispatch}')
                else:
                    emit(i, f'    {publish(i)}{spill}c->pc = {ins.target}; {MUSTTAIL} rt_dispatch(c);')
            elif k == 'ret':
                emit(i, f'    {spill}return;')
            else:
                raise ValueError(f'{a:#x}: unknown instruction kind {k!r}')
        n = len(insns)
        if k not in TERMINATORS or end - 4 in self.patched:  # falls through into the next function
            if end < mod.hi:
                emit(n, '    ' + jump(end, n))
            else:
                emit(n, f'    {spill}rt_udf(c, {hx(end)});')
        if local:
            texts = [''] * (n + 1)
            for i, line in body:
                if i is not None:
                    texts[i] += line
            clean = {i for i, ins in enumerate(insns) if entry + 4 * i not in self.patched
                     and (ins.kind in ('bl', 'blr') or (ins.kind == 'op' and regs.RELOAD in texts[i]))}
            rp = regs.plan(texts, succ, clean, self.reg_locals, self.kept)
            if rp.regs:
                out.append('    ' + rp.decl())
            self.stats['local_reg_functions'] += bool(rp.regs)
            self.stats['reg_spills'] += sum(len(s) for s in rp.spill)
            out += [line if i is None else rp.resolve(i, line) for i, line in body]
        else:
            out += [line for _, line in body]
        out.append('}')
        if self.v_locals:
            out = vlocals.rewrite('\n'.join(out), self.v_locals, self.stats).split('\n')
        self.stats['functions'] += 1
        self.stats['instructions'] += len(insns)
        return out, refs


def chunk_text(name, number, emitter, fns):
    """C text of one chunk. fns: [(entry, end)]."""
    body, refs = [], set()
    emitter.uses_patches = False
    emitter.uses_patch_math = False
    for entry, end in fns:
        lines, r = emitter.function(entry, end)
        body.append('\n'.join(lines))
        refs |= r
    # Every referenced function gets a prototype, including ones defined later in this chunk.
    protos = ''.join(f'void {fname(r)}(Cpu *c);\n' for r in sorted(refs))
    if emitter.uses_patches:
        protos += 'extern uint8_t rt_patch_on[];\n'
    hook_header = '#include "appendage_glyph.h"\n' if any('appendage_glyph_' in s for s in body) else ''
    if any('rt_save_pages_' in s for s in body):
        hook_header += '#include "save_pages.h"\n'
    if any('rt_saves_ask_' in s for s in body):
        hook_header += '#include "saves_need.h"\n'
    if any('romfs_mod_declines' in s for s in body):
        hook_header += '#include "romfs_mods.h"\n'
    if any(call in s for call in mod_state.CALLS for s in body):
        hook_header += '#include "mod_state.h"\n'
    if any(re.search(r'\bregion_\w+\(', s) for s in body):
        hook_header += '#include "regions.h"\n'
    if any('enemy_index_page(' in s for s in body):
        hook_header += '#include "enemy_index.h"\n'
    if any('creator_ui_' in s for s in body):
        hook_header += '#include "creator_ui.h"\n'
    if any('creator_modify_' in s for s in body):
        hook_header += '#include "creator_modify.h"\n'
    if any('avatar_hair_' in s for s in body):
        hook_header += '#include "avatar_hair.h"\n'
    if any('avatar_beard_' in s for s in body):
        hook_header += '#include "avatar_beard.h"\n'
    if any('rt_cloth_step(' in s for s in body):
        hook_header += '#include "cloth_step.h"\n'
    if any('grass_empty_' in s for s in body):
        hook_header += '#include "grass_empty.h"\n'
    if any('stack_size_' in s for s in body):
        hook_header += '#include "stack_size.h"\n'
    if emitter.uses_patch_math:
        hook_header += '#include "patch_math.h"\n'
    vdef = '#define RT_VLOCALS 1\n' if emitter.v_locals else ''   # runtime/simd.h: the V-locals accessors
    return (header(f'{name} chunk {number:04d}') + vdef + '#include "cpu.h"\n#include "simd.h"\n' + hook_header + '\n'
            + protos + '\n' + '\n\n'.join(body) + '\n')


def write_if_changed(path, text):
    """Returns True if the file was written. An unchanged file keeps its mtime, so the build skips it. A changed one
    is written under a temporary name and renamed into place, so a reader never sees it half written."""
    data = text.encode()
    try:
        if path.stat().st_size == len(data) and path.read_bytes() == data:
            return False
    except FileNotFoundError:
        pass
    tmp = path.with_name(f'.{path.name}.{os.getpid()}.tmp')
    tmp.write_bytes(data)
    try:
        _retry(os.replace, tmp, path)
    except OSError:
        tmp.unlink(missing_ok=True)
        raise
    return True


def _retry(fn, *args):
    """Windows refuses to rewrite or delete a file another process has open or mapped (clang maps its sources, so a
    build running on the output holds them; so can a scanner or an editor). Waits up to 30 s for it."""
    for i in range(120):
        try:
            return fn(*args)
        except OSError as e:
            if i == 119 or isinstance(e, FileNotFoundError):
                raise
            time.sleep(0.25)


# ------------------------------------------------------------------------------------------------ workers

_W = {}  # worker state: 'mods' {name: (path, base)}, 'starts' {name: sorted array}, 'emitters' {name: Emitter}


def _worker_init(mods, starts, table, opts):
    _W['mods'] = mods
    _W['starts'] = starts
    _W['patches'] = table
    _W['opts'] = opts   # Emitter keyword arguments
    _W['emitters'] = {}


def _emitter(name):
    e = _W['emitters'].get(name)
    if e is None:
        path, base = _W['mods'][name]
        mod = Module(name, path, base, 'c')
        e = _W['emitters'][name] = Emitter(mod, set(_W['starts'][name].tolist()),
                                           _W['patches'].for_module(name, base),
                                           spins=_W['patches'].spins_for(name, base), **_W['opts'])
    return e


def _emit_chunk(task):
    """Worker: write one chunk. Returns its statistics."""
    name, number, path, fns = task
    t0 = time.perf_counter()
    try:
        e = _emitter(name)
        e.stats.clear()
        e.unsupported.clear()
        text = chunk_text(name, number, e, fns)
    except MemoryError as ex:
        # A plain MemoryError: numpy's subclass does not survive the pickling back to the parent.
        raise MemoryError(f'{name} chunk {number}: {ex}') from None
    error, stamp = None, None
    try:
        written = write_if_changed(Path(path), text)
        stamp = file_stamp(path)   # for --emit-cache: the file as this worker left it
    except OSError as ex:
        written, error = False, f'{path}: {ex}'
    return {'module': name, 'number': number, 'file': Path(path).name, 'functions': len(fns), 'bytes': len(text),
            'written': written, 'error': error, 'seconds': time.perf_counter() - t0, 'stats': dict(e.stats),
            'unsupported': dict(e.unsupported), 'stamp': stamp}


# ------------------------------------------------------------------------------------------------ driver

EXIT_MEMORY = 3            # out of memory with one worker (installer/steps.py Lift reports it as lift.memory)
WORKER_MEM = 640 << 20     # peak commit of a worker that emits chunks of all three modules of 2.0.0
MEMORY_SHARE = 0.8         # of the memory a new process can commit, for all workers together


def commit_available():
    """Bytes the system can still commit: free RAM plus free page file on Windows (GlobalMemoryStatusEx
    ullAvailPageFile), MemAvailable elsewhere, never more than the RAM."""
    if os.name == 'nt':
        import ctypes.wintypes as wt

        class MemStatus(ctypes.Structure):
            _fields_ = [('dwLength', wt.DWORD), ('dwMemoryLoad', wt.DWORD)] + \
                       [(n, ctypes.c_ulonglong) for n in ('total', 'avail', 'tpf', 'apf', 'tv', 'av', 'aev')]
        s = MemStatus()
        s.dwLength = ctypes.sizeof(s)
        if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s)):
            return None
        return min(s.total, s.apf)
    try:
        with open('/proc/meminfo') as f:
            info = {k: int(v.split()[0]) << 10 for k, v in (line.split(':', 1) for line in f)}
        return min(info['MemTotal'], info['MemAvailable'])
    except (OSError, KeyError, ValueError):
        return None


def free_physical():
    """Physical memory free now (Windows: ullAvailPhys; MemAvailable elsewhere), or None when the system gives none.
    Below commit_available() on Windows, which counts the free page file too."""
    if os.name == 'nt':
        import ctypes.wintypes as wt

        class MemStatus(ctypes.Structure):
            _fields_ = [('dwLength', wt.DWORD), ('dwMemoryLoad', wt.DWORD)] + \
                       [(n, ctypes.c_ulonglong) for n in ('total', 'avail', 'tpf', 'apf', 'tv', 'av', 'aev')]
        s = MemStatus()
        s.dwLength = ctypes.sizeof(s)
        return s.avail if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s)) else None
    return commit_available()


def worker_budget(free=False):
    """Workers for a run without --jobs: one per core, at most as many as WORKER_MEM each fits MEMORY_SHARE of
    commit_available() (free: of free_physical(), for Setup's build beside a running game). Many cores and modest
    memory ran the workers out of memory (#197)."""
    cpus = os.cpu_count() or 4
    avail = free_physical() if free else commit_available()
    if avail is None:
        return cpus
    return max(1, min(cpus, int(avail * MEMORY_SHARE) // WORKER_MEM))


def emit(tasks, jobs, init_args, on_result):
    """Emit tasks in a pool of jobs workers, calling on_result for each result. A worker out of memory ends the pool;
    the tasks without a result run again with half the workers. Returns the worker count that finished, or None when
    one worker ran out of memory."""
    pending = list(tasks)
    ctx = mp.get_context('spawn')
    while True:
        done = set()
        try:
            with ctx.Pool(jobs, initializer=_worker_init, initargs=init_args) as pool:
                for r in pool.imap_unordered(_emit_chunk, pending, chunksize=1):
                    done.add((r['module'], r['number']))
                    on_result(r)
            return jobs
        except MemoryError as ex:
            pending = [t for t in pending if (t[0], t[1]) not in done]
            if jobs == 1:
                print(f'out of memory with 1 worker ({ex})', file=sys.stderr, flush=True)
                return None
            jobs = max(1, jobs // 2)
            print(f'out of memory ({ex}); emitting the {len(pending)} chunks left with {jobs} '
                  f'worker{"s" * (jobs > 1)}', file=sys.stderr, flush=True)


def table_text(name, addrs, beard_hooks=False):
    """The module's function table; for main lifted with the Mustache and Beard hooks also avatar_beard.TABLE_TEXT."""
    lines = [header(f'{name} function table'), '#include "cpu.h"\n\n']
    lines += [f'void {fname(a)}(Cpu *c);\n' for a in addrs]
    lines.append(f'\nconst uint64_t {name}_fn_addrs[] = {{\n')
    lines.append(',\n'.join(hx(a) for a in addrs))
    lines.append(f'\n}};\nconst GuestFn {name}_fn_ptrs[] = {{\n')
    lines.append(',\n'.join(fname(a) for a in addrs))
    lines.append(f'\n}};\nconst uint64_t {name}_fn_count = {len(addrs)};\n')
    if beard_hooks:
        lines.append(avatar_beard.TABLE_TEXT)
    return ''.join(lines)


def remove_stale(moddir, name, nchunks, errors):
    """Delete chunks an earlier run wrote beyond this run's count, and temporary files an interrupted run left."""
    pat = re.compile(re.escape(name) + r'_(\d{4})\.c')
    removed = 0
    for p in moddir.iterdir():
        m = pat.fullmatch(p.name)
        if (m and int(m.group(1)) >= nchunks) or (p.name.startswith('.') and p.name.endswith('.tmp')):
            try:
                _retry(p.unlink)
                removed += 1
            except OSError as ex:
                errors.append(f'{p}: {ex}')
    return removed


# ------------------------------------------------------------------------------------------------ emit cache
#
# With --emit-cache, <out>/<mod>/.emit-cache.json remembers, per chunk, a key over everything its text depends on and
# the statistics its emission returned. A chunk whose key and file are unchanged is not emitted again. The key covers:
#   - the generator itself: every file of recomp/*.py and every module of recomp/ and tools/ the run has loaded, the
#     Python and numpy versions, the emitter options and GENERATED_MARKER
#   - the module: its file bytes, base and the full sorted list of function starts (a call or branch lifts differently
#     depending on whether its target is a known start, and jump tables may read anywhere in the module)
#   - the chunk: its number and its (entry, end) list
#   - the patch sites and spin-wait back-edges inside the chunk's address range, with their set indices and resolved
#     words (Emitter.function reads self.patched and self.spins only for addresses within the function it emits)
#   - the file: its size and modification time as the worker left it, so a chunk edited, replaced or deleted since is
#     emitted again
# A patch edit therefore re-emits only the chunks holding the edited sites, unless it changes discovery (a new bl
# target in a replacement adds a function start) or the set numbering of sites elsewhere, which rekeys those too.
# Every input of Emitter (see _emitter) must be in these keys: a new one goes into opts, or into chunk_key.
# One run at a time per --out: two runs writing the same chunks could record each other's files.

EMIT_CACHE = '.emit-cache.json'
EMIT_CACHE_FORMAT = 1


def generator_key(opts):
    """sha256 over the generator's own code, its options and the content marker."""
    h = hashlib.sha256(f'{sorted(opts.items())!r}\0{GENERATED_MARKER}\0{sys.version}\0{np.__version__}'.encode())
    files = {p.resolve() for p in (ROOT / 'recomp').glob('*.py')}
    for m in list(sys.modules.values()):
        f = getattr(m, '__file__', None)
        if f and any(Path(f).resolve().is_relative_to(ROOT / d) for d in ('recomp', 'tools')):
            files.add(Path(f).resolve())
    for f in sorted(files):
        h.update(f.relative_to(ROOT).as_posix().encode() + b'\0' + f.read_bytes() + b'\0')
    # recomp/vlocals.py reads the helpers it knows from runtime headers: their names shape the emitted text too
    h.update(repr(sorted(vlocals.KNOWN)).encode())
    return h.hexdigest()


def module_key(path, base, abs_starts):
    h = hashlib.sha256(Path(path).read_bytes())
    h.update(f'\0{base:#x}\0'.encode())
    h.update(np.asarray(abs_starts, dtype=np.uint64).tobytes())
    return h.hexdigest()


def chunk_key(gkey, mkey, name, number, fns, sites, spins):
    lo, hi = fns[0][0], fns[-1][1]
    h = hashlib.sha256(f'{gkey}\0{mkey}\0{name}\0{number}\0'.encode())
    h.update(np.asarray(fns, dtype=np.uint64).tobytes())
    h.update(repr(sorted((a, v) for a, v in sites.items() if lo <= a < hi)).encode())
    h.update(repr(sorted((a, v) for a, v in spins.items() if lo <= a < hi)).encode())
    return h.hexdigest()


def load_emit_cache(moddir):
    """{chunk file: {'key', 'stamp', 'result'}} of the last run; empty when missing, unreadable or of another format."""
    try:
        data = json.loads((moddir / EMIT_CACHE).read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return {}
    if not isinstance(data, dict) or data.get('format') != EMIT_CACHE_FORMAT or not isinstance(data.get('chunks'), dict):
        return {}
    return data['chunks']


def file_stamp(path):
    """Size and modification time. An edit of the same size within one timestamp tick of the write goes unseen; on
    NTFS and ext4 a tick is 100 ns or less (FAT and some network shares: 1-2 s)."""
    st = Path(path).stat()
    return [st.st_size, st.st_mtime_ns]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--exefs', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--modules', default='main,subsdk0,sdk')
    ap.add_argument('--jobs', type=int, default=0,
                    help='worker processes (default: one per core, as many as fit the memory; worker_budget())')
    ap.add_argument('--max-jobs', type=int, default=0,
                    help='at most this many workers, below the default (Setup\'s build beside the game)')
    ap.add_argument('--free-memory', action='store_true',
                    help='size the default workers by the physical memory free now, not what the system can still '
                         'commit (Setup\'s build beside the game)')
    ap.add_argument('--limit', type=int, default=0, help='emit only the first N functions of each module')
    ap.add_argument('--chunk-fns', type=int, default=3000, help='functions per chunk at most')
    ap.add_argument('--chunk-bytes', type=int, default=3000000, help='estimated bytes of C per chunk')
    ap.add_argument('--big-fn', type=int, default=300000, help='estimated bytes of C from which a function gets '
                                                               'its own chunk')
    ap.add_argument('--patches', type=Path, help='code patch table (recomp/patches.py)')
    ap.add_argument('--reg-locals', type=int, default=regs.LOCALS,
                    help=f'guest registers per function kept in C locals (recomp/regs.py; default {regs.LOCALS}, 0: none)')
    ap.add_argument('--no-callee-saved-trust', action='store_true',
                    help='reload X19-X29 and SP after every call too, instead of trusting AAPCS64 (slower; for '
                         'telling a broken callee from a generator bug)')
    ap.add_argument('--v-locals', type=int, default=vlocals.LOCALS, choices=range(33), metavar='0..32',
                    help='V registers per function kept in C locals that clang holds in XMM registers, the most used '
                         f'ones (recomp/vlocals.py; default {vlocals.LOCALS}, 0: all in the Cpu)')
    ap.add_argument("--mod-menu-hook", action="store_true", help="validated XCX 2.0.0 registered Online-child insertion")
    ap.add_argument('--avatar-hair-hook', action='store_true',
                    help='does nothing: every lift of the 2.0.0 main has the character creator hooks '
                         '(docs/character-creator.md). Still accepted so that older commands work')
    ap.add_argument('--emit-cache', action='store_true',
                    help=f'skip chunks whose inputs are unchanged since the last run into --out (<mod>/{EMIT_CACHE}); '
                         'for development builds that keep --out between runs')
    args = ap.parse_args()
    opts = {'reg_locals': args.reg_locals, 'callee_saved': not args.no_callee_saved_trust, 'mod_menu_hook': args.mod_menu_hook,
            'v_locals': args.v_locals}

    t0 = time.perf_counter()
    mods = layout(args.exefs)
    if args.mod_menu_hook:
        if args.limit or 'main' not in args.modules.split(','):
            raise SystemExit('Mod menu: main must be generated without --limit')
        main = Module('main', args.exefs / 'main', next(b for n, b, _ in mods if n == 'main'), 'c')
        mod_menu.validate(main, (args.exefs / 'main').read_bytes())
        del main
    write_layout(mods, args.out)
    write_if_changed(args.out / 'mod_menu_config.h', '// ' + GENERATED_MARKER + '\n#pragma once\n#define MOD_MENU_HOOKS ' + str(int(args.mod_menu_hook)) + '\n')
    table = patches.load(args.patches, mods) if args.patches else patches.Table()
    file_cancel.validate_patches(table)
    load_menu.validate_patches(table)
    tutorials.validate_patches(table)
    dev_warp.validate_patches(table)
    cloth_step.validate_patches(table)
    grass_empty.validate_patches(table)
    stack_size.validate_patches(table)
    mod_state.validate_patches(table)
    romfs_mods.validate_patches(table)
    render_lists.validate_patches(table)
    layout_files.validate_patches(table)
    enemy_index.validate_patches(table)
    field.validate_patches(table)
    regions.validate_patches(table)
    session_test.validate_patches(table)
    coop_hooks.validate_patches(table)
    native_ui.validate_patches(table)
    if args.mod_menu_hook:
        mod_menu.validate_patches(table)
    avatar_hair.validate_patches(table)
    avatar_beard.validate_patches(table)
    write_if_changed(args.out / 'patches.h', patches.header_text(table, GENERATED_MARKER))
    want = args.modules.split(',')
    unknown = set(want) - {n for n, _, _ in mods}
    if unknown:
        raise SystemExit(f'not in {args.exefs}: {", ".join(sorted(unknown))}')

    paths, starts_abs, info, tasks = {}, {}, {}, []
    gkey = generator_key(opts) if args.emit_cache else None
    keys, caches = {}, {}   # (module, chunk number): cache key; module: its loaded .emit-cache.json
    for name, base, _ in mods:
        if name not in want:
            continue
        t = time.perf_counter()
        path = args.exefs / name
        mod = Module(name, path, base, 'c')
        # runtime/boot.c turns the creator's capabilities on only in a build whose main_table.c says it has the hooks
        beard_hooks = avatar_beard.verified(mod)
        patches.check(table, mod, name)
        starts, dstats = discover(mod, patches.call_targets(table, name, base))
        est = estimate_sizes(mod, starts)
        abs_starts = mod.lo + starts * 4
        n = len(starts) if not args.limit else min(args.limit, len(starts))
        ends = np.append(abs_starts[1:], mod.hi)
        chunks = partition(est[:n], args.chunk_fns, args.chunk_bytes, args.big_fn)
        moddir = args.out / name
        moddir.mkdir(parents=True, exist_ok=True)
        if args.emit_cache:
            mkey = module_key(path, base, abs_starts)
            sites, spins = table.for_module(name, base), table.spins_for(name, base)
            caches[name] = load_emit_cache(moddir)
        for number, (i0, i1) in enumerate(chunks):
            fns = list(zip(abs_starts[i0:i1].tolist(), ends[i0:i1].tolist()))
            if args.emit_cache and fns:
                keys[name, number] = chunk_key(gkey, mkey, name, number, fns, sites, spins)
            tasks.append((int(est[i0:i1].sum()), (name, number, str(moddir / f'{name}_{number:04d}.c'), fns)))
        paths[name] = (str(path), base)
        starts_abs[name] = abs_starts
        info[name] = {'base': base, 'lo': mod.lo, 'hi': mod.hi, 'emitted': abs_starts[:n].tolist(),
                      'chunks': len(chunks), 'discover': dstats, 'discover_seconds': time.perf_counter() - t,
                      'moddir': moddir, 'beard_hooks': beard_hooks}
        print(f'{name}: {dstats["functions"]} functions ({dstats["seeds"]} seeds, {dstats["rounds"]} rounds), '
              f'{len(chunks)} chunks, discovery {time.perf_counter() - t:.1f}s', file=sys.stderr, flush=True)
        del mod

    # Largest chunks first, so the pool does not end on a long tail.
    tasks.sort(key=lambda t: -t[0])
    results = {name: [] for name in info}
    done_at, errors = {}, []
    t_emit = time.perf_counter()
    if args.emit_cache:   # a chunk whose key matches and whose file is the one the cache recorded keeps its results
        todo = []
        for size, t in tasks:
            name, number, path, _ = t
            hit = caches[name].get(Path(path).name)
            try:
                same = hit['key'] == keys.get((name, number)) and hit['stamp'] == file_stamp(path)
            except (OSError, KeyError, TypeError):   # no entry, a malformed one, no file
                same = False
            if same:
                results[name].append(dict(hit['result'], written=False, error=None, seconds=0.0, stamp=hit['stamp']))
            else:
                todo.append((size, t))
        print(f'emit cache: {len(tasks) - len(todo)}/{len(tasks)} chunks unchanged, emitting {len(todo)}',
              file=sys.stderr, flush=True)
        tasks = todo
    jobs = max(1, min(args.jobs or min(worker_budget(args.free_memory), args.max_jobs or len(tasks)), len(tasks)))
    if tasks:
        print(f'{jobs} worker{"s" * (jobs > 1)}', file=sys.stderr, flush=True)
    count = [0]

    def on_result(r):
        results[r['module']].append(r)
        if r['error']:
            errors.append(r['error'])
        done_at[r['module']] = time.perf_counter() - t_emit
        count[0] += 1
        if count[0] % 200 == 0 or count[0] == len(tasks):
            print(f'emitted {count[0]}/{len(tasks)} chunks, {time.perf_counter() - t_emit:.0f}s', file=sys.stderr,
                  flush=True)

    if tasks and emit([t for _, t in tasks], jobs, (paths, starts_abs, table, opts), on_result) is None:
        return EXIT_MEMORY
    if args.emit_cache:
        for name, rs in results.items():
            moddir = info[name]['moddir']
            entries = {}
            for r in rs:
                key = keys.get((name, r['number']))
                try:   # a file changed since its worker wrote it (another run into --out) is not recorded
                    same = r['stamp'] is not None and file_stamp(moddir / r['file']) == r['stamp']
                except OSError:
                    same = False
                if key is None or r['error'] or not same:
                    continue
                result = {k: v for k, v in r.items() if k not in ('written', 'error', 'seconds', 'stamp')}
                entries[r['file']] = {'key': key, 'stamp': r['stamp'], 'result': result}
            # Chunks in name order; the results keep their own key order, which the manifest's census depends on.
            text = json.dumps({'format': EMIT_CACHE_FORMAT, 'chunks': dict(sorted(entries.items()))}) + '\n'
            try:
                write_if_changed(moddir / EMIT_CACHE, text)
            except OSError as ex:
                errors.append(f'{moddir / EMIT_CACHE}: {ex}')

    for name, d in info.items():
        rs = sorted(results[name], key=lambda r: r['number'])
        moddir = d['moddir']
        stats, unsupported = Counter(), Counter()
        for r in rs:
            stats.update(r['stats'])
            unsupported.update(r['unsupported'])
        t = time.perf_counter()
        table_written = write_if_changed(moddir / f'{name}_table.c', table_text(name, d['emitted'], d['beard_hooks']))
        removed = remove_stale(moddir, name, d['chunks'], errors)
        manifest = {
            'module': name,
            'marker': GENERATED_MARKER,
            'base': f'{d["base"]:#x}',
            'text': [f'{d["lo"]:#x}', f'{d["hi"]:#x}'],
            'function_count': len(d['emitted']),
            'chunks': [r['file'] for r in rs],
            'table': f'{name}_table.c',
            'chunk_info': [{'file': r['file'], 'functions': r['functions'], 'bytes': r['bytes'],
                            'seconds': round(r['seconds'], 2)} for r in rs],
            'stats': {
                **d['discover'],
                'emitted_functions': stats['functions'],
                'instructions': stats['instructions'],
                'jump_tables': stats['jump_tables'],
                'jump_table_targets': stats['jump_table_targets'],
                'all_label_fallbacks': stats['all_label_fallbacks'],
                'br_dispatch': stats['br_dispatch'],
                'traps': stats['traps'],
                'patched_sites': stats['patched_sites'],
                'local_flag_functions': stats['local_flag_functions'],
                'flag_reads_direct': stats['flag_reads_direct'],
                'flag_reads_packed': stats['flag_reads_packed'],
                'flag_entry_functions': stats['flag_entry_functions'],
                'flag_entry_reads': stats['flag_entry_reads'],
                'flag_reads_after_call': stats['flag_reads_after_call'],
                'flag_publishing_exits': stats['flag_publishing_exits'],
                'fcmp_bcond_direct': stats['fcmp_bcond_direct'],
                'spin_gates': stats['spin_gates'],
                'unsupported': stats['unsupported'],
                'external_branches': stats['external_branches'],
                'external_calls': stats['external_calls'],
                'c_bytes': sum(r['bytes'] for r in rs),
                'largest_chunk_bytes': max((r['bytes'] for r in rs), default=0),
                'chunks_written': sum(r['written'] for r in rs) + table_written,
                'stale_chunks_removed': removed,
                **{k: v for k, v in sorted(stats.items()) if k.startswith('v_')},   # recomp/vlocals.py
            },
            'unsupported_census': dict(unsupported.most_common(50)),
            'timings': {
                'discover_s': round(d['discover_seconds'], 2),
                'emit_wall_s': round(done_at.get(name, 0.0), 2),
                'emit_worker_s': round(sum(r['seconds'] for r in rs), 2),
                'table_s': round(time.perf_counter() - t, 2),
            },
        }
        write_if_changed(moddir / 'manifest.json', json.dumps(manifest, indent=1) + '\n')
        s = manifest['stats']
        print(f'{name}: {s["emitted_functions"]} functions, {len(rs)} chunks, {s["c_bytes"] / 1e6:.0f} MB of C, '
              f'{s["jump_tables"]} jump tables, {s["all_label_fallbacks"]} all-label fallbacks, '
              f'{s["br_dispatch"]} br via dispatch, {s["traps"]} traps ({s["unsupported"]} unsupported)',
              file=sys.stderr)
    print(f'total {time.perf_counter() - t0:.0f}s', file=sys.stderr)
    if errors:
        print(f'{len(errors)} files could not be written or removed (held open by another process?):',
              file=sys.stderr)
        for e in errors:
            print(f'  {e}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except MemoryError as ex:
        print(f'out of memory ({ex})', file=sys.stderr)
        sys.exit(EXIT_MEMORY)
