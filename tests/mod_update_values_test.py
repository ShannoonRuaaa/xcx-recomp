"""What the player has of a mod outlives its update: the stored settings and the saves' mod state are the same files, byte for byte,
after an update from the library, the way back to the version before and forward again, and after the process ended at any change to
the disk of each; the mod keeps its id and stays on or off. Each version's page then reads the values it should from that file.

The installs are the game's own (runtime/mod_library.c and mod_journal.c, through tests/mod_library_scan.c), the pages too
(runtime/mod_data_pages.c and mod_settings.c, through tests/mod_page_check.c).

    python tests/mod_update_values_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import unittest

import mod_journal_test as journal
import mod_page_test as page
from mod_library_keep_test import base, hosted, put

ON, OFF = 'core', 'pack'   # one mod runs, so its new version waits for the next start; the other is off and changes at once


def field(id_, type_, default, **more):
    return dict(id=id_, type=type_, default=default, label=id_.title(), **more)


def manifest(mid, version):
    """1.0 has the settings speed and extra. 1.1 calls speed pace, drops extra and has a new one; 1.2 is as 1.1."""
    old = version == '1.0'
    fields = [field('speed' if old else 'pace', 'integer', 3, min=0, max=10), field('extra' if old else 'glow', 'bool', False)]
    doc = {'id': mid, 'version': version, 'applies': 'restart',
           'flags': [{'name': 'found', 'type': 1, 'id': 60000}] + ([] if old else [{'name': 'new', 'type': 1, 'id': 60001}]),
           'settings': {'version': 2, 'id': 'options', 'title': 'Options', 'sections': [{'id': 'main', 'title': 'Main', 'fields': fields}]}}
    if not old:
        doc['was'] = {'settings': {'pace': ['speed']}}
    return json.dumps(doc).encode()


@unittest.skipUnless(base.clang(), 'clang is not installed')
class UpdateValues(journal.Journal):
    """The journal's own tests are not run again: only what is below."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        page.ModPageTest.setUpClass()
        cls.addClassCleanup(page.ModPageTest.tearDownClass)
        cls.pages_exe = page.ModPageTest.exe

    def lib_has(self, version):
        self.library(*(hosted(i, version, {'mod.json': manifest(i, version), 'README.md': b'read me ' + version.encode()})
                       for i in journal.NAMES))

    def have(self, *versions):
        super().have(*versions)
        self.run_game(f'switch-off {OFF}')
        for mid, speed in ((ON, 7), (OFF, 9)):
            put(self.dest / 'mod-settings', {f'{mid}.ini': b'version=1\nspeed=i:%d\nextra=b:1\n' % speed})
        put(self.dest / 'save/mods', {f'state-gamedata0{n}.json': json.dumps(
            {'mods': {mid: {'flags': {'found': 1}, 'values': {'logic/kills': n}, 'version': '1.0'} for mid in journal.NAMES}}).encode()
            for n in (1, 2)})
        self.before = self.players()

    def players(self):
        """Everything of the player's an install has no business with: each file, when it was written, and the lists of what is on."""
        files = {p.relative_to(self.dest).as_posix(): (p.read_bytes(), p.stat().st_mtime_ns)
                 for at in ('mod-settings', 'save') for p in sorted((self.dest / at).rglob('*')) if p.is_file()}
        return files, {name: ids for name, ids in self.lists().items() if name != 'catalog'}

    def same(self):
        """The player's files and lists are as they were, and each mod is there under its own id."""
        self.assertEqual(self.players(), self.before)
        self.assertEqual(self.before[1], {'romfs-enabled': [ON]})
        for mid in journal.NAMES:
            self.assertEqual(json.loads((self.root / mid / 'mod.json').read_bytes())['id'], mid)

    def pages(self, *commands):
        r = base.subprocess.run([str(self.pages_exe), 'pages', str(self.root), str(self.dest / 'mod-settings'), *commands],
                                capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def reads(self, *want):
        """The page of the version that is in place, with the player's values."""
        self.assertEqual(self.pages(f'get:{ON}', f'get:{OFF}'), [f'get 1 {w}' for w in want])
        self.same()   # reading a page writes nothing

    OLD = ('speed=7 extra=1', 'speed=9 extra=1')
    NEW = ('pace=7 glow=0', 'pace=9 glow=0')
    UPDATE = f'start-set {ON};start-set {OFF}'   # each an install of its own, as Update all asks for them

    def test_updated_back_and_forward_again(self):
        self.have('1.0')
        self.reads(*self.OLD)
        self.lib_has('1.1')
        self.start_with(steps=self.UPDATE)
        self.assertEqual(self.now(), {ON: ('1.0', None), OFF: ('1.1', '1.0')})
        self.reads(self.OLD[0], self.NEW[1])   # the one that runs has its old page until the next start
        self.start_with()
        self.assertEqual(self.now(), dict.fromkeys(journal.NAMES, ('1.1', '1.0')))
        self.reads(*self.NEW)
        for want, there in ((self.OLD, ('1.0', '1.1')), (self.NEW, ('1.1', '1.0'))):   # back, then forward
            self.start_with(steps=f'back {ON};back {OFF}')
            self.same()
            self.start_with()
            self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(journal.NAMES, there), []))
            self.reads(*want)

    def test_both_in_one_install(self):
        self.have('1.0')
        self.lib_has('1.1')
        self.start_with(steps=f'start-set {ON},{OFF}')
        self.same()
        self.start_with()
        self.assertEqual(self.now(), dict.fromkeys(journal.NAMES, ('1.1', '1.0')))
        self.reads(*self.NEW)

    def test_a_setting_changed_after_the_update(self):
        # only the player's change writes the file; the lines of the version before stay in it, so nothing is lost and no copy is made
        self.have('1.0')
        self.lib_has('1.1')
        self.start_with(steps=self.UPDATE)
        self.start_with()
        self.assertEqual(self.pages(f'set:{ON}:glow:1'), ['set 1'])
        self.assertEqual(sorted(p.name for p in (self.dest / 'mod-settings').iterdir()), [f'{ON}.ini', f'{OFF}.ini'])
        self.before = self.players()
        self.reads('pace=7 glow=1', self.NEW[1])
        self.start_with(steps=f'back {ON}')
        self.start_with()
        self.reads(self.OLD[0], self.NEW[1])
        self.start_with(steps=f'back {ON}')
        self.start_with()
        self.reads('pace=7 glow=1', self.NEW[1])

    def killed(self, prepare, steps, how='finish'):
        """The process ends at each change to the disk of these steps; the starts after it finish what was begun."""
        pages = {'1.0': self.OLD, '1.1': self.NEW}
        for n in self.until_the_end(prepare, lambda b: self.start_with(how, steps, XCX_TEST_BREAK=b)):
            with self.subTest(steps=steps, kill=n):
                files = self.players()[0]
                self.assertEqual(files, self.before[0])   # at once, before any start puts things right
                self.start()
                self.start_with()
                self.start()
                now = self.now()
                self.reads(*(pages[now[mid][0]][k] for k, mid in enumerate(journal.NAMES)))
                self.assertEqual((self.leftovers(), self.kept()), ([], []))

    def test_killed_during_the_update(self):
        def prepare():
            self.have('1.0')
            self.lib_has('1.1')
        self.killed(prepare, self.UPDATE + ';waits')

    def test_killed_while_the_new_version_takes_its_place(self):
        def prepare():
            self.have('1.0')
            self.lib_has('1.1')
            self.start_with('finish', self.UPDATE)
        self.killed(prepare, 'waits', 'swap')

    def test_killed_on_the_way_back(self):
        self.killed(lambda: self.have('1.0', '1.1'), f'back {ON};back {OFF};waits')

        def asked():
            self.have('1.0', '1.1')
            self.start_with('finish', f'back {ON}')
        self.killed(asked, 'waits', 'swap')


for name in dir(journal.Journal):   # the inherited ones
    if name.startswith('test_') and name not in vars(UpdateValues):
        setattr(UpdateValues, name, None)

if __name__ == '__main__':
    unittest.main()
