"""What mods need of each other (runtime/mod_catalog_deps.h): version ranges, dependency states and health reasons, on made
rows.

    python tests/mod_catalog_deps_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_deps_check.c, which includes the two files. menu_text there gives the real texts of
runtime/ui_text.c, written into a header here. The other language must have the same %s in the same order.
tests/mod_catalog_deps_threads_check.c calls it from several threads at once.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from menu_text_test import tables

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


def block():
    """{language table: {id: bytes}} of the reasons and the range words."""
    return {name: {k: v for k, v in entries.items() if k.startswith(('UI_CAT_NEED_', 'UI_CAT_CONFLICT', 'UI_CAT_VERSION_'))}
            for name, entries in tables().items() if name in ('text_en', 'text_zh_hans')}


class ModCatalogDepsTextTest(unittest.TestCase):
    def test_every_language_takes_the_same_arguments(self):
        texts = block()
        english = texts['text_en']
        self.assertTrue(english)
        for name in ('text_zh_hans',):
            self.assertEqual(sorted(texts[name]), sorted(english), name)
            for key, value in english.items():
                self.assertEqual(re.findall(rb'%.', texts[name][key]), re.findall(rb'%.', value), f'{name} {key}')


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogDepsTest(unittest.TestCase):
    def test_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            lines = ['static int other_language;', 'const char *menu_text(UiTextId id) {']
            for table, when in (('text_zh_hans', 'if (other_language) '), ('text_en', '')):
                lines.append(f'    {when}switch (id) {{')
                for key, value in block()[table].items():
                    lines.append('    case %s: return "%s";' % (key, ''.join('\\%03o' % b for b in value)))
                lines += ['    default: return "?";', '    }']
            lines += ['}', '']
            Path(tmp, 'mod_catalog_deps_texts.h').write_text('\n'.join(lines), encoding='ascii')
            exe = Path(tmp) / ('mod_catalog_deps_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', '-I', tmp,
                            str(ROOT / 'tests/mod_catalog_deps_check.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace',
                               timeout=30)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)

    def test_several_threads_at_once(self):
        """The rows are built on one thread and switched on another: each must get what its own rows say."""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_catalog_deps_threads_check' + ('.exe' if os.name == 'nt' else ''))
            san = ['-static'] if os.name == 'nt' else ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
            subprocess.run([clang(), '-O1', '-std=gnu17', '-pthread', '-Wall', '-Wextra', '-Werror', *san, f"-I{ROOT / 'runtime'}",
                            str(ROOT / 'tests/mod_catalog_deps_threads_check.c'), str(ROOT / 'runtime/mod_catalog_deps.c'),
                            str(ROOT / 'runtime/mod_catalog_version.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual((r.returncode, r.stdout.splitlines()), (0, [f'list {i}: 0 wrong' for i in range(4)]), r.stderr)


if __name__ == '__main__':
    unittest.main()
