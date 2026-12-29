"""The F1 Mods tab's Mod priority section, headless: builds tests/mods_priority_check.cpp with ImGui and runs it.

    python tests/mods_priority_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

No game, window or GPU: ImGui draws into nothing and the check reads what the page recorded.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clangxx():
    """clang++ beside the clang of XCX_CLANG, on PATH or in MSYS2 UCRT64; None when there is none."""
    cc = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    if not cc:
        return None
    p = Path(cc)
    xx = p.with_name(p.name.replace('clang', 'clang++', 1))
    found = xx if xx.is_file() else shutil.which(str(xx))
    return str(found) if found else None


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class PrioritySectionTest(unittest.TestCase):
    def test_priority_rows_merge_lines_and_the_restart_line(self):
        rt = ROOT / 'runtime'
        im = rt / 'third_party' / 'imgui'
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mods_priority_check' + ('.exe' if os.name == 'nt' else ''))
            text = Path(tmp) / 'ui_text.o'
            subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-w', f'-I{rt}', '-c', str(rt / 'ui_text.c'),
                            '-o', str(text)], check=True)
            subprocess.run([clangxx(), '-std=gnu++17', '-O0', '-w', f'-I{rt}', f'-I{im}',
                            str(ROOT / 'tests/mods_priority_check.cpp'), str(im / 'imgui.cpp'), str(rt / 'ui' / 'menu_look.cpp'),
                            str(im / 'imgui_draw.cpp'), str(im / 'imgui_tables.cpp'), str(im / 'imgui_widgets.cpp'),
                            str(text), '-o', str(exe)] + (['-static'] if os.name == 'nt' else []), check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue(r.stdout.startswith("ok "), r.stdout)

    def test_the_merges_still_write_what_the_page_reads(self):
        """mods_page.cpp plain_line and plain_tag know the merges' lines by their words: a reworded one must be changed there too."""
        rt = ROOT / 'runtime'
        c = ''.join((rt / f).read_text(encoding='utf-8') for f in ('bdat_merge_serve.c', 'bdat_merge.c'))
        c = c.replace('"\n', '').replace('"', '')   # a text split over lines
        c = ' '.join(c.split())
        for words in ("'s tables put in, %d left out (no other mod changes this file)",
                      "'s tables put in (no other mod changes this file)",
                      "only %s's copy is used (the other mods' copies can't be)",
                      "%s's whole copy is used (it has another list of tables)",
                      '%d mods merged: ', '%d settled by priority, ', 'left out, %d caveat%s', '%d mod%s adding nothing',
                      '%d more in the report', '(as before)', 'combined from %d mod%s', "%d mod%s painted on the game's raster",
                      "not merged (%s); %s's whole file is used", "not merged (%s); the game's own copy is used",
                      'left out: ', 'caveat: ', 'adds nothing: ', 'partly alike: ', 'raster: ',
                      'every table it changes is the same in %s', '%d of the %d tables it changes %s the same in %s',
                      '%d/%d tables alike', '%u cell%s painted'):
            self.assertIn(words, c)


if __name__ == '__main__':
    unittest.main()
