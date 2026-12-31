"""What a mod's stored settings keep (runtime/mod_settings.c): a value that no longer fits resets only itself, what this
page doesn't know stays in the file, and the old file is copied beside it before every save that would lose something.

    python tests/mod_settings_keep_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_settings_check.c (which includes the file) with the platform layer. tests/mod_page_test.py has the same
through a data mod's page, tests/mods/test_settings.py through a Lua script's.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from builtin_mods_test import link_dir
from menu_text_test import tables
from mod_page_test import ROOT, clang

DEFAULTS = 'on=1 level=5 mode=0 size=4'


class ModSettingsNoteTest(unittest.TestCase):
    def test_every_note_has_the_same_arguments_and_fits(self):
        # ModView.save_note has 257 bytes; the copy's name is the mod's id (64 at most) and ".ini.bak9"
        notes = ['UI_MODS_SETTINGS_' + n for n in ('SAVED', 'SAVED_COPY', 'SAVE_FAILED', 'NO_PLACE', 'UNFIT', 'UNREADABLE',
                                                   'REJECTED')]
        every = tables()
        for name in ('text_en', 'text_zh_hans'):
            for key in notes:
                english, text = every['text_en'][key], every[name][key]
                self.assertEqual(re.findall(rb'%[sd]', text), re.findall(rb'%[sd]', english), f'{name} {key}')
                self.assertLess(len(text) + (73 if key.endswith('COPY') else 0), 257, f'{name} {key}')
        # without a menu, and in the log, the words are mod_settings.c's own: the same English
        own = (ROOT / 'runtime/mod_settings.c').read_text(encoding='utf-8')
        own = own[own.index('english[MOD_NOTE_COUNT]={'):]
        own = re.findall(r'"(.*)"', own[:own.index('};')])
        self.assertEqual(own, [every['text_en'][key].decode() for key in notes])


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModSettingsKeepTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        tmp, rt = Path(cls.build.name), ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        stub = []
        if os.name != 'nt':   # linux.c's one SDL call, so no SDL headers are needed
            (tmp / 'sdl/SDL3').mkdir(parents=True)
            (tmp / 'sdl/SDL3/SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (tmp / 'sdl/stub.c').write_text('#include <SDL3/SDL_clipboard.h>\n'
                                            'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = [f'-I{tmp / "sdl"}', str(tmp / 'sdl/stub.c')]
        cls.exe = tmp / ('mod_settings_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration', f'-I{rt}',
                        f'-I{rt / "platform"}', *stub, str(ROOT / 'tests/mod_settings_check.c'),
                        str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs, '-o', str(cls.exe)],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name) / 'mod-settings'
        self.dir.mkdir()
        self.ini, self.copy = self.dir / 'demo.ini', self.dir / 'demo.ini.bak'
        self.copies = [self.copy] + [self.dir / f'demo.ini.bak{i}' for i in range(2, 10)]

    def run_check(self, *commands):
        r = subprocess.run([str(self.exe), self.dir.as_posix(), *commands], capture_output=True, text=True,
                           encoding='utf-8', timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def load(self):
        """(the values, the note) of a new start."""
        values, note = self.run_check('load')[-1].split(' note=', 1)
        return values.removeprefix('load ').removesuffix(' dirty=0'), note

    def test_an_unfit_value_resets_only_itself(self):
        for bad in ('level=i:500', 'level=b:1', 'level=', 'level=i:7x', 'level=i:7\nlevel=i:8'):
            with self.subTest(bad):
                self.ini.write_text(f'version=1\non=b:0\n{bad}\nmode=e:bright\nsize=i:9\n')
                values, note = self.load()
                self.assertEqual(values, 'on=0 level=5 mode=1 size=9')
                self.assertIn('1', note)
        self.ini.write_text('version=1\non=b:0\nlevel=i:2\nmode=e:gone\nsize=i:0\n')
        values, note = self.load()
        self.assertEqual(values, 'on=0 level=2 mode=0 size=4')
        self.assertIn('2', note)

    def test_every_write_is_told(self):
        """The safe start keeps its record by it. The program ends with 3 when a write was told twice, or not, or none was made."""
        self.ini.write_text('version=1\non=b:0\nlevel=i:2\n', newline='\n')
        said = self.run_check('load', 'set:level:3', 'put:level=i:7', 'put:level=7', 'replace:level=i:8', 'restore')
        self.assertEqual(said[-4:], ['put 0', 'put 1', 'replace 0', 'restore 1 1 1'])
        self.assertEqual(self.ini.read_text(), 'version=1\nlevel=i:8\n')

    def test_the_good_file_says_nothing_and_gets_no_copy(self):
        self.ini.write_text('version=1\non=b:0\nlevel=i:2\nmode=e:bright\nsize=i:9\n')
        self.assertEqual(self.load(), ('on=0 level=2 mode=1 size=9', ''))
        self.run_check('load', 'set:level:3')
        self.assertFalse(self.copy.exists())

    def test_a_line_that_is_none_leaves_the_others(self):
        self.ini.write_text('version=1\non=b:0\ngarbage\nsize=i:9\n')
        self.assertEqual(self.load()[0], 'on=0 level=5 mode=0 size=9')
        self.run_check('load', 'set:level:3')
        self.assertIn('garbage', self.copy.read_text())

    def test_the_old_file_is_copied_before_the_first_save_that_loses_something(self):
        old = 'version=1\non=b:0\nlevel=i:500\nmode=e:bright\nsize=i:9\n'
        self.ini.write_text(old, newline='\n')
        self.load()
        self.assertEqual(self.ini.read_text(), old)   # a start alone writes nothing
        self.assertFalse(self.copy.exists())
        self.assertRegex(self.run_check('load', 'set:size:8')[-1], r'^set 1 dirty=0 note=.* demo\.ini\.bak\.$')
        self.assertEqual(self.copy.read_text(), old)
        self.assertEqual(self.ini.read_text(), 'version=1\non=b:0\nlevel=i:5\nmode=e:bright\nsize=i:8\n')

    def test_every_later_loss_gets_a_copy_of_its_own(self):
        first = 'version=1\non=b:0\nlevel=i:500\n'
        self.ini.write_text(first, newline='\n')
        self.run_check('load', 'set:size:8')
        good = 'version=1\non=b:0\nlevel=i:7\nmode=e:bright\nsize=i:9\n'
        for i, bad in enumerate((good.replace('i:9', 'i:77'), good.replace('=1', '=2'), good + '# x\n' * 2000), 2):
            with self.subTest(i):
                self.ini.write_text(bad, newline='\n')
                self.assertRegex(self.run_check('load', 'set:level:3')[-1], rf'^set 1 dirty=0 note=.* demo\.ini\.bak{i}\.$')
                self.assertEqual(self.copies[i - 1].read_text(), bad)
        self.assertEqual(self.copy.read_text(), first)
        self.assertFalse(self.copies[4].exists())

    def test_the_same_file_again_needs_no_second_copy(self):
        for text in ('version=1\nsize=i:77\n', 'version=1\nsize=i:78\n', 'version=1\nsize=i:77\n', 'version=1\nsize=i:78\n'):
            self.ini.write_text(text, newline='\n')
            out = self.run_check('load', 'set:level:3')[-1]
            self.assertTrue(out.endswith(' demo.ini.bak.' if '77' in text else ' demo.ini.bak2.'), out)
        big = 'version=1\n' + '# x\n' * 2000   # too big to read: moved, once
        for _ in range(2):
            self.ini.write_text(big, newline='\n')
            self.assertTrue(self.run_check('load', 'set:level:3')[-1].endswith(' demo.ini.bak3.'))
            self.assertEqual(self.load()[0], 'on=1 level=3 mode=0 size=4')
        self.assertEqual(self.copies[2].read_text(), big)
        self.assertEqual([x.exists() for x in self.copies[:4]], [True, True, True, False])

    def test_with_every_name_taken_the_last_copy_is_replaced(self):
        for name in self.copies:
            name.write_text('taken')
        for bad in ('version=1\nsize=i:77\n', 'version=1\n' + '# x\n' * 2000):   # copied, and moved
            self.ini.write_text(bad, newline='\n')
            self.assertRegex(self.run_check('load', 'set:level:3')[-1], r'^set 1 .* demo\.ini\.bak9\.$')
            self.assertEqual([x.read_text() for x in self.copies], ['taken'] * 8 + [bad])

    def test_a_file_of_another_format_is_copied_whole(self):
        for text in ('version=2\nlevel=i:7\n', 'level=i:7\n', 'version=1\nlevel=i:7\n\0\0\n'):
            with self.subTest(text):
                self.copy.unlink(missing_ok=True)
                self.ini.write_bytes(text.encode())
                values, note = self.load()
                self.assertEqual(values, DEFAULTS)
                self.assertTrue(note)
                self.run_check('load', 'set:size:8')
                self.assertEqual(self.copy.read_bytes(), text.encode())

    def test_an_empty_file_does_not_take_the_copys_place(self):
        # what a power cut leaves: nothing to keep, and the one copy stays free for a file with something in it
        for data in (b'', b'\0' * 60, b'\r\n \n'):
            with self.subTest(data):
                self.ini.write_bytes(data)
                self.assertEqual(self.load()[0], DEFAULTS)
                self.assertTrue(self.run_check('load', 'set:size:8')[-1].startswith('set 1'))
                self.assertFalse(self.copy.exists())

    def test_unknown_keys_stay_in_the_file(self):
        # another version of the mod wrote them: going back to it finds them again
        self.ini.write_text('version=1\nolder=i:8\non=b:0\nnewer=e:deep\n')
        self.assertEqual(self.load(), ('on=0 level=5 mode=0 size=4', ''))
        self.run_check('load', 'set:level:3', 'set:level:4')
        self.assertEqual(self.ini.read_text(),
                         'version=1\non=b:0\nlevel=i:4\nmode=e:calm\nsize=i:4\nolder=i:8\nnewer=e:deep\n')
        self.assertFalse(self.copy.exists())

    def test_a_setting_that_comes_back_has_its_kept_value(self):
        # demo's page always has "level"; here it was away for a version, as a page without it saved the file
        self.ini.write_text('version=1\non=b:0\nmode=e:calm\nsize=i:4\nlevel=i:7\n')
        self.assertEqual(self.load(), ('on=0 level=7 mode=0 size=4', ''))
        self.ini.write_text('version=1\non=b:0\nmode=e:calm\nsize=i:4\nlevel=i:70\n')   # it no longer fits
        self.assertEqual(self.load()[0], 'on=0 level=5 mode=0 size=4')

    def test_unknown_keys_past_the_files_limit_are_copied_first(self):
        old = 'version=1\n' + ''.join(f'gone{i:03}=i:1234567\n' for i in range(240))   # over 4,096 bytes with the page's own
        old = old[:4090].rsplit('\n', 1)[0] + '\n'
        self.ini.write_text(old, newline='\n')
        self.assertTrue(self.run_check('load', 'set:level:3')[-1].startswith('set 1'))
        # the page's own first, then as many whole lines as the reader takes
        known, kept = 'version=1\non=b:1\nlevel=i:3\nmode=e:calm\nsize=i:4\n', self.ini.read_text()
        self.assertTrue(kept.startswith(known + 'gone000='))
        self.assertTrue(old.split('\n', 1)[1].startswith(kept[len(known):]))
        self.assertTrue(4096 - 18 < self.ini.stat().st_size <= 4096)
        self.assertEqual(self.load()[0], 'on=1 level=3 mode=0 size=4')
        self.run_check('load', 'set:level:4', 'set:level:3')   # again and again: the same file
        self.assertEqual(self.ini.read_text(), kept)
        self.assertEqual(self.copy.read_text(), old)

    def test_a_file_too_big_to_read_is_moved_aside(self):
        old = 'version=1\nlevel=i:7\n' + '# x\n' * 2000
        self.ini.write_text(old, newline='\n')
        values, note = self.load()
        self.assertEqual(values, DEFAULTS)
        self.assertTrue(note)
        self.assertTrue(self.run_check('load', 'set:size:8')[-1].startswith('set 1'))
        self.assertEqual(self.copy.read_text(), old)
        self.assertEqual(self.load()[0], 'on=1 level=5 mode=0 size=8')

    @unittest.skipUnless(os.name == 'nt', 'a file nobody else may open is a Windows thing')
    def test_a_file_another_program_holds_is_left_and_read_later(self):
        old = 'version=1\nlevel=i:7\nmode=e:bright\n'
        self.ini.write_text(old, newline='\n')
        out = self.run_check('hold', 'load', 'set:size:8', 'drop')
        self.assertIn(DEFAULTS, out[2])
        self.assertTrue(out[3].startswith('set 0 dirty=1'), out)
        self.assertEqual(self.ini.read_text(), old)
        self.assertEqual(self.load()[0], 'on=1 level=7 mode=1 size=4')
        # let go before the save: the file the start could not read is still copied first, beside an older copy too
        self.copy.write_text('an older one')
        self.run_check('hold', 'load', 'drop', 'set:size:8')
        self.assertEqual((self.copy.read_text(), self.copies[1].read_text()), ('an older one', old))

    def test_no_copy_no_save(self):
        # no copy can be made (folders have the names): the old file stays as it is, and the page says so
        for old in ('version=1\non=b:0\nlevel=i:500\n', 'version=1\n' + '# x\n' * 2000):
            self.ini.write_text(old, newline='\n')
            for name in self.copies:
                name.mkdir(exist_ok=True)
            self.assertTrue(self.run_check('load', 'set:size:8')[-1].startswith('set 0 dirty=1'))
            self.assertEqual(self.ini.read_text(), old)

    def test_a_linked_settings_folder_is_left_alone(self):
        real = self.dir.with_name('elsewhere')
        self.dir.rmdir()
        real.mkdir()
        link_dir(real, self.dir)
        for old in (None, 'version=1\non=b:0\nlevel=i:500\n'):
            if old:
                (real / 'demo.ini').write_text(old, newline='\n')
            for size in ('8', '7'):
                said = self.run_check('load', f'set:size:{size}')[-1]
                self.assertTrue(said.startswith('set 0 dirty=1 note=Persistence unavailable'), said)
            self.assertEqual([p.name for p in real.iterdir()], ['demo.ini'] if old else [])
        self.assertEqual((real / 'demo.ini').read_text(), old)

    def test_the_log_hears_it_in_english(self):
        self.ini.write_text('version=1\nlevel=i:500\nsize=i:77\n')
        out = self.run_check('other', 'load')
        self.assertEqual(out[0], 'line Stored values that no longer fit: 2, back at the default. The others are kept.')
        self.assertRegex(out[1], r'note=\[\d\] 2$')
        self.ini.write_text('version=2\n')
        self.assertEqual(self.run_check('other', 'load')[0], 'line Stored settings rejected; using defaults.')
        self.ini.write_text('version=1\n')
        self.assertEqual(len(self.run_check('other', 'load')), 1)

    # without the page: a script mod that has not run yet (the catalog's profiles write its file)

    def test_the_values_of_a_file_without_its_page(self):
        self.assertEqual(self.run_check('stored'), ['stored result=0'])
        self.ini.write_text('version=1\non=b:0\ngarbage\nmode=e:bright\n')
        self.assertEqual(self.run_check('stored'), ['stored on=b:0 mode=e:bright result=1'])
        self.ini.write_text('version=2\non=b:0\n')
        self.assertEqual(self.run_check('stored'), ['stored result=-1'])

    def test_replaced_values_are_checked_at_the_next_start(self):
        self.assertEqual(self.run_check('replace:level=i:7,mode=e:bright,size=i:99'), ['replace 0'])
        self.assertEqual(self.ini.read_text(), 'version=1\nlevel=i:7\nmode=e:bright\nsize=i:99\n')
        self.assertFalse(self.copy.exists())   # there was no file
        values, note = self.load()
        self.assertEqual(values, 'on=1 level=7 mode=1 size=4')   # 99 does not fit
        self.assertIn('1', note)

    def test_replacing_copies_a_file_that_loses_a_value(self):
        self.ini.write_text('version=1\nlevel=i:7\n', newline='\n')
        self.run_check('replace:level=i:8,on=b:0')
        self.assertFalse(self.copy.exists())
        old = self.ini.read_text()
        self.run_check('replace:level=i:9')
        self.assertEqual(self.copy.read_text(), old)
        self.run_check('replace:on=b:1')
        self.assertEqual(self.copy.read_text(), old)   # the first copy stays
        self.assertEqual(self.ini.read_text(), 'version=1\non=b:1\n')

    def test_values_the_file_cannot_hold_are_refused(self):
        self.assertEqual(self.run_check('replace:level=7,=i:1,mode=e:a\nsize=i:9,on=b:0'), ['replace 3'])
        self.assertEqual(self.ini.read_text(), 'version=1\non=b:0\n')

    def test_a_refused_value_does_not_lose_the_old_one_without_a_copy(self):
        old = 'version=1\nlevel=i:7\non=b:1\n'
        self.ini.write_text(old, newline='\n')
        self.assertEqual(self.run_check('replace:level=7,on=b:0'), ['replace 1'])
        self.assertEqual(self.copy.read_text(), old)

    def test_no_copy_no_replace(self):
        old = 'version=1\nlevel=i:7\n'
        self.ini.write_text(old, newline='\n')
        for copy in self.copies:
            copy.mkdir()
        self.assertEqual(self.run_check('replace:on=b:0'), ['replace -1'])
        self.assertEqual(self.ini.read_text(), old)


if __name__ == '__main__':
    unittest.main()
