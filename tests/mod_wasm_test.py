"""Mods whose script is WebAssembly beside Lua ones, in the real mod runtime on made-up events (tests/mod_wasm/check.c): the same mod in C
and in Lua does the same, a broken one is stopped alone and comes back at the next save load, author mode, and what is refused. No game files.

    python tests/mod_wasm_test.py    (needs clang with lld, or XCX_CLANG=<path>, and a clang for wasm32: the same one, or XCX_WASM_CC=<clang or
                                      zig>; it skips without clang, unless XCX_REQUIRE_CLANG=1. Builds wasm2c first, or takes XCX_WASM2C)
"""
import ctypes
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HERE = ROOT / 'tests' / 'mod_wasm'
sys.path[:0] = [str(ROOT / 'tests'), str(ROOT / 'tools'), str(ROOT / 'tools' / 'wasm_mod')]
import build_mod   # noqa: E402
import build_wasm2c   # noqa: E402
from prepare_lua import prepare   # noqa: E402
import wasm_mod_build_test as L   # noqa: E402  (a library's api)
from wasm_mod_build_test import own_key, signed   # noqa: E402


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


CC = clang()
WASM_CC = os.environ.get('XCX_WASM_CC') or CC
EVENTS = 100000
WIN = os.name == 'nt'


def to_wasm(source, out, env, *defines):
    flags = ['-O2', '-Wall', '-Wno-infinite-recursion', '-nostdlib', *defines, '-I', ROOT / 'tools' / 'wasm_mod']
    link = ['--no-entry', '-z', 'stack-size=16384', '--initial-memory=65536', '--max-memory=131072', '--strip-all']
    if Path(WASM_CC).stem == 'zig':
        subprocess.run([WASM_CC, 'cc', '-target', 'wasm32-freestanding', '-fno-sanitize=all', *flags, *('-Wl,' + x for x in ('--no-entry', '-z,stack-size=16384', *link[3:])),
                        source, '-o', out], check=True)
        return
    # the linker by itself: some LLVM packages have lld without its name for wasm
    lld = shutil.which('wasm-ld', path=env['PATH'])
    subprocess.run([WASM_CC, '--target=wasm32', '-ffreestanding', *flags, '-c', source, '-o', f'{out}.o'], check=True, env=env)
    subprocess.run([*([lld] if lld else [shutil.which('lld', path=env['PATH']), '-flavor', 'wasm']), *link, f'{out}.o', '-o', out], check=True, env=env)


@unittest.skipUnless(CC or os.environ.get('XCX_REQUIRE_CLANG'), 'no clang')
class ModWasm(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.root = Path(cls.temp.name)
        cls.key = own_key(cls)
        lua = prepare()
        libs = {f'l{x}.c' for x in ('auxlib', 'baselib', 'strlib', 'tablib', 'mathlib')}
        core = [p for p in lua.glob('*.c') if p.name not in ('lua.c', 'luac.c', 'linit.c') and (not p.name.endswith('lib.c') or p.name in libs)]
        R = ROOT / 'runtime'
        cls.exe = cls.root / 'check.exe'
        names = ('mod_package', 'mod_wasm', 'mod_store', 'wasm_lib', 'wasm_key', 'wasm_kit', 'mod_page', 'mod_feats_text', 'mod_menu', 'mod_native_ui', 'mod_provider', 'mod_provider_platform', 'sha256',
                 'mod_settings', 'platform/common', 'platform/win32' if WIN else 'platform/linux')
        env = dict(os.environ, PATH=str(Path(CC).parent) + os.pathsep + os.environ['PATH'])
        wasm2c = os.environ.get('XCX_WASM2C') or build_wasm2c.build(Path(CC).with_name('clang++' + build_wasm2c.EXE), cls.root / ('wasm2c' + build_wasm2c.EXE))

        def built(name, defines=(), source=None):
            wasm = cls.root / f'{name}.wasm'
            to_wasm(source or HERE / 'bad.c', wasm, env, *defines)
            build_mod.build(wasm, cls.root / 'mods-built', CC, wasm2c, os.environ.get('XCX_SYSROOT'))
            return wasm

        def shipped(mod):
            wasm = ROOT / 'tools' / 'data' / 'builtin-mods' / mod / 'main.wasm'
            build_mod.build(wasm, cls.root / 'mods-built', CC, wasm2c, os.environ.get('XCX_SYSROOT'))
            return wasm
        with ThreadPoolExecutor(4) as pool:
            host = pool.submit(subprocess.run, [CC, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Wno-sign-compare', '-Wno-missing-field-initializers', '-I', R, '-I', lua,
                                                HERE / 'check.c', *(R / f'{n}.c' for n in names), *core, ROOT / 'tests' / 'online_addon_stub.c', '-o', cls.exe,
                                                *(['-static', '-lbcrypt', '-lwinmm'] if WIN else ['-lm', '-lpthread', '-ldl'])], check=True, env=env)
            made = {'kill-chain': pool.submit(shipped, 'kill-chain'),
                    'calls': pool.submit(built, 'calls', (), HERE / 'calls.c'),
                    'early': pool.submit(built, 'early', (), HERE / 'early.c'),
                    'show': pool.submit(built, 'show', (), HERE / 'show.c'),
                    'show-stops': pool.submit(built, 'show-stops', ('-DSTOPS',), HERE / 'show.c'),
                    'counter': pool.submit(built, 'counter', (), ROOT / 'examples' / 'mods' / 'draw-counter' / 'main.c'),
                    'zone-tally': pool.submit(built, 'zone-tally', (), ROOT / 'examples' / 'mods' / 'zone-tally' / 'main.c'),
                    'same-kind': pool.submit(built, 'same-kind', (), ROOT / 'examples' / 'mods' / 'same-kind' / 'main.c'),
                    'tally': pool.submit(built, 'tally', (), ROOT / 'examples' / 'mods' / 'tally-c' / 'main.c')}
            made |= {f'bad{k}': pool.submit(built, f'bad{k}', (f'-DBAD={k}',)) for k in range(7)}
            host.result()
            cls.wasm = {k: v.result() for k, v in made.items()}

    def setUp(self):
        self.mods = Path(tempfile.mkdtemp(dir=self.root))

    def add(self, folder, wasm=None, lua=None, **more):
        d = self.mods / folder
        d.mkdir()
        if wasm:
            shutil.copy(self.wasm.get(wasm, wasm), d / 'main.wasm')
        else:
            shutil.copy(lua, d / 'main.lua')
        what = {'id': folder, 'script': 'main.wasm' if wasm else 'main.lua', 'requires': ['wasm-mods'] if wasm else [], **more}
        (d / 'mod.json').write_text(json.dumps(what))

    def run_mods(self, events, seed=1, author=None, **env):
        (self.mods / 'enabled.txt').write_text('\n'.join(sorted(p.name for p in self.mods.iterdir() if p.is_dir())) + '\n')
        r = subprocess.run([self.exe, self.mods, str(events), str(seed), *([str(author)] if author else [])], capture_output=True, text=True, timeout=120,
                           env=dict(os.environ, **env))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn('accounting', r.stdout)
        self.did = {m[1]: m[2] for m in re.finditer(r'^did: (\S+) (.*)$', r.stdout, re.M)}
        return r.stdout

    def three(self):
        """The mod with every call in C and in Lua, and the example."""
        self.add('calls-c', 'calls')
        self.add('calls-l', lua=HERE / 'calls.lua')
        self.add('tally-c', 'tally')

    def same(self, out):
        self.assertNotIn(' error ', out)
        self.assertEqual(self.did['calls-c'], self.did['calls-l'])
        self.assertIn('tally-c', self.did)

    def test_the_same_as_lua(self):
        self.three()
        for seed in range(1, 4):
            out = self.run_mods(EVENTS, seed)
            self.same(out)
        print('\n' + '\n'.join(x for x in out.splitlines() if x.startswith(('did', 'time'))))
        self.assertEqual(re.findall('calls-c log settings: (.*)', out), ['power is 2'])   # once, when the page's value changed

    def test_on_and_off_in_play(self):
        self.three()
        out = self.run_mods(1000, SWITCHES='60')
        self.assertNotIn(' error ', out)
        self.assertNotIn('switches: some', out)
        self.assertNotIn('switches: heard', out)
        self.assertRegex(out, 'switches: all on 60 times, all off 60 times')

    def test_a_library_made_after_the_start(self):
        self.three()
        sha = hashlib.sha256(self.wasm['calls'].read_bytes()).hexdigest()
        note = str(next((self.root / 'mods-built').glob(sha + '-*.json')))
        out = self.run_mods(0, LATE=note)
        self.assertEqual(re.findall('^late: (.*)', out, re.M), ['calls-c held back', 'being made: 1 wait', 'made: 0 wait'])
        self.assertNotIn(' error ', out)
        self.assertEqual(set(self.did), {'calls-c', 'calls-l', 'tally-c'})
        out = self.run_mods(0, LATE=note, LATE_FAILS='1')
        self.assertIn("late: can't be made: 0 wait", out)
        self.assertRegex(out, 'calls-c.*the reason')
        self.assertEqual(set(self.did), {'calls-l', 'tally-c'})

    def test_what_a_script_shows(self):
        self.add('show', 'show')
        self.add('show-stops', 'show-stops')
        out = self.run_mods(3000)
        shown = {tuple(x.split()[1:3]): [int(n) for n in x.split()[3:]] for x in out.splitlines() if x.startswith('shown')}
        size, heard, again = shown['show', '0']
        self.assertEqual((size, again), (4, 0))   # the same bytes are not given twice
        self.assertGreater(heard, 100)
        self.assertEqual([shown[m, '1'][0] for m in ('show', 'show-stops') if (m, '1') in shown], [0, 0])   # turned off: nothing is left
        size, count = shown['show-stops', '0'][:2]   # stopped, and it comes back at a save load, counting from none
        self.assertTrue(size == 4 and 0 < count <= 100, count)
        self.assertRegex(out, 'show-stops.*stopped')
        state = struct.pack('<I', heard)
        api = self.library('show')
        self.assertEqual((api.start_side(L.DRAWS, 1000000), *self.draw(api, state)[:2]), (0, 0, 1))
        self.assertEqual([s.v[2] for s in self.draw(api, state)[2]], [heard])
        self.assertEqual(self.draw(api, b'')[:2], (0, 0))

    def library(self, name):
        note = json.loads(next((self.root / 'mods-built').glob(hashlib.sha256(self.wasm[name].read_bytes()).hexdigest() + '-*.json')).read_text())
        lib = ctypes.CDLL(str(self.root / 'mods-built' / note['library']))
        lib.wasm_mod_api.restype = ctypes.POINTER(L.Api)
        return lib.wasm_mod_api().contents

    @staticmethod
    def draw(api, state=b'', target=0, ms=1, **values):
        names, n = b''.join(k.encode().ljust(48, b'\0') for k in values), len(values)
        feed = L.Feed(n, 0, target, names, (L.U * max(n, 1))(*values.values()), None, None)
        stay, box, shapes = ctypes.c_int(), ctypes.POINTER(L.Box)(), ctypes.POINTER(L.Shape)()
        code = api.draw(ms, feed, state, len(state), 10000, stay)
        return code, stay.value, [shapes[i] for i in range(api.shapes(box, shapes))]

    def test_the_example_that_draws(self):
        api = self.library('counter')
        self.assertEqual((api.start_side(L.DRAWS, 1000000), self.draw(api, defeated=0)), (0, (0, 0, [])))
        code, stay, shapes = self.draw(api, defeated=12345)
        self.assertEqual((code, stay, [bytes(s.text[:s.len]) for s in shapes]), (0, 1, [b'', b'{label}', b'12345']))
        self.assertLess(api.steps_of(L.DRAWS), 1000)

    def test_the_example_that_keeps_and_shares(self):
        """Its script counts by zone in the store and shares what the box shows; with a load every now and then, and beside another mod."""
        self.add('zone-tally', 'zone-tally')
        self.add('calls-c', 'calls')
        out = self.run_mods(20000, SWITCHES='3')
        self.assertNotIn(' error ', out)
        held = {k: int(v) for who, k, v in re.findall(r'^held: (\S+) store/(\S+) (\d+)$', out, re.M) if who == 'zone-tally'}
        everything = held.pop('all')
        self.assertAlmostEqual(everything, 0.8 * 20600, delta=300)   # every defeat: 8 of 10 events, of 20,000 and the 3 x 200 between the switches
        self.assertLess(sum(held.values()), everything)   # after a load the zone comes with an event of its own
        self.assertEqual(set(held), {f'zone/{1500 + k}' for k in range(7)})
        self.assertGreater(min(held.values()), 100)
        self.assertRegex(out, rf'tally: 0 8 \d+ {everything}\b')   # what its script shared last
        self.assertRegex(out, r'tally: 1 0 0 0')   # its script is gone, and what it shared
        api, size, asked = self.library('zone-tally'), 8, []

        def keep(mod, ask, got):
            k = ask.contents
            asked.append((mod, k.what, k.side, ctypes.string_at(k.name, k.len), k.n))
            ctypes.memmove(k.to, struct.pack('<II', 12, 345), size)
            got[0] = size
        keep = L.KEEP(keep)
        api.keep_host(L.DRAWS, keep, 5)
        self.assertEqual(api.start_side(L.DRAWS, 1000000), 0)
        code, stay, shapes = self.draw(api)
        self.assertEqual((code, stay, [bytes(s.text[:s.len]) for s in shapes]), (0, 1, [b'', b'Beaten here', b'12', b'In all', b'345']))
        self.assertEqual(asked, [(5, L.SHARED, L.DRAWS, b'tally', 8)])
        size = 0
        self.assertEqual(self.draw(api)[:2], (0, 0))

    def test_the_example_with_a_target(self):
        api = self.library('same-kind')
        self.assertEqual((api.start_side(L.DRAWS, 1000000), self.draw(api, row=1, family=600)), (0, (0, 0, [])))
        PANEL, QUAD, TEXT = range(3)
        for target, family, lit in ((0, 600, False), (601, 600, False), (600, 600, True), (0, 0, False)):
            code, stay, shapes = self.draw(api, target=target, row=37, family=family)
            self.assertEqual((code, stay, [s.what for s in shapes]), (0, 1, [PANEL] + [QUAD] * lit + [TEXT, TEXT]))
            self.assertEqual((bytes(shapes[-1].text[:2]), shapes[-1].style), (b'37', 2 | 4 | 8))
        self.assertLess(api.steps_of(L.DRAWS), 1000)

    def test_kill_chain(self):
        """Our own mod as it ships: its counter from 5 in a row, lit by its family, each level said for 4 s, the break for 0.75 s."""
        api, (PANEL, QUAD, TEXT, BAR) = self.library('kill-chain'), range(4)
        self.assertEqual(api.start_side(L.DRAWS, 1000000), 0)
        ms, last = 10000, 0
        for chain, bonus, top in ((0, 0, 0), (1, 0, 0), (4, 0, 0), (5, 5, 0), (9, 5, 0), (10, 10, 0), (20, 15, 0), (34, 15, 0), (35, 20, 1), (1000, 20, 1)):
            for target in (610, 600, 0):
                code, stay, shapes = self.draw(api, target=target, ms=ms, chain=chain, kind=610, breaks=0, broke=0)
                texts = [bytes(s.text[:s.len]) for s in shapes if s.what == TEXT]
                if not bonus:
                    self.assertEqual((code, stay, shapes), (0, 0, []))
                    continue
                self.assertEqual((code, stay), (0, 1), chain)
                self.assertEqual([s.what for s in shapes[:2]], [PANEL, QUAD if target == 610 else TEXT], (chain, target))
                said = [b'{level-up} +%d%%' % bonus] * 2 if bonus != last else []   # a shadow and the words
                self.assertEqual(texts, [b'{counter}'] + [b'%d' % chain] * (1 + top) + said, chain)
                self.assertEqual([s.what for s in shapes].count(BAR), 1)
                last, ms = bonus, ms + 5000
        gone = {'target': 600, 'chain': 1, 'kind': 600, 'breaks': 1, 'broke': 1000}
        for past, seen in ((0, True), (100, True), (749, True), (750, False), (900, False)):
            code, stay, shapes = self.draw(api, ms=ms + past, **gone)
            self.assertEqual((code, stay, bool(shapes)), (0, int(seen), seen), past)
            self.assertEqual(any(bytes(s.text[:s.len]) == b'1000' for s in shapes), seen, past)
        self.assertEqual(self.draw(api, ms=ms + 1000, **{**gone, 'breaks': 2, 'broke': 7})[:2], (0, 1))
        self.assertEqual(self.draw(api, ms=ms + 1100, chain=0, kind=0, breaks=0, broke=0), (0, 0, []))   # another save

    def test_the_list_of_calls(self):
        listed = json.loads((ROOT / 'tools' / 'data' / 'mod_calls.json').read_text(encoding='utf-8'))
        events = set(re.findall(r'^\s*\[MOD_EV_\w+\] = "([\w.]+)"', (ROOT / 'runtime' / 'mod_events.c').read_text(encoding='utf-8'), re.M))
        self.assertEqual({'on_' + e.replace('.', '_') for e in events} | {'init', 'on_started', 'on_settings_changed'}, set(listed['handlers']))
        fields = {k.lower(): v for k, v in listed['constants'][0][1].items()}
        enum = re.search(r'enum \{ (WASM_FIELD_SEQ.*?), WASM_FIELDS \}', (ROOT / 'runtime' / 'wasm_mod.h').read_text(encoding='utf-8'))[1]
        self.assertEqual({n.strip().lower().replace('wasm_field_', 'event_'): i for i, n in enumerate(enum.split(','))}, fields)
        # every call of Lua's api=2 host is there for WebAssembly too, but for these
        lua = set(re.findall(r'"host\.([\w.]+)"', (ROOT / 'runtime' / 'mod_runtime.c').read_text(encoding='utf-8')))
        alone = {'started', 'answer.set', 'feats.add', 'feats.raise', 'feats.register', 'api', 'id', 'limits', 'settings.register', 'settings.get', 'provider.status', 'provider.submit', 'ui.status', 'ui.enable', 'menu.register',
                 'native_ui.report', 'native_ui.details_status', 'native_ui.toast', 'online.register_addon'}
        self.assertEqual({x.replace('.', '_') for x in lua - alone}, {c['name'] for c in listed['calls'] if not c['say'].startswith(('draw', 'screen:'))} - {'show', 'limit', 'setting', 'event_get', 'store_get', 'store_set', 'share', 'shared'})

    def test_author_mode(self):
        self.three()
        for author in (1, 77):
            out = self.run_mods(EVENTS // 5, 2, author)
            self.same(out)
            self.assertIn('mods: calls-c started again at the save load (author mode)', out)

    def test_author_mode_starts_a_stopped_mod_once(self):
        self.add('bad1', 'bad1')
        out = self.run_mods(600, 5, 1)
        again = out.count('bad1 started again at the save load')
        self.assertGreater(out.count('bad1 back after a save load'), 2)
        self.assertEqual(out.count('bad1 log init: begins'), 1 + again)

    def test_a_mod_that_fails_at_its_start(self):
        """It is off, its library is let go (a second mod with the same file fails by itself), and no event reaches it."""
        self.three()
        self.add('init-a', 'bad6')
        self.add('init-b', 'bad6')
        out = self.run_mods(2000)
        for name in ('init-a', 'init-b'):
            self.assertEqual(re.findall(f'mods: {name} error (.*)', out), ['init: divided by zero'])
            self.assertNotIn(f'{name} back after', out)
            self.assertNotIn(name, self.did)
        self.assertEqual(self.did['calls-c'], self.did['calls-l'])

    def test_asking_before_the_game_has_started(self):
        for early in ('', '1'):
            with self.subTest(early=early):
                self.setUp()
                self.add('early', 'early')
                out = self.run_mods(50, XCX_CHECK_EARLY=early) if early else self.run_mods(50)
                self.assertEqual(out.count('before the game has started'), 1 if early else 0)
                self.assertEqual(out.count('asks for "no such", which its mod.json does not have'), 1)
                self.assertNotIn('nor this', out)   # said once a mod
                self.assertTrue(self.did['early'].startswith('1 calls' if early else '10 calls'), self.did)

    def test_lua_mods_share_among_themselves(self):
        """What two Lua mods that ask for too much get is the same with WebAssembly mods beside them."""
        for name in ('heavy-a', 'heavy-b'):
            self.add(name, lua=HERE / 'heavy.lua')
        out = self.run_mods(200)
        alone = self.did
        self.assertNotIn(' error ', out)
        self.assertEqual(set(alone), {'heavy-a'}, out)
        for name in ('calls', 'tally', 'bad0', 'early'):
            self.add(f'{name}-w', name)
        out = self.run_mods(200)
        self.assertNotIn(' error ', out)
        self.assertEqual({k: v for k, v in self.did.items() if k.startswith('heavy')}, alone)

    def test_a_broken_mod_is_stopped_alone(self):
        self.three()
        self.run_mods(5000, 3)
        alone = self.did
        for k in range(6):
            self.add(f'bad{k}', f'bad{k}')
        out = self.run_mods(5000, 3)
        for k, why in enumerate(('step limit exceeded: 200000 an event', 'outside its memory', 'called itself too deep', 'divided by zero', 'log exceeds 256 bytes'), 1):
            with self.subTest(why=why):
                self.assertRegex(out, rf'mods: bad{k} error game: .*{why}')
                self.assertGreater(len(re.findall(rf'mods: bad{k} back after a save load', out)), 10)
        self.assertNotIn('bad0 error', out)
        for name, did in alone.items():   # the others heard every event and did what they did without the broken ones
            self.assertEqual(self.did[name], did, name)
        print('\n' + re.search('^time.*', out, re.M)[0])

    def test_the_mod_that_crashed_is_known(self):
        """A crash in a mod's library, as the crash report sees it: the library's own name says nothing of the mod."""
        self.three()
        self.add('zone-tally', 'zone-tally')
        for mod in ('calls-c', 'zone-tally'):
            out = self.run_mods(0, CRASH=mod)
            self.assertRegex(out, rf'(?m)^crash: .* in \S+, the mod is {mod}$')
            self.assertNotIn('in the game', out)
        out = self.run_mods(0, CRASH='calls-c', CRASH_CLOSED='1')
        self.assertEqual(re.findall('^library: (.*)', out, re.M), ['calls-c', "nobody's"])

    def test_memory_is_given_back(self):
        self.add('calls-c', 'calls')
        self.add('tally-c', 'tally')
        out = self.run_mods('again', 200)
        started, left = map(int, re.search(r'again: (\d+) started, (-?\d+) KB left', out).groups())
        self.assertEqual(started, 400)
        self.assertLess(left, 500)   # each has 64 KB, and a start that kept it would leave 25 MB

    def test_refused(self):
        self.three()
        self.add('no-requires', 'bad0', requires=[])
        self.add('old-api', 'bad0', api=1)
        self.add('twin-a', 'bad0')
        self.add('twin-b', 'bad0')
        unbuilt = self.root / 'unbuilt.wasm'
        unbuilt.write_bytes(self.wasm['bad0'].read_bytes() + b'\0\1\0')   # an empty custom part: another file, never built
        self.add('unbuilt', unbuilt)
        self.add('word-only', 'bad0', requires=[], name='wasm-mods', needs=['wasm-mods'])
        self.add('refused', 'bad4')   # left out as a data mod: hears nothing
        out = self.run_mods(2000)
        for text in ('no-requires: a .wasm script needs "requires"', 'word-only: a .wasm script needs "requires"', 'old-api: a .wasm script is api 2', "twin-b error load: its script is the same file as twin-a's",
                     'unbuilt error load: the game has not made it ready for this PC yet', 'calls-c ready'):
            self.assertIn(text, out)
        self.assertNotIn('refused', self.did)
        self.assertNotIn('refused error', out)   # it would divide by zero at the fifth
        self.assertNotIn('twin-b', self.did)
        self.assertEqual(self.did['calls-c'], self.did['calls-l'])

    def test_a_library_that_is_not_the_one_built(self):
        """Neither a changed library nor one another builder or another PC made is loaded."""
        built = self.root / 'mods-built'
        note = next(p for p in built.glob('*.json') if json.loads(p.read_text())['library'] and p.name.startswith(build_mod.hashlib.sha256(self.wasm['bad0'].read_bytes()).hexdigest()))
        was = note.read_text()
        self.addCleanup(note.write_text, was)
        self.add('bad0', 'bad0')
        for change, why in (({'sha256': '0' * 64}, 'not the one that was built'), ({'builder': '0' * 64}, 'has not made it ready'),
                            ({'library': '../' + 'a' * 61 + Path(note.stem).suffix}, 'note of its build is damaged')):
            with self.subTest(change=change):
                note.write_text(was)
                note.write_text(signed(note, self.key.read_bytes(), **change))
                self.assertRegex(self.run_mods(100), f'bad0 error load: .*{why}')
                self.assertNotIn('bad0', self.did)
        note.write_text(was)
        other = next(p for p in built.glob('*.json') if p != note)
        for name, text in (('no signature', json.dumps({k: v for k, v in json.loads(was).items() if k != 'signature'})), ('changed', was.replace('"compiler": "', '"compiler": "x')),
                           ('another key', signed(note, b'k' * 32)), ('of another module', other.read_text()), ('more behind it', was + ' '), ('empty', '')):
            with self.subTest(name):
                note.write_text(text)
                self.assertRegex(self.run_mods(100), 'bad0 error load: .*has not made it ready')
                self.assertNotIn('bad0', self.did)
        note.write_text(was)
        self.assertNotIn('bad0 error load', self.run_mods(100))   # and as it was, it loads


if __name__ == '__main__':
    unittest.main()
