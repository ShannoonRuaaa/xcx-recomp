"""runtime/romfs_mods.c's "what changed since start-up" and its file patch rules (tests/romfs_mods_check.c): mod files
are looked at only after a list change and when the Mods tab asks, one look serves every row, bdat_merge_auto waits
until the files stay put, a merge made ahead isn't made again and again, and between file patches and whole copies the
higher mod's file wins. A facial hair head mod's files are the game's unless the build links the
avatar_beard_hooks_built that gen.py writes into main_table.c (recomp/avatar_beard.py TABLE_TEXT): the check is built
and run both ways.

    python tests/romfs_mods_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'recomp'))
import avatar_beard  # noqa: E402


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class RomfsModsTest(unittest.TestCase):
    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
    def test_changes_since_start_up(self):
        # once as the runtime library has it (no facial hair hooks), once with the generated side that says it has them
        for hooks in (0, 1):
            with self.subTest(hooks=hooks), tempfile.TemporaryDirectory() as tmp:
                self.run_check(Path(tmp), hooks)

    def run_check(self, tmp, hooks):
        exe = tmp / 'romfs_mods_check.exe'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        rt = ROOT / 'runtime'
        stub = []
        if os.name != 'nt':   # linux.c's one SDL call, without an SDL3 package (as the workflow's compile step)
            sdl = tmp / 'sdl'
            (sdl / 'SDL3').mkdir(parents=True)
            (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
                '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *text);\n')
            (sdl / 'sdl_stub.c').write_text(
                '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *text) { (void)text; return 0; }\n')
            stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
        if hooks:   # the part of main_table.c that gen.py writes for a build with the Mustache and Beard hooks
            table = tmp / 'main_table.c'
            table.write_text('// main_table.c of a build lifted with --avatar-hair-hook, as gen.py writes it\n' +
                             avatar_beard.TABLE_TEXT)
            stub.append(str(table))
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', f'-I{rt}', f'-I{rt / "platform"}', *stub,
                        str(ROOT / 'tests/romfs_mods_check.c'), str(rt / f'platform/{plat}.c'),
                        str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
        mods = tmp / 'mods'
        for mid in ('a', 'b'):
            (mods / mid / 'romfs' / 'bdat').mkdir(parents=True)
            (mods / mid / 'romfs' / 'bdat' / 'x.bdat').write_text(f"{mid}'s copy")
        for zone, kind, mid, name in (('1501', 'locationdata', 'a', None), ('1501', 'npcpopdata', 'a', None),
                                      ('1501', 'locationdata', 'b', 'r.json'), ('1501', 'npcpopdata', 'b', 'r.json'),
                                      ('1502', 'npcpopdata', 'b', 'r.json'), ('1504', 'itempopdata', 'a', None),
                                      ('1504', 'itempopdata', 'b', None),
                                      # region sets: one name in both mods, and one a mod numbered itself
                                      ('@ashen', 'locationdata', 'a', 'r.json'),
                                      ('@ashen', 'locationdata', 'b', 'r.json'),
                                      ('@ashen', 'tboxpopdata', 'b', None), ('30000', 'tboxpopdata', 'b', None)):
            d = mods / mid / 'romfs' / 'gimmick' / zone
            p = d / ('arrangement_%s' % kind) / name if name else d / ('arrangement_%s.gimk' % kind)
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text('{"records": []}' if name else "%s's placement file" % mid)
        # file patches against whole copies (the check's file_patch_serve stands in for the real one)
        for rel in ('a/f/whole.bin', 'b/f/whole.bin.xpatch', 'a/f/p.bin.xpatch', 'b/f/p.bin', 'a/f/both.bin',
                    'a/f/both.bin.xpatch', 'a/f/two.bin.xpatch', 'b/f/two.bin.xpatch', 'a/f/fail.bin.xpatch',
                    'b/f/fail.bin', 'a/f/failonly.bin.xpatch',
                    # mods whose requirements are unmet (runtime/mod_state.c's mod_requires_unmet stands in)
                    'needy/f/needy_only.bin', 'badlist/f/badlist_only.bin',
                    'numbered/f/numbered_only.bin', 'waits/f/waits_only.bin',
                    # all or nothing (runtime/mod_whole.c stands in): another game version, a file that doesn't fit
                    'oldgame/f/oldgame_only.bin', 'unfit/f/unfit_only.bin',
                    # placement files: a patch of one no mod combines is served; one of a combined file is left out
                    'a/gimmick/1503/arrangement_npcpopdata.gimk.xpatch',
                    'a/gimmick/1501/arrangement_locationdata.gimk.xpatch',
                    'a/gimmick/1504/arrangement_itempopdata.gimk.xpatch'):
            mid, rest = rel.split('/', 1)
            (mods / mid / 'romfs' / rest).parent.mkdir(parents=True, exist_ok=True)
            (mods / mid / 'romfs' / rest).write_text(rel)
        (mods / 'romfs-enabled.txt').write_text('a\nb\n')
        run = subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(mods), ROMFS_CHECK_BEARD_HOOKS=str(hooks)),
                             capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertTrue(run.stdout.startswith('ok '), run.stdout)

if __name__ == '__main__':
    unittest.main()
