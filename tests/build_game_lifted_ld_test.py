"""Linux ELF linker integration check for tools/build_game.py lifted_ld_text().

Verifies with real clang + ld.lld that lifted module objects stay inside .text.lifted (ordered hot -> warm -> unlikely)
with zero host runtime symbols inside [min(lifted), max(lifted)], across normal links, --whole-archive runtime
libraries, non-PGO builds, and hostile/UTF-8 build paths. Uses system nm/readelf so CI runs without llvm-nm.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_game  # noqa: E402


LIFTED_SRC = r"""
__attribute__((section(".text.unlikely.lifted_cold"), noinline)) int f_cold(int x) { return x + 1; }
__attribute__((noinline)) int f_warm(int x) { return x + 2; }
__attribute__((section(".text.hot.lifted_hot"), noinline)) int f_hot(int x) { return x + 3; }
"""

RUNTIME_SRC = r"""
int f_cold(int);
int f_warm(int);
int f_hot(int);
__attribute__((section(".text.unlikely.rt_cold"), noinline)) int rt_cold(int x) { return x * 2; }
__attribute__((noinline)) int rt_warm(int x) { return x * 3; }
__attribute__((section(".text.hot.rt_hot"), noinline)) int rt_hot(int x) { return x * 5; }
int main(void) { return rt_hot(1) + rt_warm(2) + rt_cold(3) + f_hot(4) + f_warm(5) + f_cold(6); }
"""

NON_PGO_LIFTED = r"""
__attribute__((noinline)) int f_warm(int x) { return x + 2; }
"""

NON_PGO_RUNTIME = r"""
int f_warm(int);
int main(void) { return f_warm(1); }
"""


def parse_symbols(exe):
    out = subprocess.check_output(['nm', '--defined-only', str(exe)], text=True)
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[1] in ('t', 'T'):
            syms[parts[2]] = int(parts[0], 16)
    return syms


def parse_sections(exe):
    out = subprocess.check_output(['readelf', '-SW', str(exe)], text=True)
    secs = {}
    for line in out.splitlines():
        m = re.search(r'\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)', line)
        if m:
            addr, size = int(m.group(2), 16), int(m.group(3), 16)
            secs[m.group(1)] = (addr, addr + size)
    return secs


@unittest.skipIf(build_game.WIN, 'ELF linker test is Linux-only')
class LiftedLdLink(unittest.TestCase):
    def setUp(self):
        self.cc = str(build_game.CLANG)
        self.ar = shutil.which('llvm-ar') or shutil.which('ar')
        self.assertTrue(Path(self.cc).is_file(), f'clang missing: {self.cc}')
        self.assertIsNotNone(self.ar)
        self.assertIsNotNone(shutil.which('nm'))
        self.assertIsNotNone(shutil.which('readelf'))
        tmp = tempfile.TemporaryDirectory(prefix='xcx-lld-test-')
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)

    def compile_obj(self, src, obj):
        obj.parent.mkdir(parents=True, exist_ok=True)
        c_file = obj.with_suffix('.c')
        c_file.write_text(src, encoding='utf-8')
        subprocess.run([self.cc, '-O2', '-c', str(c_file), '-o', str(obj)], check=True)

    def link_and_check(self, out_dir, lifted_src=LIFTED_SRC, runtime_src=RUNTIME_SRC, archive_rt=False, pgo_sections=True):
        m_obj = out_dir / 'obj' / 'main' / 'm0.o'
        r_obj = out_dir / 'obj' / 'runtime' / 'rt.o'
        self.compile_obj(lifted_src, m_obj)
        self.compile_obj(runtime_src, r_obj)
        ld_file = out_dir / 'lifted.ld'
        ld_file.write_text(build_game.lifted_ld_text({'main': [m_obj]}, out_dir), encoding='utf-8')
        exe = out_dir / 'test_exe'
        flags = [f for f in build_game.LINK_FLAGS[:4]] + ['-T', str(ld_file)]
        if archive_rt:
            lib = out_dir / 'libxcxrt.a'
            subprocess.run([self.ar, 'rcs', str(lib), str(r_obj)], check=True)
            inputs = [str(m_obj), '-Wl,--whole-archive', str(lib), '-Wl,--no-whole-archive']
        else:
            inputs = [str(m_obj), str(r_obj)]
        subprocess.run([self.cc, *flags, *inputs, '-o', str(exe)], check=True)
        secs = parse_sections(exe)
        syms = parse_symbols(exe)
        self.assertIn('.text.lifted', secs)
        l_lo, l_hi = secs['.text.lifted']
        lifted_names = ['f_hot', 'f_warm', 'f_cold'] if pgo_sections else ['f_warm']
        rt_names = ['rt_hot', 'rt_warm', 'rt_cold', 'main'] if pgo_sections else ['main']
        for name in lifted_names:
            self.assertGreaterEqual(syms[name], l_lo, f'{name} below .text.lifted')
            self.assertLess(syms[name], l_hi, f'{name} above .text.lifted')
        if pgo_sections:
            self.assertLess(syms['f_hot'], syms['f_warm'])
            self.assertLess(syms['f_warm'], syms['f_cold'])
            self.assertIn('.text.hot', secs)
            h_lo, h_hi = secs['.text.hot']
            self.assertGreaterEqual(syms['rt_hot'], h_lo)
            self.assertLess(syms['rt_hot'], h_hi)
        else:
            self.assertNotIn('.text.hot', secs)
        span_lo = min(syms[n] for n in lifted_names)
        span_hi = max(syms[n] for n in lifted_names)
        for name in rt_names:
            self.assertFalse(span_lo <= syms[name] <= span_hi, f'runtime {name} interleaved into lifted span')

    def test_standard_link(self):
        self.link_and_check(self.tmp / 'standard')

    def test_whole_archive_runtime_lib(self):
        self.link_and_check(self.tmp / 'whole_archive', archive_rt=True)

    def test_non_pgo_drops_empty_hot_section(self):
        self.link_and_check(self.tmp / 'non_pgo', lifted_src=NON_PGO_LIFTED, runtime_src=NON_PGO_RUNTIME,
                            pgo_sections=False)

    def test_hostile_and_utf8_paths(self):
        # Omit '%' from the -o directory name because ld.lld treats '%' in TempFile::create patterns specially.
        path = self.tmp / 'SD, 1TB #1' / 'café|日本語' / '[a]&b@c<d>`e'
        self.link_and_check(path)

    def test_linux_link_flags_preserve_release_prefix(self):
        # tools/make_release_linux.py slices LINK_FLAGS[:3].
        self.assertEqual(build_game.LINK_FLAGS[:3], ['-fuse-ld=lld', '-no-pie', '-Wl,-z,noexecstack'])
        self.assertIn('-Wl,-z,keep-text-section-prefix', build_game.LINK_FLAGS)


if __name__ == '__main__':
    unittest.main()
