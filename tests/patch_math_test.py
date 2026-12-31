"""Tests for runtime/patch_math.h, recomp/patches.py @c: helper calls, gen.Emitter lowering, vlocals compatibility,
and zero-call machine-code generation. No game files required.

    python tests/patch_math_test.py -v
"""
import decimal
import fractions
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'recomp'))

import gen  # noqa: E402
import patches  # noqa: E402
import vlocals  # noqa: E402
from module import Module  # noqa: E402


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def tool(name, path=None):
    for cand in (f'llvm-{name}', name):
        p = shutil.which(cand, path=path)
        if p:
            return p
    return None


def f2u(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def u2f(u):
    return struct.unpack('<f', struct.pack('<I', u & 0xFFFFFFFF))[0]


def f32_round_nearest_even_frac(val):
    """Exact nearest-even IEEE-754 binary32 rounding for a non-negative Fraction, returning (cr_u, lo_u, hi_u)."""
    if val <= 0:
        return 0, 0, 0
    max_f = fractions.Fraction.from_float(u2f(0x7F7FFFFF))
    if val > max_f:
        return 0x7F800000, 0x7F7FFFFF, 0x7F800000
    f = float(val)
    u = 0 if f == 0.0 else f2u(f)

    def exact(bits):
        return fractions.Fraction.from_float(u2f(bits))

    lo, hi = u, u
    while exact(lo) > val and lo > 0:
        lo -= 1
    while exact(hi) < val and hi < 0x7F800000:
        hi += 1
    if lo == hi:
        return lo, lo, lo
    while lo + 1 < hi:
        mid = (lo + hi) // 2
        if exact(mid) <= val:
            lo = mid
        else:
            hi = mid
    if exact(lo) == val:
        return lo, lo, lo
    if exact(hi) == val:
        return hi, hi, hi
    d_lo = val - exact(lo)
    d_hi = exact(hi) - val
    if d_lo < d_hi:
        cr = lo
    elif d_hi < d_lo:
        cr = hi
    else:
        cr = lo if (lo & 1) == 0 else hi
    return cr, lo, hi


def f32_round_nearest_even_dec(dval):
    """Round a positive high-precision Decimal to nearest-even binary32, returning (cr_u, lo_u, hi_u)."""
    if dval <= 0:
        return 0, 0, 0
    if dval >= decimal.Decimal('3.4028234663852886e+38'):
        return 0x7F800000, 0x7F7FFFFF, 0x7F800000
    f = float(dval)
    if f == 0.0:
        return 0, 0, 1
    u = f2u(f)

    def exact_dec(bits):
        return decimal.Decimal.from_float(u2f(bits))

    lo, hi = u, u
    while exact_dec(lo) > dval and lo > 0:
        lo -= 1
    while exact_dec(hi) < dval and hi < 0x7F800000:
        hi += 1
    if lo == hi:
        return lo, lo, lo
    while lo + 1 < hi:
        mid = (lo + hi) // 2
        if exact_dec(mid) <= dval:
            lo = mid
        else:
            hi = mid
    d_lo = dval - exact_dec(lo)
    d_hi = exact_dec(hi) - dval
    if d_lo < d_hi:
        cr = lo
    elif d_hi < d_lo:
        cr = hi
    else:
        cr = lo if (lo & 1) == 0 else hi
    return cr, lo, hi


def build_oracle_file(path):
    """Generate oracle vectors: exact Fraction for integer exponents (no midpoint/exact-power drift) and 90-digit
    Decimal for fractional exponents. Returns total vector count."""
    ctx = decimal.getcontext()
    old_prec = ctx.prec
    ctx.prec = 90
    try:
        d_bits = sorted({
            # Subnormals and tiny normals
            0x00000001, 0x00000007, 0x00001000, 0x003FFFFF, 0x007FFFFF,
            0x00800000, 0x00800001, 0x01000000, 0x0A3D70A4,  # ~1e-32
            # Known libm powf > 0.5 ULP discrepancy trap
            0x3EAC67D4,
            # Small gains (tests -expm1/log1p cancellation resistance)
            f2u(1e-20), f2u(1e-12), f2u(1e-9), f2u(1e-8), f2u(2.9802322e-8), f2u(1e-7), f2u(1e-6), f2u(1e-4), f2u(1e-3),
            # Dense grid across (0, 1) including mantissa threshold sqrt(0.5) / sqrt(2) boundaries
            *[f2u(i / 64.0) for i in range(1, 64)],
            0x3E7FFFFF, 0x3E800000, 0x3E800001,
            0x3F3504F2, 0x3F3504F3, 0x3F3504F4,
            f2u(0.9), f2u(0.95), f2u(0.99), f2u(0.999), f2u(0.9999),
            0x3F7FFFFE, 0x3F7FFFFF,
        })
        fps_list = (15, 20, 30, 45, 60, 73, 90, 120, 144, 165, 180, 240, 360)
        s_bits = sorted({
            *[f2u(30.0 / fps) for fps in fps_list],
            *[f2u(u2f(f2u(1.0 / fps)) * 30.0) for fps in fps_list],
            0x3EAAAAAB,  # known libm powf trap scale
            f2u(2.5), f2u(5.0), f2u(30.0), f2u(1000.0), f2u(1e-6),
        })
        one_d = decimal.Decimal(1)
        one_f = fractions.Fraction(1)
        lines = []
        for du in d_bits:
            df = u2f(du)
            dv = decimal.Decimal.from_float(df)
            fv = fractions.Fraction.from_float(df)
            ln_d = dv.ln()
            ln_1md = (one_d - dv).ln()
            for su in s_bits:
                if su == 0x3F800000:
                    lines.append(f'0 {du:x} {su:x} {du:x} {du:x} {du:x}\n')
                    lines.append(f'1 {du:x} {su:x} {du:x} {du:x} {du:x}\n')
                    continue
                sf = u2f(su)
                if sf.is_integer() and 1 <= int(sf) <= 100:
                    n = int(sf)
                    cr, lo, hi = f32_round_nearest_even_frac(fv ** n)
                    lines.append(f'0 {du:x} {su:x} {lo:x} {hi:x} {cr:x}\n')
                    cr, lo, hi = f32_round_nearest_even_frac(one_f - (one_f - fv) ** n)
                    lines.append(f'1 {du:x} {su:x} {lo:x} {hi:x} {cr:x}\n')
                else:
                    sv = decimal.Decimal.from_float(sf)
                    cr, lo, hi = f32_round_nearest_even_dec((sv * ln_d).exp())
                    lines.append(f'0 {du:x} {su:x} {lo:x} {hi:x} {cr:x}\n')
                    cr, lo, hi = f32_round_nearest_even_dec(one_d - (sv * ln_1md).exp())
                    lines.append(f'1 {du:x} {su:x} {lo:x} {hi:x} {cr:x}\n')
        Path(path).write_text(''.join(lines), encoding='utf-8')
        return len(lines)
    finally:
        ctx.prec = old_prec


def make_synth_nso(funcs):
    """Build a minimal uncompressed NSO containing {offset: [u32 words]} in .text."""
    text = bytearray(0x1000)
    struct.pack_into('<II', text, 0, 0x14000002, 0x1000)
    for off, words in funcs.items():
        for i, w in enumerate(words):
            struct.pack_into('<I', text, off + 4 * i, w)
    rodata = bytearray(0x1000)
    end = 0x3000
    struct.pack_into('<4s6i', rodata, 0, b'MOD0', 0x2000 - 0x1000, end - 0x1000, end - 0x1000,
                     end - 0x1000, end - 0x1000, end - 0x1000)
    data = bytearray(0x1000)
    hdr = bytearray(0x100)
    hdr[0:4] = b'NSO0'
    for i, (seg, mem) in enumerate(((text, 0), (rodata, 0x1000), (data, 0x2000))):
        struct.pack_into('<III', hdr, 0x10 + 0x10 * i, 0x100 + 0x1000 * i, mem, len(seg))
        struct.pack_into('<I', hdr, 0x60 + 4 * i, len(seg))
    return bytes(hdr + text + rodata + data)


class PatchMathParserTest(unittest.TestCase):
    MODS = [
        ('main', 0x7000000000, 0x47bf000),
        ('subsdk0', 0x7004800000, 0x700000),
        ('sdk', 0x7005000000, 0xd00000),
    ]

    def _load(self, line):
        with tempfile.TemporaryDirectory(prefix='pm-parse-') as td:
            p = Path(td) / 'p.txt'
            p.write_text(f'set x XCX_X 0\n{line}\n', encoding='utf-8')
            return patches.load(p, self.MODS)

    def test_valid_calls_and_lowering(self):
        t = self._load(
            'site x main 100 1e223863 '
            '@c:s2=ema_keep(s2,p+0x4c) '
            '@c:s3=ema_gain(s4,s5) '
            '@c:s6,s7=ema_pair(s8,p+0x0) '
            '@c:s0=ema_keep_dt30(s17,s16,s0) '
            '@c:s1=ema_keep(p+0x40,p+0x4c) '
            '@c:s2=nlerp_gain(s2,s0,p+0x4c) '
            '1e223863'
        )
        m = t.for_module('main', 0x7000000000)
        words = m[0x7000000100][0][1]
        self.assertEqual(len(words), 7)
        self.assertEqual(patches.emit_call_c(words[0]),
                         f'FP_SETS(2, rt_ema_keep(VSF32(2), rt_patch_load_f32({t.page + 0x4c:#x}ull)));')
        self.assertEqual(patches.emit_call_c(words[1]), 'FP_SETS(3, rt_ema_gain(VSF32(4), VSF32(5)));')
        self.assertEqual(patches.emit_call_c(words[2]),
                         f'{{ RtPairF32 _r = rt_ema_pair(VSF32(8), rt_patch_load_f32({t.page:#x}ull)); '
                         'FP_SETS(6, _r.a); FP_SETS(7, _r.b); }')
        self.assertEqual(patches.emit_call_c(words[3]),
                         'FP_SETS(0, rt_ema_keep_dt30(VSF32(17), VSF32(16), VSF32(0)));')
        self.assertEqual(patches.emit_call_c(words[4]),
                         f'FP_SETS(1, rt_ema_keep(rt_patch_load_f32({t.page + 0x40:#x}ull), '
                         f'rt_patch_load_f32({t.page + 0x4c:#x}ull)));')
        self.assertEqual(patches.emit_call_c(words[5]),
                         f'FP_SETS(2, rt_nlerp_gain(VSF32(2), VSF32(0), rt_patch_load_f32({t.page + 0x4c:#x}ull)));')

    def test_unresolved_page_arg_rejected(self):
        op = patches.parse_call('@c:s2=ema_keep(s2,p+0x4c)')
        with self.assertRaises(patches.PatchError):
            patches.emit_call_c(op)

    def test_local_branch_around_call_slot(self):
        t = self._load('site x main 100 1e223863 14000000@2 @c:s2=ema_keep(s2,p+0x4c) 1e223863')
        words = t.for_module('main', 0x7000000000)[0x7000000100][0][1]
        self.assertEqual(words[0], ('to', 0x14000000, 2))
        self.assertEqual(words[1][0], 'call')
        self.assertEqual(words[2], 0x1e223863)

    def test_real_patches_upd_sites(self):
        t = patches.load(ROOT / 'recomp' / 'patches-upd.txt', self.MODS)
        m = t.for_module('main', 0x7000000000)
        p4c = f'rt_patch_load_f32({t.page + 0x4c:#x}ull)'
        # Existing + #672 ema_keep_dt30 sites
        self.assertEqual(m[0x70002447dc][0][1], [0x1e204010, 0x1e204051, 0x1e200840])
        self.assertEqual(m[0x70002447f4][0][1][0], 0x1e220800)
        self.assertEqual(patches.emit_call_c(m[0x70002447f4][0][1][1]),
                         'FP_SETS(0, rt_ema_keep_dt30(VSF32(17), VSF32(16), VSF32(0)));')
        for save_off, eval_off in ((0x243778, 0x243780), (0x2439a0, 0x2439a8), (0x244120, 0x244128)):
            self.assertEqual(m[0x7000000000 + save_off][0][1], [0x1e204010, 0x1e204031, 0x1e200820])
            w = m[0x7000000000 + eval_off][0][1]
            self.assertEqual(w[0], 0x1e210800)
            self.assertEqual(patches.emit_call_c(w[1]),
                             'FP_SETS(0, rt_ema_keep_dt30(VSF32(17), VSF32(16), VSF32(0)));')
        # Banking + #672 art aim-window yaw ema_keep sites
        w_20cdf0 = m[0x700020cdf0][0][1]
        self.assertEqual(patches.emit_call_c(w_20cdf0[0]), f'FP_SETS(2, rt_ema_keep(VSF32(2), {p4c}));')
        self.assertEqual(w_20cdf0[1], 0x1e223863)
        for off, orig_w, div_w, sub_w in (
            (0x23239c, 0x1f080409, 0x1e301810, 0x1e303829),
            (0x23a760, 0x1f08046a, 0x1e301870, 0x1e30382a),
        ):
            w = m[0x7000000000 + off][0][1]
            self.assertEqual(w[:11], [
                orig_w, 0x1e202108, ('to', 0x5400000d, 13), 0x1e212100, ('to', 0x5400000a, 13),
                0x1e27d010, 0x1e300911, 0x1e212220, ('to', 0x54000000, 13), 0x1e214210, div_w,
            ])
            self.assertEqual(len(w), 13)
            self.assertEqual(patches.emit_call_c(w[11]), 'FP_SETS(16, rt_ema_keep(VSF32(16), VSF32(17)));')
            self.assertEqual(w[12], sub_w)
        # #672 Skell terrain-tilt ema_pair sites
        self.assertEqual(patches.emit_call_c(m[0x7000224dd0][0][1][0]),
                         f'{{ RtPairF32 _r = rt_ema_pair(VSF32(1), {p4c}); FP_SETS(1, _r.a); FP_SETS(2, _r.b); }}')
        w_224ff0 = m[0x7000224ff0][0][1]
        self.assertEqual(patches.emit_call_c(w_224ff0[0]),
                         f'{{ RtPairF32 _r = rt_ema_pair(VSF32(8), {p4c}); FP_SETS(3, _r.a); FP_SETS(2, _r.b); }}')
        self.assertEqual(w_224ff0[1], 0x1e230824)
        # #672 Skell terrain-tilt 0.6/0.4 + 3D Flight pitch ema_gain sites
        self.assertEqual(patches.emit_call_c(m[0x7000224e28][0][1][1]), f'FP_SETS(1, rt_ema_gain(VSF32(1), {p4c}));')
        self.assertEqual(patches.emit_call_c(m[0x700022ae8c][0][1][0]), f'FP_SETS(2, rt_ema_gain(VSF32(2), {p4c}));')
        self.assertEqual(patches.emit_call_c(m[0x700022af68][0][1][0]), f'FP_SETS(2, rt_ema_gain(VSF32(2), {p4c}));')
        # #701 Ordinary field camera & event-start fade sites (all 14 sites: original words + full replacements)
        orig = {off: alts[0][2] for off, alts in t.sites['main'].items()}
        expected_orig = {
            0xa817c: 0x4f829021, 0xa841c: 0x1f012061, 0xa8e7c: 0x1e3e1001, 0xa9278: 0x1e203820,
            0xa9390: 0x1e212800, 0xa9abc: 0x1e2e1001, 0xa9b38: 0x1f020400, 0xa9c44: 0x4f829080,
            0xa9e88: 0xbd41b260, 0xa9fac: 0xbd41b663, 0xaa000: 0xbd41ba63, 0xaa0b8: 0x1e3e1000,
            0xab5b0: 0x1e270102, 0xb426c: 0x1e210808,
        }
        for off, want_orig in expected_orig.items():
            self.assertEqual(orig[off], want_orig, f'orig mismatch at {off:#x}')
        w_a817c = m[0x70000a817c][0][1]
        self.assertEqual(len(w_a817c), 2)
        self.assertEqual(patches.emit_call_c(w_a817c[0]), f'FP_SETS(16, rt_ema_gain(VSF32(2), {p4c}));')
        self.assertEqual(w_a817c[1], 0x4f909021)
        w_a841c = m[0x70000a841c][0][1]
        self.assertEqual(len(w_a841c), 3)
        self.assertEqual(w_a841c[0], 0x1f012061)
        self.assertEqual(patches.emit_call_c(w_a841c[1]), f'FP_SETS(1, rt_ema_gain(VSF32(1), {p4c}));')
        self.assertEqual(patches.emit_call_c(w_a841c[2]), f'FP_SETS(2, rt_ema_gain(VSF32(2), {p4c}));')
        # Whole 30 Hz tick sites read page[+0x90] (adrp x10, <page>; ldr w10, [x10, #0x90] == 0xb940914a)
        self.assertEqual(m[0x70000a8e7c][0][1], [patches.adrp(0x70000a8e7c, t.page, 10), 0xb940914a, 0x1e230141, 0x1e214021])
        self.assertEqual(m[0x70000a9abc][0][1], [patches.adrp(0x70000a9abc, t.page, 10), 0xb940914a, 0x1e230141])
        # Continuous page[+0x4c] zoom & landing countdown sites (including resolved ADRP register)
        self.assertEqual(m[0x70000a9278][0][1], [patches.adrp(0x70000a9278, t.page, 8), 0xbd404d10, 0x1e300800, 0x1e203820])
        self.assertEqual(m[0x70000a9390][0][1], [patches.adrp(0x70000a9390, t.page, 8), 0xbd404d10, 0x1e300800, 0x1e212800])
        self.assertEqual(m[0x70000aa0b8][0][1], [patches.adrp(0x70000aa0b8, t.page, 10), 0xbd404d40, 0x1e214000])
        # Field follow camera EMAs + nlerp_gain + roll smoother + event-start fade
        w_a9b38 = m[0x70000a9b38][0][1]
        self.assertEqual(len(w_a9b38), 2)
        self.assertEqual(patches.emit_call_c(w_a9b38[0]), f'FP_SETS(16, rt_ema_gain(VSF32(2), {p4c}));')
        self.assertEqual(w_a9b38[1], 0x1f100400)
        w_a9c44 = m[0x70000a9c44][0][1]
        self.assertEqual(len(w_a9c44), 2)
        self.assertEqual(patches.emit_call_c(w_a9c44[0]), f'FP_SETS(2, rt_nlerp_gain(VSF32(2), VSF32(0), {p4c}));')
        self.assertEqual(w_a9c44[1], 0x4f829080)
        for off, orig_w, dst in (
            (0xa9e88, 0xbd41b260, 0),
            (0xa9fac, 0xbd41b663, 3),
            (0xaa000, 0xbd41ba63, 3),
            (0xab5b0, 0x1e270102, 2),
        ):
            w = m[0x7000000000 + off][0][1]
            self.assertEqual(len(w), 2)
            self.assertEqual(w[0], orig_w)
            self.assertEqual(patches.emit_call_c(w[1]), f'FP_SETS({dst}, rt_ema_gain(VSF32({dst}), {p4c}));')
        self.assertEqual(m[0x70000b426c][0][1], [0x5ea0d801, 0x529999c9, 0x72a7b989, 0x1e270128, 0x2ea11c08])
        # Emitters that ignore the scaled step (Soul Voice rings): s10 *= page[+0x4c], left out in a pre-warm (x20 set)
        self.assertEqual(orig[0x286974], 0xb4000860)
        self.assertEqual(m[0x7000286974][0][1], [
            ('to', 0xb5000014, 4), patches.adrp(0x7000286974, t.page, 8), 0xbd404d00, 0x1e20094a, 0xb4000860])
        # A model's settle loop (#684): s0 negated while w19 > 16 and page[+0x4c] < 1.0, noted at [sp, #0x18] before the
        # flags are set again, and read by each of the ten slots, which then keep 1/30 s
        self.assertEqual(orig[0x115360], 0x1e204120)
        self.assertEqual(m[0x7000115360][0][1], [
            0x1e204120, 0x51004668, ('to', 0x37f80008, 10), patches.adrp(0x7000115360, t.page, 8), 0xbd404d10, 0x1e2e1011,
            0x2eb0e630, 0x1e214011, 0x2e601e30, 0x1e204200])
        self.assertEqual(orig[0x115480], 0x1e202008)
        self.assertEqual(m[0x7000115480][0][1], [0x0ea0e810, 0x1e260208, 0xb9001be8, 0x1e202008])
        for off in (0x115600, 0x11562c, 0x115658, 0x115684, 0x1156b0, 0x1156dc, 0x115708, 0x115734, 0x115760, 0x115790):
            self.assertEqual(orig[off], 0x72a7a108)
            self.assertEqual(m[0x7000000000 + off][0][1], [
                0x72a7a108, 0xb9401be9, ('to', 0x35000009, 5), patches.adrp(0x7000000000 + off, t.page, 8), 0xb9407908])
        # Every allow-listed helper in PATCH_HELPERS has at least one caller in patches-upd.txt
        used = {w[1] for alts in m.values() for _, repl in alts for w in repl
                if isinstance(w, tuple) and w[0] == 'call'}
        self.assertEqual(used, set(patches.PATCH_HELPERS))

    def test_invalid_calls_rejected(self):
        bad = [
            '@c:s0=unknown(s0,s1)',
            '@c:s32=ema_keep(s0,s1)',
            '@c:s0=ema_keep(s0,p+0x4e)',      # unaligned
            '@c:s0=ema_keep(s0,p+0x1000)',    # out of patch page
            '@c:s0=ema_keep(s0,foo())',       # no arbitrary expressions
            '@c:s2,s2=ema_pair(s3,p+0x4c)',   # aliasing destination regs
            '@c:s0=ema_pair(s3,p+0x4c)',      # wrong output count
            '@c:s0,s1=ema_keep(s3,p+0x4c)',   # wrong output count
            '@c:s0=ema_keep_dt30(s1,s2)',     # wrong arity
            '@c:s0=ema_keep(s0,s1,s2)',       # wrong arity
            '@c:s2=nlerp_gain(s2,p+0x4c)',         # wrong arity (too few)
            '@c:s2=nlerp_gain(s2,s0,p+0x4c,s1)',   # wrong arity (too many)
            '@c:s2,s3=nlerp_gain(s2,s0,p+0x4c)',   # wrong output count
        ]
        for tok in bad:
            with self.subTest(tok=tok):
                with self.assertRaises(patches.PatchError):
                    self._load(f'site x main 100 1e223863 {tok}')

    def test_vlocals_stays_enabled(self):
        fn = (
            'void f_700020cdd0(Cpu *c_) { Cpu *const c = rt_cpu_rebase(c_);\n'
            '    FN_ENTER(0x700020cdd0ull);\n'
            '    FP_SETS(2, rt_ema_keep(VSF32(2), rt_patch_load_f32(0x700010004cull)));\n'
            '    FP_SETS(3, rt_ema_gain(VSF32(3), VSF32(4)));\n'
            '    { RtPairF32 _r = rt_ema_pair(VSF32(5), rt_patch_load_f32(0x700010004cull)); FP_SETS(5, _r.a); FP_SETS(6, _r.b); }\n'
            '    FP_SETS(0, rt_ema_keep_dt30(VSF32(17), VSF32(16), VSF32(0)));\n'
            '    FP_SETS(2, rt_nlerp_gain(VSF32(2), VSF32(0), rt_patch_load_f32(0x700010004cull)));\n'
            '    return;\n'
            '}\n'
        )
        st = Counter()
        out = vlocals.rewrite(fn, 8, st)
        self.assertEqual(st['v_local_functions'], 1, out)
        self.assertEqual(st['v_hook_functions'], 0, out)
        self.assertEqual(st['v_unsupported_functions'], 0, out)
        self.assertIn('const unsigned VMASK = ', out)


@unittest.skipUnless(platform.machine().lower() in ('amd64', 'x86_64'), 'x86-64 only')
class PatchMathRuntimeTest(unittest.TestCase):
    WFLAGS = ['-std=gnu11', '-fno-strict-aliasing', '-Wall', '-Wextra',
              '-Wno-unused-parameter', '-Wno-bitwise-instead-of-logical', '-Werror']

    def setUp(self):
        self.cc = clang()
        if not self.cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        self.work = ROOT / 'build' / 'test' / 'patch_math'
        self.work.mkdir(parents=True, exist_ok=True)
        self.env = dict(os.environ)
        if os.name == 'nt':
            self.env['PATH'] = str(Path(self.cc).parent) + os.pathsep + self.env.get('PATH', '')

    def _host_supports_v3(self):
        probe_c = self.work / 'cpu_v3_probe.c'
        probe_exe = self.work / ('cpu_v3_probe.exe' if os.name == 'nt' else 'cpu_v3_probe')
        probe_c.write_text('int main(void) { return (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) ? 0 : 1; }\n',
                           encoding='utf-8')
        subprocess.run([self.cc, '-O1', '-march=x86-64-v2', str(probe_c), '-o', str(probe_exe)],
                       check=True, env=self.env)
        return subprocess.run([str(probe_exe)], env=self.env).returncode == 0

    def test_accuracy_edges_and_vlocals(self):
        oracle = self.work / 'oracle.txt'
        n_vecs = build_oracle_file(oracle)
        exe = self.work / ('patch_math_check.exe' if os.name == 'nt' else 'patch_math_check')
        configs = [
            ['-O0', '-DRT_VLOCALS=1'],
            ['-O1', '-march=x86-64-v2', '-DRT_VLOCALS=1'],
            ['-O2', '-march=x86-64-v2', '-DRT_VLOCALS=1'],
            ['-O2', '-march=x86-64-v2'],   # plain c->v mode (RT_VLOCALS undefined)
        ]
        if self._host_supports_v3():
            configs += [
                ['-O1', '-march=x86-64-v3', '-DRT_VLOCALS=1'],
                ['-O2', '-march=x86-64-v3', '-DRT_VLOCALS=1'],
            ]
        for flags in configs:
            subprocess.run(
                [self.cc, *flags, *self.WFLAGS, '-I', str(ROOT / 'runtime'),
                 str(ROOT / 'tests' / 'patch_math_check.c'), '-o', str(exe)],
                check=True, env=self.env,
            )
            for fz in (0, 1):
                with self.subTest(flags=flags, fz=fz):
                    r = subprocess.run([str(exe), str(fz), str(oracle), str(n_vecs)],
                                       capture_output=True, text=True, env=self.env, timeout=60)
                    self.assertEqual(r.returncode, 0, f'{flags} fz={fz}: {r.stdout}{r.stderr}')
        # Verify empty/truncated oracle is rejected
        empty = self.work / 'empty.txt'
        empty.write_text('', encoding='utf-8')
        r = subprocess.run([str(exe), '0', str(empty), str(n_vecs)], capture_output=True, text=True, env=self.env)
        self.assertNotEqual(r.returncode, 0, 'empty oracle must fail')

    def test_emitter_end_to_end_execution(self):
        """Lift synthetic functions matching 2447dc..24480c, 20cdf0..20ce00, ema_pair, and Local-branch + @c: through
        real gen.Emitter for both v_locals=0 and v_locals=8, then compile and execute them."""
        # f_100: bone-chain sequence (2447dc..24480c):
        #   s0 = dt, s2 = d, s1 = target, s4 = old -> s3 = old * w + target * (1 - w)
        f100 = [
            0x1e200840,  # 0x100: fmul s0, s2, s0      (patched like 2447dc)
            0x1e27d002,  # 0x104: fmov s2, #30.0
            0x1e220800,  # 0x108: fmul s0, s0, s2      (patched like 2447f4)
            0x1e2e1002,  # 0x10c: fmov s2, #1.0
            0x1e203842,  # 0x110: fsub s2, s2, s0
            0x1e220821,  # 0x114: fmul s1, s1, s2
            0x1f000483,  # 0x118: fmadd s3, s4, s0, s1
            0xd65f03c0,  # 0x11c: ret
        ]
        # f_140: banking sequence (20cdf0..20ce00):
        #   s0 = target, s1 = cur, s2 = alpha, s3 = 1.0 -> s0 = target * (1 - alpha') + cur * alpha'
        f140 = [
            0x1e223863,  # 0x140: fsub s3, s3, s2      (patched like 20cdf0)
            0x1e220824,  # 0x144: fmul s4, s1, s2
            0x1f031000,  # 0x148: fmadd s0, s0, s3, s4
            0xd65f03c0,  # 0x14c: ret
        ]
        # f_180: ema_pair + Local branch skipping @c: when w0 != 0
        f180 = [
            0xd503201f,  # 0x180: nop                  (patched with ema_pair)
            0xd503201f,  # 0x184: nop                  (patched with cbnz w0,@2 + @c:s5=ema_keep(s5,s6))
            0xd65f03c0,  # 0x188: ret
        ]
        # f_1c0: art aim-window yaw sequence (23239c..2323bc):
        #   s0 = -30 * d, s1 = 1.0, s8 = dt -> s9 = clamp(turn, 0, 1)
        f1c0 = [
            0x1f080409,  # 0x1c0: fmadd s9, s0, s8, s1  (patched like 23239c)
            0x2f00e400,  # 0x1c4: movi d0, #0
            0x1e202128,  # 0x1c8: fcmp s9, #0.0
            0x54000084,  # 0x1cc: b.mi +0x10 (0x1dc)
            0x1e212120,  # 0x1d0: fcmp s9, s1
            0x1e204020,  # 0x1d4: fmov s0, s1
            0x5400004d,  # 0x1d8: b.le +0x8 (0x1e0)
            0x1e204009,  # 0x1dc: fmov s9, s0
            0xd65f03c0,  # 0x1e0: ret
        ]
        # f_200: Skell 3D Flight pitch sequence (22ae8c..22ae98):
        #   s0 = cur, s1 = target, s2 = 0.3f, w8 = 0x3f333333 -> s0 = cur * (1 - g') + target * g'
        f200 = [
            0x1e220824,  # 0x200: fmul s4, s1, s2       (patched like 22ae8c)
            0x1e270102,  # 0x204: fmov s2, w8           (patched like 22ae90)
            0x1f021000,  # 0x208: fmadd s0, s0, s2, s4
            0xd65f03c0,  # 0x20c: ret
        ]
        # f_240: on-foot art aim-window yaw sequence (23a760..23a77c):
        #   s0 = 0.0, s1 = 1.0, s3 = -30 * d, s8 = dt -> s10 = clamp(turn, 0, 1)
        f240 = [
            0x1f08046a,  # 0x240: fmadd s10, s3, s8, s1 (patched like 23a760)
            0x1e202148,  # 0x244: fcmp s10, #0.0
            0x54000084,  # 0x248: b.mi +0x10 (0x258)
            0x1e212140,  # 0x24c: fcmp s10, s1
            0x1e204020,  # 0x250: fmov s0, s1
            0x5400004d,  # 0x254: b.le +0x8 (0x25c)
            0x1e20400a,  # 0x258: fmov s10, s0
            0xd65f03c0,  # 0x25c: ret
        ]
        # f_280: Skell terrain-tilt 224dd0..224ddc (ema_pair aliasing s1 + p+0x4c):
        #   s0 = old, s1 = r, s13 = 1.0, s14 = target -> s9 = target * (1 - r') + old * r'
        f280 = [
            0x1e2139a2,  # 0x280: fsub s2, s13, s1      (patched like 224dd0)
            0x1e210803,  # 0x284: fmul s3, s0, s1
            0x1f020dc9,  # 0x288: fmadd s9, s14, s2, s3
            0xd65f03c0,  # 0x28c: ret
        ]
        # f_2c0: Skell terrain-tilt 224fdc/224ff0..224ff8 (ema_pair preserving s8 + p+0x4c):
        #   s0 = target, s1 = old, s8 = r, s10 = 1.0 -> s0 = target * (1 - r') + old * r'
        f2c0 = [
            0x1e283942,  # 0x2c0: fsub s2, s10, s8
            0x1e280824,  # 0x2c4: fmul s4, s1, s8       (patched like 224ff0)
            0x1f021000,  # 0x2c8: fmadd s0, s0, s2, s4
            0xd65f03c0,  # 0x2cc: ret
        ]
        # f_300: Synthetic normalization kernel for a9c44..a9c9c (interpolated blend + frsqrte/frsqrts normalize):
        #   s0 = |t - u|, v1 = u, s2 = g, v4 = t - u -> v0 = normalize(u + (t - u) * nlerp_gain(g, |t - u|, scale))
        f300 = [
            0x4f829080,  # 0x300: fmul v0.4s, v4.4s, v2.s[0]  (patched like a9c44)
            0x4e21d400,  # 0x304: fadd v0.4s, v0.4s, v1.4s
            0x6e20dc01,  # 0x308: fmul v1.4s, v0.4s, v0.4s
            0x2e21d422,  # 0x30c: faddp v2.2s, v1.2s, v1.2s
            0x6e014021,  # 0x310: ext v1.16b, v1.16b, v1.16b, #8
            0x0e21d441,  # 0x314: fadd v1.2s, v2.2s, v1.2s
            0x2ea1d822,  # 0x318: frsqrte v2.2s, v1.2s
            0x2e21dc43,  # 0x31c: fmul v3.2s, v2.2s, v1.2s
            0x0ea3fc43,  # 0x320: frsqrts v3.2s, v2.2s, v3.2s
            0x2e23dc43,  # 0x324: fmul v3.2s, v2.2s, v3.2s
            0x2e23dc21,  # 0x328: fmul v1.2s, v1.2s, v3.2s
            0x0ea1fc61,  # 0x32c: frsqrts v1.2s, v3.2s, v1.2s
            0x2e21dc61,  # 0x330: fmul v1.2s, v3.2s, v1.2s
            0x4f819000,  # 0x334: fmul v0.4s, v0.4s, v1.s[0]
            0xd65f03c0,  # 0x338: ret
        ]
        # f_340: Camera-bob EMA (a817c..a818c): scratch s16 must preserve v2.s[1] threshold lane
        f340 = [
            0x4f829021,  # 0x340: fmul v1.4s, v1.4s, v2.s[0]  (patched like a817c)
            0x4e21d400,  # 0x344: fadd v0.4s, v0.4s, v1.4s
            0x5e0c0401,  # 0x348: mov s1, v0.s[1]
            0x5e0c0440,  # 0x34c: mov s0, v2.s[1]
            0xd65f03c0,  # 0x350: ret
        ]
        # f_380: Look-at XZ/Y EMA (a8400..a8420): @c:ema_gain must preserve live NZCV for fcsel at a8420
        f380 = [
            0x7100011f,  # 0x380: cmp w8, #0
            0x1e2e1000,  # 0x384: fmov s0, #1.0
            0x1f012442,  # 0x388: fmadd s2, s2, s1, s9
            0x1f012061,  # 0x38c: fmadd s1, s3, s1, s8        (patched like a841c)
            0x1e200c42,  # 0x390: fcsel s2, s2, s0, eq
            0xd65f03c0,  # 0x394: ret
        ]
        # f_3c0: Event-start actor/group opacity fade duration (b4268..b4270): exact 0x3dccccce vs 0.0 preservation
        f3c0 = [
            0x1e211001,  # 0x3c0: fmov s1, #3.0
            0x1e210808,  # 0x3c4: fmul s8, s0, s1             (patched like b426c)
            0xd65f03c0,  # 0x3c8: ret
        ]
        nso_bytes = make_synth_nso({
            0x100: f100, 0x140: f140, 0x180: f180, 0x1c0: f1c0,
            0x200: f200, 0x240: f240, 0x280: f280, 0x2c0: f2c0,
            0x300: f300, 0x340: f340, 0x380: f380, 0x3c0: f3c0,
        })
        nso_path = self.work / 'e2e_main'
        nso_path.write_bytes(nso_bytes)
        base = 0x7000000000
        ptxt = self.work / 'e2e_patches.txt'
        ptxt.write_text(
            'set xcx60 XCX_60 1\n'
            'site xcx60 main 100 1e200840 1e204010 1e204051 1e200840\n'
            'site xcx60 main 108 1e220800 1e220800 @c:s0=ema_keep_dt30(s17,s16,s0)\n'
            'site xcx60 main 140 1e223863 @c:s2=ema_keep(s2,p+0x4c) 1e223863\n'
            'site xcx60 main 180 d503201f @c:s2,s3=ema_pair(s2,s4)\n'
            'site xcx60 main 184 d503201f 35000000@2 @c:s5=ema_keep(s5,s6)\n'
            'site xcx60 main 1c0 1f080409 1f080409 1e202108 5400000d@13 1e212100 5400000a@13 1e27d010 1e300911 '
            '1e212220 54000000@13 1e214210 1e301810 @c:s16=ema_keep(s16,s17) 1e303829\n'
            'site xcx60 main 200 1e220824 @c:s2=ema_gain(s2,p+0x4c) 1e220824\n'
            'site xcx60 main 204 1e270102 1e2e1010 1e223a02\n'
            'site xcx60 main 240 1f08046a 1f08046a 1e202108 5400000d@13 1e212100 5400000a@13 1e27d010 1e300911 '
            '1e212220 54000000@13 1e214210 1e301870 @c:s16=ema_keep(s16,s17) 1e30382a\n'
            'site xcx60 main 280 1e2139a2 @c:s1,s2=ema_pair(s1,p+0x4c)\n'
            'site xcx60 main 2c4 1e280824 @c:s3,s2=ema_pair(s8,p+0x4c) 1e230824\n'
            'site xcx60 main 300 4f829080 @c:s2=nlerp_gain(s2,s0,p+0x4c) 4f829080\n'
            'site xcx60 main 340 4f829021 @c:s16=ema_gain(s2,p+0x4c) 4f909021\n'
            'site xcx60 main 38c 1f012061 1f012061 @c:s1=ema_gain(s1,p+0x4c) @c:s2=ema_gain(s2,p+0x4c)\n'
            'site xcx60 main 3c4 1e210808 5ea0d801 529999c9 72a7b989 1e270128 2ea11c08\n',
            encoding='utf-8',
        )
        mods_info = [('main', base, 0x3000)]
        table = patches.load(ptxt, mods_info)
        mod = Module('main', nso_path, base, 'c')
        starts = {base + off for off in (0x100, 0x140, 0x180, 0x1c0, 0x200, 0x240, 0x280, 0x2c0,
                                         0x300, 0x340, 0x380, 0x3c0)}
        fns = [
            (base + 0x100, base + 0x120), (base + 0x140, base + 0x150), (base + 0x180, base + 0x18c),
            (base + 0x1c0, base + 0x1e4), (base + 0x200, base + 0x210), (base + 0x240, base + 0x260),
            (base + 0x280, base + 0x290), (base + 0x2c0, base + 0x2d0), (base + 0x300, base + 0x33c),
            (base + 0x340, base + 0x354), (base + 0x380, base + 0x398), (base + 0x3c0, base + 0x3cc),
        ]

        for vl in (0, 8):
            with self.subTest(v_locals=vl):
                # Redirect patch-page slot to a test global float variable address at compile time
                emitter = gen.Emitter(mod, starts, patched=table.for_module('main', base), v_locals=vl)
                chunk = gen.chunk_text('main', 0, emitter, fns)
                self.assertIn('#include "patch_math.h"', chunk)
                page_slot_hex = f'{table.page + 0x4c:#x}ull'
                self.assertIn(page_slot_hex, chunk)
                chunk = chunk.replace('extern uint8_t rt_patch_on[];\n',
                                      'extern uint8_t rt_patch_on[];\nextern uint32_t g_page_4c;\n')
                chunk = chunk.replace(page_slot_hex, '(uint64_t)(uintptr_t)&g_page_4c')

                src = self.work / f'e2e_v{vl}.c'
                exe = self.work / (f'e2e_v{vl}.exe' if os.name == 'nt' else f'e2e_v{vl}')
                driver = (
                    chunk +
                    '\n#include <stdio.h>\n#include <stdlib.h>\n'
                    'volatile int g_fnprof = 0;\n'
                    'void fnprof_hit(uint64_t a, uint64_t b, uint64_t d) { (void)a; (void)b; (void)d; }\n'
                    'void rt_dispatch(Cpu *c) { (void)c; abort(); }\n'
                    'void rt_udf(Cpu *c, uint64_t pc) { (void)c; (void)pc; abort(); }\n'
                    'uint8_t rt_patch_on[1] = {1};\n'
                    'uint32_t g_page_4c = 0x3f800000u;\n'
                    'static uint32_t f2u(float x) { uint32_t u; memcpy(&u, &x, 4); return u; }\n'
                    'static float u2f(uint32_t u) { float x; memcpy(&x, &u, 4); return x; }\n'
                    'static Cpu mk_cpu(void) { Cpu c = {0}; rt_fpcr_threshold(&c); return c; }\n'
                    'static int chk(const char *m, uint32_t a, uint32_t b) {\n'
                    '    if (a != b) { fprintf(stderr, "FAIL %s: %08x != %08x\\n", m, a, b); return 1; }\n'
                    '    return 0;\n'
                    '}\n'
                    'int main(void) {\n'
                    '    int fails = 0;\n'
                    '    int rates[] = {15, 30, 60, 73, 120, 165, 360};\n'
                    '    for (size_t i = 0; i < sizeof(rates)/sizeof(rates[0]); i++) {\n'
                    '        int fps = rates[i];\n'
                    '        float dt = 1.0f / (float)fps;\n'
                    '        float sc = 30.0f / (float)fps;\n'
                    '        g_page_4c = f2u(sc);\n'
                    '        Cpu c0 = mk_cpu(), c1 = mk_cpu();\n'
                    '        // 1. Bone-chain 2447dc..24480c\n'
                    '        c0.v[0] = c1.v[0] = f2u(dt); c0.v[1] = c1.v[1] = f2u(2.0f);\n'
                    '        c0.v[2] = c1.v[2] = f2u(0.9f); c0.v[4] = c1.v[4] = f2u(10.0f);\n'
                    '        rt_patch_on[0] = 0; f_7000000100(&c0);\n'
                    '        rt_patch_on[0] = 1; f_7000000100(&c1);\n'
                    '        if (fps == 30) {\n'
                    '            fails += chk("bone 30fps", (uint32_t)c1.v[3], (uint32_t)c0.v[3]);\n'
                    '        } else {\n'
                    '            float w = rt_ema_keep_dt30(0.9f, dt, (0.9f * dt) * 30.0f);\n'
                    '            float want = fmaf(10.0f, w, 2.0f * (1.0f - w));\n'
                    '            fails += chk("bone highfps", (uint32_t)c1.v[3], f2u(want));\n'
                    '            if ((uint32_t)c1.v[3] == (uint32_t)c0.v[3]) { fprintf(stderr, "FAIL bone unchanged fps=%d\\n", fps); fails++; }\n'
                    '        }\n'
                    '        // 2. Banking 20cdf0..20ce00\n'
                    '        c0 = mk_cpu(); c1 = mk_cpu();\n'
                    '        c0.v[0] = c1.v[0] = f2u(3.0f); c0.v[1] = c1.v[1] = f2u(7.0f);\n'
                    '        c0.v[2] = c1.v[2] = f2u(0.5f); c0.v[3] = c1.v[3] = f2u(1.0f);\n'
                    '        rt_patch_on[0] = 0; f_7000000140(&c0);\n'
                    '        rt_patch_on[0] = 1; f_7000000140(&c1);\n'
                    '        if (fps == 30) {\n'
                    '            fails += chk("bank 30fps", (uint32_t)c1.v[0], (uint32_t)c0.v[0]);\n'
                    '        } else {\n'
                    '            float a = rt_ema_keep(0.5f, sc);\n'
                    '            float want = fmaf(3.0f, 1.0f - a, 7.0f * a);\n'
                    '            fails += chk("bank highfps", (uint32_t)c1.v[0], f2u(want));\n'
                    '            if ((uint32_t)c1.v[0] == (uint32_t)c0.v[0]) { fprintf(stderr, "FAIL bank unchanged fps=%d\\n", fps); fails++; }\n'
                    '        }\n'
                    '    }\n'
                    '    // 3. ema_pair + Local branch skipping @c: when w0 != 0\n'
                    '    Cpu cs = mk_cpu(); cs.x[0] = 1; cs.v[2] = f2u(0.9f); cs.v[4] = f2u(0.25f);\n'
                    '    cs.v[5] = f2u(0.5f); cs.v[6] = f2u(0.25f);\n'
                    '    rt_patch_on[0] = 1; f_7000000180(&cs);\n'
                    '    fails += chk("pair.a", (uint32_t)cs.v[2], f2u(rt_ema_keep(0.9f, 0.25f)));\n'
                    '    fails += chk("pair.b", (uint32_t)cs.v[3], f2u(1.0f - rt_ema_keep(0.9f, 0.25f)));\n'
                    '    fails += chk("local skip", (uint32_t)cs.v[5], f2u(0.5f));\n'
                    '    cs.x[0] = 0; cs.v[2] = f2u(0.9f); cs.v[5] = f2u(0.5f);\n'
                    '    f_7000000180(&cs);\n'
                    '    fails += chk("local taken", (uint32_t)cs.v[5], f2u(rt_ema_keep(0.5f, 0.25f)));\n'
                    '    // 4. Art aim-window yaw 23239c (Skell) and 23a760 (on-foot)\n'
                    '    float yaw_dts[] = {0.0f, -0.1f, 1.0f, 2.0f, 1.0f / 30.0f, 1.0f / 120.0f, '
                    'u2f(0xff800000u), u2f(0x7f800000u), u2f(0x7fc00000u)};\n'
                    '    float yaw_ds[]  = {-0.5f, 0.0f, u2f(0x3bed9168u), 0.2f, 0.8f, 1.0f, 1.5f, '
                    'u2f(0xff800000u), u2f(0x7f800000u), u2f(0x7fc12345u)};\n'
                    '    for (size_t i = 0; i < sizeof(yaw_dts)/sizeof(yaw_dts[0]); i++) {\n'
                    '        for (size_t j = 0; j < sizeof(yaw_ds)/sizeof(yaw_ds[0]); j++) {\n'
                    '            float dt = yaw_dts[i], d = yaw_ds[j];\n'
                    '            float m30d = -30.0f * d;\n'
                    '            float d_rec = m30d / -30.0f;\n'
                    '            Cpu y0 = mk_cpu(), y1 = mk_cpu(), z0 = mk_cpu(), z1 = mk_cpu();\n'
                    '            y0.v[0] = y1.v[0] = f2u(m30d); y0.v[1] = y1.v[1] = f2u(1.0f); y0.v[8] = y1.v[8] = f2u(dt);\n'
                    '            z0.v[0] = z1.v[0] = 0u; z0.v[1] = z1.v[1] = f2u(1.0f); z0.v[3] = z1.v[3] = f2u(m30d); z0.v[8] = z1.v[8] = f2u(dt);\n'
                    '            rt_patch_on[0] = 0; f_70000001c0(&y0); f_7000000240(&z0);\n'
                    '            rt_patch_on[0] = 1; f_70000001c0(&y1); f_7000000240(&z1);\n'
                    '            if (!(dt > 0.0f && dt < 1.0f) || dt * 30.0f == 1.0f || !(d_rec == d_rec)) {\n'
                    '                fails += chk("yaw232 orig", (uint32_t)y1.v[9], (uint32_t)y0.v[9]);\n'
                    '                fails += chk("yaw23a orig", (uint32_t)z1.v[10], (uint32_t)z0.v[10]);\n'
                    '            } else {\n'
                    '                float want = d_rec <= 0.0f ? 1.0f : (d_rec >= 1.0f ? 0.0f : 1.0f - rt_ema_keep(d_rec, dt * 30.0f));\n'
                    '                fails += chk("yaw232 highfps", (uint32_t)y1.v[9], f2u(want));\n'
                    '                fails += chk("yaw23a highfps", (uint32_t)z1.v[10], f2u(want));\n'
                    '            }\n'
                    '        }\n'
                    '    }\n'
                    '    // 5. Skell 3D Flight pitch 22ae8c..22ae98 (ema_gain + 1 - g) and terrain-tilt 224dd0 / 224ff0 (ema_pair + p+0x4c)\n'
                    '    for (size_t i = 0; i < sizeof(rates)/sizeof(rates[0]); i++) {\n'
                    '        int fps = rates[i];\n'
                    '        float sc = 30.0f / (float)fps;\n'
                    '        g_page_4c = f2u(sc);\n'
                    '        Cpu p0 = mk_cpu(), p1 = mk_cpu();\n'
                    '        p0.v[0] = p1.v[0] = f2u(1.5f); p0.v[1] = p1.v[1] = f2u(-0.5f);\n'
                    '        p0.v[2] = p1.v[2] = 0x3e99999au; p0.x[8] = p1.x[8] = 0x3f333333u;\n'
                    '        rt_patch_on[0] = 0; f_7000000200(&p0);\n'
                    '        rt_patch_on[0] = 1; f_7000000200(&p1);\n'
                    '        if (fps == 30) {\n'
                    '            fails += chk("pitch 30fps", (uint32_t)p1.v[0], (uint32_t)p0.v[0]);\n'
                    '        } else {\n'
                    '            float g = rt_ema_gain(u2f(0x3e99999au), sc);\n'
                    '            float want = fmaf(1.5f, 1.0f - g, -0.5f * g);\n'
                    '            fails += chk("pitch highfps", (uint32_t)p1.v[0], f2u(want));\n'
                    '        }\n'
                    '        Cpu t0 = mk_cpu(), t1 = mk_cpu();\n'
                    '        t0.v[0] = t1.v[0] = f2u(4.0f); t0.v[1] = t1.v[1] = f2u(0.8f);\n'
                    '        t0.v[13] = t1.v[13] = f2u(1.0f); t0.v[14] = t1.v[14] = f2u(-2.0f);\n'
                    '        rt_patch_on[0] = 0; f_7000000280(&t0);\n'
                    '        rt_patch_on[0] = 1; f_7000000280(&t1);\n'
                    '        if (fps == 30) {\n'
                    '            fails += chk("tilt224dd0 30fps", (uint32_t)t1.v[9], (uint32_t)t0.v[9]);\n'
                    '        } else {\n'
                    '            RtPairF32 pr = rt_ema_pair(0.8f, sc);\n'
                    '            fails += chk("tilt224dd0 highfps", (uint32_t)t1.v[9], f2u(fmaf(-2.0f, pr.b, 4.0f * pr.a)));\n'
                    '        }\n'
                    '        Cpu u0 = mk_cpu(), u1 = mk_cpu();\n'
                    '        u0.v[0] = u1.v[0] = f2u(-2.0f); u0.v[1] = u1.v[1] = f2u(4.0f);\n'
                    '        u0.v[8] = u1.v[8] = f2u(0.75f); u0.v[10] = u1.v[10] = f2u(1.0f);\n'
                    '        rt_patch_on[0] = 0; f_70000002c0(&u0);\n'
                    '        rt_patch_on[0] = 1; f_70000002c0(&u1);\n'
                    '        fails += chk("tilt224ff0 s8 preserved", (uint32_t)u1.v[8], f2u(0.75f));\n'
                    '        if (fps == 30) {\n'
                    '            fails += chk("tilt224ff0 30fps", (uint32_t)u1.v[0], (uint32_t)u0.v[0]);\n'
                    '        } else {\n'
                    '            RtPairF32 pr = rt_ema_pair(0.75f, sc);\n'
                    '            fails += chk("tilt224ff0 highfps", (uint32_t)u1.v[0], f2u(fmaf(-2.0f, pr.b, 4.0f * pr.a)));\n'
                    '        }\n'
                    '        // 6. Field follow camera full normalized-lerp + frsqrte/frsqrts sequence (a9c44..a9c9c)\n'
                    '        Cpu n0 = mk_cpu(), n1 = mk_cpu();\n'
                    '        float u_x = -0.8660254f, u_y = 0.5f, dx = 1.0f - u_x, dy = -u_y, chord = 1.9318517f;\n'
                    '        n0.v[0] = n1.v[0] = f2u(chord);\n'
                    '        n0.v[1] = n1.v[1] = ((u128)f2u(u_y) << 32) | f2u(u_x);\n'
                    '        n0.v[2] = n1.v[2] = f2u(0.10f);\n'
                    '        n0.v[4] = n1.v[4] = ((u128)f2u(dy) << 32) | f2u(dx);\n'
                    '        rt_patch_on[0] = 0; f_7000000300(&n0);\n'
                    '        rt_patch_on[0] = 1; f_7000000300(&n1);\n'
                    '        if (fps == 30) {\n'
                    '            fails += chk("nlerp 30fps x", (uint32_t)n1.v[0], (uint32_t)n0.v[0]);\n'
                    '            fails += chk("nlerp 30fps y", (uint32_t)(n1.v[0] >> 32), (uint32_t)(n0.v[0] >> 32));\n'
                    '        } else {\n'
                    '            float rx = u2f((uint32_t)n1.v[0]), ry = u2f((uint32_t)(n1.v[0] >> 32));\n'
                    '            float norm = sqrtf(rx * rx + ry * ry);\n'
                    '            if (!(fabsf(norm - 1.0f) < 1e-5f)) { fprintf(stderr, "FAIL nlerp norm=%g\\n", norm); fails++; }\n'
                    '        }\n'
                    '        // 7. Camera-bob EMA (a817c..a818c): scratch s16 preserves v2.s[1] threshold lane\n'
                    '        Cpu b0 = mk_cpu(), b1 = mk_cpu();\n'
                    '        b0.v[0] = b1.v[0] = ((u128)f2u(1.0f) << 32) | f2u(2.0f);\n'
                    '        b0.v[1] = b1.v[1] = ((u128)f2u(4.0f) << 32) | f2u(-2.0f);\n'
                    '        b0.v[2] = b1.v[2] = ((u128)f2u(0.75f) << 32) | f2u(0.20f);\n'
                    '        rt_patch_on[0] = 0; f_7000000340(&b0);\n'
                    '        rt_patch_on[0] = 1; f_7000000340(&b1);\n'
                    '        fails += chk("a817c v2.s[1] preserved", (uint32_t)b1.v[0], f2u(0.75f));\n'
                    '        if (fps == 30) {\n'
                    '            fails += chk("a817c 30fps y", (uint32_t)b1.v[1], (uint32_t)b0.v[1]);\n'
                    '        } else {\n'
                    '            fails += chk("a817c highfps y", (uint32_t)b1.v[1], f2u(1.0f + 4.0f * rt_ema_gain(0.20f, sc)));\n'
                    '        }\n'
                    '        // 8. Look-at XZ/Y EMA (a8400..a8420): live NZCV preserved across both ema_gain calls\n'
                    '        for (uint64_t w8v = 0; w8v <= 1; w8v++) {\n'
                    '            Cpu l0 = mk_cpu(), l1 = mk_cpu();\n'
                    '            l0.x[8] = l1.x[8] = w8v;\n'
                    '            l0.v[1] = l1.v[1] = f2u(0.5f); l0.v[2] = l1.v[2] = f2u(0.2f);\n'
                    '            l0.v[3] = l1.v[3] = f2u(0.4f); l0.v[8] = l1.v[8] = f2u(0.1f); l0.v[9] = l1.v[9] = f2u(0.15f);\n'
                    '            rt_patch_on[0] = 0; f_7000000380(&l0);\n'
                    '            rt_patch_on[0] = 1; f_7000000380(&l1);\n'
                    '            float s1_orig = fmaf(0.4f, 0.5f, 0.1f), s2_orig = fmaf(0.2f, 0.5f, 0.15f);\n'
                    '            fails += chk("a841c s1", (uint32_t)l1.v[1], f2u(fps == 30 ? s1_orig : rt_ema_gain(s1_orig, sc)));\n'
                    '            if (w8v == 0) {\n'
                    '                fails += chk("a841c eq s2", (uint32_t)l1.v[2], f2u(fps == 30 ? s2_orig : rt_ema_gain(s2_orig, sc)));\n'
                    '            } else {\n'
                    '                fails += chk("a841c ne s2=1.0", (uint32_t)l1.v[2], f2u(1.0f));\n'
                    '            }\n'
                    '        }\n'
                    '    }\n'
                    '    // 9. Multi-step 12@30 vs 48@120 convergence through lifted a9c44..a9c9c normalization loop\n'
                    '    {\n'
                    '        float rx = -0.8660254f, ry = 0.5f, hx = rx, hy = ry;\n'
                    '        for (int fr = 0; fr < 12; fr++) {\n'
                    '            Cpu cr = mk_cpu();\n'
                    '            float dx = 1.0f - rx, dy = -ry;\n'
                    '            cr.v[0] = f2u(sqrtf(dx * dx + dy * dy)); cr.v[1] = ((u128)f2u(ry) << 32) | f2u(rx);\n'
                    '            cr.v[2] = f2u(0.10f); cr.v[4] = ((u128)f2u(dy) << 32) | f2u(dx);\n'
                    '            rt_patch_on[0] = 0; f_7000000300(&cr);\n'
                    '            rx = u2f((uint32_t)cr.v[0]); ry = u2f((uint32_t)(cr.v[0] >> 32));\n'
                    '            g_page_4c = f2u(0.25f);\n'
                    '            for (int k = 0; k < 4; k++) {\n'
                    '                Cpu ch = mk_cpu();\n'
                    '                float hdx = 1.0f - hx, hdy = -hy;\n'
                    '                ch.v[0] = f2u(sqrtf(hdx * hdx + hdy * hdy)); ch.v[1] = ((u128)f2u(hy) << 32) | f2u(hx);\n'
                    '                ch.v[2] = f2u(0.10f); ch.v[4] = ((u128)f2u(hdy) << 32) | f2u(hdx);\n'
                    '                rt_patch_on[0] = 1; f_7000000300(&ch);\n'
                    '                hx = u2f((uint32_t)ch.v[0]); hy = u2f((uint32_t)(ch.v[0] >> 32));\n'
                    '            }\n'
                    '            float err_deg = fabsf(atan2f(hy, hx) - atan2f(ry, rx)) * (180.0f / 3.14159265f);\n'
                    '            if (!(err_deg < 0.002f)) { fprintf(stderr, "FAIL lifted nlerp 150deg err=%g\\n", err_deg); fails++; }\n'
                    '        }\n'
                    '    }\n'
                    '    // 9b. Multi-second 179.99 deg convergence through synthetic normalization kernel (120 fps & 144 fps)\n'
                    '    {\n'
                    '        double eps = 0.01 * (3.14159265358979323846 / 180.0);\n'
                    '        float x0 = (float)(-cos(eps)), z0 = (float)sin(eps);\n'
                    '        // 120 fps: 72 frames @ 30 vs 288 @ 120 (2.4 s)\n'
                    '        float rx = x0, rz = z0, hx = x0, hz = z0;\n'
                    '        g_page_4c = f2u(0.25f);\n'
                    '        for (int fr = 0; fr < 72; fr++) {\n'
                    '            Cpu cr = mk_cpu();\n'
                    '            float dx = 1.0f - rx, dz = -rz;\n'
                    '            cr.v[0] = f2u(sqrtf(dx * dx + dz * dz)); cr.v[1] = ((u128)f2u(rz) << 64) | f2u(rx);\n'
                    '            cr.v[2] = f2u(0.13f); cr.v[4] = ((u128)f2u(dz) << 64) | f2u(dx);\n'
                    '            rt_patch_on[0] = 0; f_7000000300(&cr);\n'
                    '            rx = u2f((uint32_t)cr.v[0]); rz = u2f((uint32_t)(cr.v[0] >> 64));\n'
                    '            for (int k = 0; k < 4; k++) {\n'
                    '                Cpu ch = mk_cpu();\n'
                    '                float hdx = 1.0f - hx, hdz = -hz;\n'
                    '                ch.v[0] = f2u(sqrtf(hdx * hdx + hdz * hdz)); ch.v[1] = ((u128)f2u(hz) << 64) | f2u(hx);\n'
                    '                ch.v[2] = f2u(0.13f); ch.v[4] = ((u128)f2u(hdz) << 64) | f2u(hdx);\n'
                    '                rt_patch_on[0] = 1; f_7000000300(&ch);\n'
                    '                hx = u2f((uint32_t)ch.v[0]); hz = u2f((uint32_t)(ch.v[0] >> 64));\n'
                    '            }\n'
                    '            float err_deg = fabsf(atan2f(hz, hx) - atan2f(rz, rx)) * (180.0f / 3.14159265f);\n'
                    '            if (!(err_deg < 0.05f)) {\n'
                    '                fprintf(stderr, "FAIL lifted nlerp 179.99deg 120fps fr=%d err=%g\\n", fr, err_deg);\n'
                    '                fails++;\n'
                    '            }\n'
                    '        }\n'
                    '        // 144 fps: 15 chunks of 5@30 vs 24@144 (2.5 s)\n'
                    '        rx = x0; rz = z0; hx = x0; hz = z0;\n'
                    '        g_page_4c = f2u(30.0f / 144.0f);\n'
                    '        for (int ch_i = 0; ch_i < 15; ch_i++) {\n'
                    '            for (int r = 0; r < 5; r++) {\n'
                    '                Cpu cr = mk_cpu();\n'
                    '                float dx = 1.0f - rx, dz = -rz;\n'
                    '                cr.v[0] = f2u(sqrtf(dx * dx + dz * dz)); cr.v[1] = ((u128)f2u(rz) << 64) | f2u(rx);\n'
                    '                cr.v[2] = f2u(0.13f); cr.v[4] = ((u128)f2u(dz) << 64) | f2u(dx);\n'
                    '                rt_patch_on[0] = 0; f_7000000300(&cr);\n'
                    '                rx = u2f((uint32_t)cr.v[0]); rz = u2f((uint32_t)(cr.v[0] >> 64));\n'
                    '            }\n'
                    '            for (int k = 0; k < 24; k++) {\n'
                    '                Cpu ch = mk_cpu();\n'
                    '                float hdx = 1.0f - hx, hdz = -hz;\n'
                    '                ch.v[0] = f2u(sqrtf(hdx * hdx + hdz * hdz)); ch.v[1] = ((u128)f2u(hz) << 64) | f2u(hx);\n'
                    '                ch.v[2] = f2u(0.13f); ch.v[4] = ((u128)f2u(hdz) << 64) | f2u(hdx);\n'
                    '                rt_patch_on[0] = 1; f_7000000300(&ch);\n'
                    '                hx = u2f((uint32_t)ch.v[0]); hz = u2f((uint32_t)(ch.v[0] >> 64));\n'
                    '            }\n'
                    '            float err_deg = fabsf(atan2f(hz, hx) - atan2f(rz, rx)) * (180.0f / 3.14159265f);\n'
                    '            if (!(err_deg < 0.05f)) {\n'
                    '                fprintf(stderr, "FAIL lifted nlerp 179.99deg 144fps ch=%d err=%g\\n", ch_i, err_deg);\n'
                    '                fails++;\n'
                    '            }\n'
                    '        }\n'
                    '    }\n'
                    '    // 9c. Antipodal finite-hitch non-collapse (g=0.35, d=2.0, scale=24.0 stays normalized on -t)\n'
                    '    {\n'
                    '        Cpu ch = mk_cpu();\n'
                    '        g_page_4c = f2u(24.0f);\n'
                    '        ch.v[0] = f2u(2.0f); ch.v[1] = f2u(-1.0f); ch.v[2] = f2u(0.35f); ch.v[4] = f2u(2.0f);\n'
                    '        rt_patch_on[0] = 1; f_7000000300(&ch);\n'
                    '        float ox = u2f((uint32_t)ch.v[0]), oy = u2f((uint32_t)(ch.v[0] >> 32)), oz = u2f((uint32_t)(ch.v[0] >> 64));\n'
                    '        if (!(ox < -0.9999f && fabsf(oy) < 1e-6f && fabsf(oz) < 1e-6f)) {\n'
                    '            fprintf(stderr, "FAIL lifted nlerp antipodal hitch: (%g,%g,%g)\\n", ox, oy, oz);\n'
                    '            fails++;\n'
                    '        }\n'
                    '    }\n'
                    '    // 10. Event-start fade duration (b426c): 0x3dccccce for non-zero dt, zero preserved verbatim\n'
                    '    {\n'
                    '        uint32_t dts[] = {f2u(1.0f / 30.0f), f2u(1.0f / 120.0f), 0x00000000u, 0x80000000u};\n'
                    '        uint32_t wants[] = {0x3dccccceu, 0x3dccccceu, 0x00000000u, 0x80000000u};\n'
                    '        for (size_t i = 0; i < 4; i++) {\n'
                    '            Cpu f0 = mk_cpu(), f1 = mk_cpu();\n'
                    '            f0.v[0] = f1.v[0] = dts[i];\n'
                    '            rt_patch_on[0] = 0; f_70000003c0(&f0);\n'
                    '            rt_patch_on[0] = 1; f_70000003c0(&f1);\n'
                    '            fails += chk("b426c", (uint32_t)f1.v[8], wants[i]);\n'
                    '            if (i == 0 || i >= 2) fails += chk("b426c 30/zero orig", (uint32_t)f1.v[8], (uint32_t)f0.v[8]);\n'
                    '        }\n'
                    '    }\n'
                    '    return fails ? 1 : 0;\n'
                    '}\n'
                )
                src.write_text(driver, encoding='utf-8')
                subprocess.run([self.cc, '-O2', '-march=x86-64-v2', *self.WFLAGS,
                                '-Wno-unused-function', '-Wno-unused-variable',
                                '-I', str(ROOT / 'runtime'), str(src), '-lm', '-o', str(exe)],
                               check=True, env=self.env)
                r = subprocess.run([str(exe)], capture_output=True, text=True, env=self.env, timeout=30)
                self.assertEqual(r.returncode, 0, f'v_locals={vl}: {r.stdout}{r.stderr}')

    def test_zero_calls_and_relocs(self):
        nm = tool('nm', path=self.env.get('PATH'))
        objdump = tool('objdump', path=self.env.get('PATH'))
        if not nm or not objdump:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no nm/objdump on PATH')
            self.skipTest('nm/objdump unavailable')
        probe_c = self.work / 'probe.c'
        probe_c.write_text(
            '#define RT_VLOCALS 1\n'
            '#include "cpu.h"\n#include "simd.h"\n#include "patch_math.h"\n'
            '#define HEAD(name, mask) void name(Cpu *c_) { Cpu *const c = rt_cpu_rebase(c_); '
            'const unsigned VMASK = (mask); u128 vr[32]; unsigned vd_ = 0, *const vdp = &vd_; '
            'char *vb_ = (char *)c->v + 128; __asm__("" : "+r"(vb_));\n'
            'HEAD(p_keep_page, 0x4u) VSYNC_IN(2); FP_SETS(2, rt_ema_keep(VSF32(2), rt_patch_load_f32(0x700100004cull))); VSYNC_OUT_D(2); }\n'
            'HEAD(p_keep_reg, 0xcu) VSYNC_IN(2); VSYNC_IN(3); FP_SETS(2, rt_ema_keep(VSF32(2), VSF32(3))); VSYNC_OUT_D(2); }\n'
            'HEAD(p_gain, 0xcu) VSYNC_IN(2); VSYNC_IN(3); FP_SETS(2, rt_ema_gain(VSF32(2), VSF32(3))); VSYNC_OUT_D(2); }\n'
            'HEAD(p_pair, 0xcu) VSYNC_IN(2); VSYNC_IN(3); { RtPairF32 _r = rt_ema_pair(VSF32(2), rt_patch_load_f32(0x700100004cull)); FP_SETS(2, _r.a); FP_SETS(3, _r.b); } VSYNC_OUT_D(2); VSYNC_OUT_D(3); }\n'
            'HEAD(p_keep_dt30, 0x30001u) VSYNC_IN(0); VSYNC_IN(16); VSYNC_IN(17); FP_SETS(0, rt_ema_keep_dt30(VSF32(17), VSF32(16), VSF32(0))); VSYNC_OUT_D(0); }\n'
            'HEAD(p_nlerp_page, 0x5u) VSYNC_IN(0); VSYNC_IN(2); FP_SETS(2, rt_nlerp_gain(VSF32(2), VSF32(0), rt_patch_load_f32(0x700100004cull))); VSYNC_OUT_D(2); }\n'
            'HEAD(p_nlerp_reg, 0xdu) VSYNC_IN(0); VSYNC_IN(2); VSYNC_IN(3); FP_SETS(2, rt_nlerp_gain(VSF32(2), VSF32(0), VSF32(3))); VSYNC_OUT_D(2); }\n',
            encoding='utf-8',
        )
        obj = self.work / 'probe.o'
        configs = [
            ['-O0', '-fno-stack-protector'],
            ['-O1', '-march=x86-64-v2'],
            ['-O1', '-march=x86-64-v3'],
            ['-O2', '-march=x86-64-v2'],
            ['-O2', '-march=x86-64-v3'],
            ['-O3', '-march=x86-64-v3'],
        ]
        # Accept only local read-only constant-pool relocations (ELF .rodata/.LCPI/.L__const., COFF .rdata/__real@)
        allowed_reloc = re.compile(r'\s(\.rodata|\.rdata|\.LCPI|\.L__const\.|__real@|__xmm@)')
        reloc_line = re.compile(r'\b(R_X86_64_|IMAGE_REL_AMD64_)')
        reloc_jmp = re.compile(r'\bjmp[q]?\s+(?:0x)?[0-9a-f]+\s+<[^>]+>\n\s+[0-9a-f]+:\s+(?:R_X86_64_|IMAGE_REL_AMD64_)')
        for flags in configs:
            with self.subTest(flags=flags):
                subprocess.run(
                    [self.cc, '-c', *flags, *self.WFLAGS, '-I', str(ROOT / 'runtime'), str(probe_c), '-o', str(obj)],
                    check=True, env=self.env,
                )
                undef = subprocess.run([nm, '-u', str(obj)], check=True, capture_output=True, text=True).stdout.strip()
                self.assertEqual(undef, '', f'undefined symbols for {flags}: {undef}')
                dis = subprocess.run([objdump, '-d', '-r', str(obj)], check=True, capture_output=True, text=True).stdout
                self.assertIsNone(re.search(r'\bcall[q]?\b', dis), f'call emitted for {flags}:\n{dis}')
                self.assertNotIn('R_X86_64_PLT32', dis, f'PLT reloc emitted for {flags}:\n{dis}')
                self.assertIsNone(reloc_jmp.search(dis), f'relocated jmp emitted for {flags}:\n{dis}')
                bad_relocs = [ln for ln in dis.splitlines()
                              if reloc_line.search(ln) and not allowed_reloc.search(ln)]
                self.assertEqual(bad_relocs, [], f'unexpected reloc for {flags}: {bad_relocs}\n{dis}')


if __name__ == '__main__':
    unittest.main()
