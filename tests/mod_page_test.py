"""Settings pages, version 1 and 2 (docs/mod-settings.md): runtime/mod_page.c's validator and JSON reader, and
runtime/mod_data_pages.c's pages of data mods (values, saving, next-start, mod.json read again).

    python tests/mod_page_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_page_check.c (which includes the two files and runtime/mod_settings.c) with the platform layer.
Lua's version 2 pages go through the same validator; tests/mods/test_settings.py checks that side.
"""
import copy
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


PAGE = {
    'version': 2, 'id': 'options', 'title': 'Classic ending', 'description': 'How the story ends.',
    'x-note': 'free for authors',
    'sections': [
        {'id': 'story', 'title': 'Story', 'description': 'What the ending changes.', 'fields': [
            {'id': 'al', 'type': 'enum', 'default': 'meets', 'label': 'Al', 'description': 'Whether Al joins.',
             'options': [{'id': 'meets', 'label': 'Meets you after chapter 12', 'description': 'As on the Wii U.'},
                         {'id': 'absent', 'label': 'Not in the game', 'x-why': 'note'}]},
            {'id': 'scene', 'type': 'bool', 'default': True, 'label': 'Wii U scene', 'shown_when': 'al=meets',
             'applies': 'next-start'},
        ]},
        {'id': 'pace', 'title': 'Pace', 'fields': [
            {'id': 'speed', 'type': 'integer', 'min': 1, 'max': 5, 'default': 3, 'label': 'Speed', 'applies': 'live'},
            {'id': 'extra', 'type': 'bool', 'default': False, 'label': 'Extra', 'shown_when': 'scene=false'},
        ]},
    ],
    'text': {
        'fr': {'title': 'Fin classique', 'al': 'Al (é)', 'al.desc': 'Si Al vous rejoint.',
               'al.meets': 'Vous rencontre après le chapitre 12', 'story': 'Histoire', 'story.desc': 'Ce qui change.'},
        'zh-Hans': {'al': '阿尔', 'al.absent.desc': '不在游戏中'},
    },
}


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModPageTest(unittest.TestCase):
    exe = None

    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        cls.exe = Path(cls.build.name) / ('mod_page_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration', f'-I{rt}',
                        f'-I{rt / "platform"}', str(ROOT / 'tests/mod_page_check.c'), str(rt / 'folder_json.c'),
                        str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs, '-o', str(cls.exe)],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def run_check(self, *args):
        r = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding='utf-8',
                           timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout

    def page(self, settings, *texts, raw=None):
        f = self.dir / 'mod.json'
        if raw is not None:
            f.write_bytes(raw.encode('utf-8'))
        else:
            doc = {'id': 'x', 'version': '1', 'features': ['a.b']}
            if settings is not None:
                doc['settings'] = settings
            f.write_text(json.dumps(doc, ensure_ascii=False), encoding='utf-8')
        return self.run_check('page', f, *texts)

    def refused(self, settings, part, raw=None):
        out = self.page(settings, raw=raw)
        self.assertIn('page -1', out)
        self.assertIn(part, out)
        return out

    def variant(self, edit):
        p = copy.deepcopy(PAGE)
        edit(p)
        return p

    # ---- the validator
    def test_full_version_2_page(self):
        out = self.page(PAGE, 'en:desc', 'en:al.desc', 'en:al.meets.desc', 'en:story.desc', 'fr:title', 'fr:al',
                        'fr:al.meets', 'zh-Hans:al.absent.desc', 'fr:scene', 'en:al.absent.desc')
        lines = out.splitlines()
        self.assertEqual(lines[0], 'page 1')
        self.assertEqual(lines[1], 'version 2 id options title Classic ending sections 2 fields 4 buttons 0')
        self.assertIn('section story Story', lines)
        self.assertIn('field al Al 3 0 1 0 section 1 next 0 shown 0 0 options meets absent', lines)
        self.assertIn('field scene Wii U scene 1 0 1 1 section 1 next 1 shown 1 0 options', lines)
        self.assertIn('field speed Speed 2 1 5 3 section 2 next 0 shown 0 0 options', lines)
        self.assertIn('field extra Extra 1 0 1 0 section 2 next 0 shown 2 0 options', lines)
        texts = [l[5:] for l in lines if l.startswith('text ')]
        self.assertEqual(texts, ['How the story ends.', 'Whether Al joins.', 'As on the Wii U.',
                                 'What the ending changes.', 'Fin classique', 'Al (é)',
                                 'Vous rencontre après le chapitre 12', PAGE['text']['zh-Hans']['al.absent.desc'], '-', '-'])

    def test_plain_fields_and_no_settings(self):
        out = self.page({'version': 2, 'id': 'p', 'title': 'T', 'fields': [
            {'id': 'on', 'type': 'bool', 'default': True, 'label': 'On'}]})
        self.assertIn('field on On 1 0 1 1 section 0', out)
        self.assertEqual(self.page(None).strip(), 'page 0')

    def test_version_1_ignores_unknown_keys_and_v2_keys(self):
        out = self.page({'version': 1, 'id': 'p', 'title': 'T', 'colour': 'red', 'actions': [{'id': 'go'}],
                         'fields': [{'id': 'on', 'type': 'bool', 'default': False, 'label': 'On',
                                     'description': 'ignored', 'applies': 'next-start', 'shown_when': 'x=y'}]},
                        'en:on.desc')
        self.assertIn('version 1 id p title T sections 0 fields 1 buttons 0', out)
        self.assertIn('field on On 1 0 1 0 section 0 next 0 shown 0 0', out)
        self.assertIn('text -', out)

    def test_strict_unknown_keys(self):
        self.refused(self.variant(lambda p: p.update(colour='red')), 'unknown key "colour"')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0].update(colour=1)),
                     'sections[0].fields[0]: unknown key "colour"')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0]['options'][1].update(colour=1)),
                     'sections[0].fields[0].options[1]: unknown key "colour"')
        self.refused(self.variant(lambda p: p['sections'][1].update(colour=1)), 'sections[1]: unknown key "colour"')

    def test_versions(self):
        self.refused(self.variant(lambda p: p.update(version=3)), 'page version 3 needs a newer build')
        self.refused(self.variant(lambda p: p.update(version=1.5)), '"version" is not 1 or 2')
        self.refused(self.variant(lambda p: p.pop('version')), '"version" missing')

    def test_shape_limits(self):
        self.refused(self.variant(lambda p: p.update(fields=[])), 'not both')
        many = [{'id': f's{i}', 'title': 'S', 'fields': [{'id': f'f{i}', 'type': 'bool', 'default': True,
                                                          'label': 'F'}]} for i in range(5)]
        self.refused(self.variant(lambda p: p.update(sections=many)), '1 to 4 sections')
        nine = [{'id': 'a', 'title': 'A', 'fields': [{'id': f'f{i}', 'type': 'bool', 'default': True, 'label': 'F'}
                                                     for i in range(9)]}]
        self.refused(self.variant(lambda p: p.update(sections=nine)), '8 fields at most')
        self.refused(self.variant(lambda p: p['sections'][1].update(fields=[])), 'at least one field')
        self.refused(self.variant(lambda p: p.update(actions=[{'id': 'go', 'label': 'Go'}])),
                     'a mod.json page has none')

    def test_ids(self):
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][0].update(id='al')), 'used twice')
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][0].update(id='story')), "is a section's id")
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][0].update(id='title')), 'kept for the page')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0]['options'][0].update(id='desc')),
                     'kept for the page')
        self.refused(self.variant(lambda p: p['sections'][1].update(id='story')), 'section id "story" is used twice')
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][0].update(id='Speed')), 'is not an id')

    def test_values(self):
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][0].update(default=9)), 'range holding')
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][0].update(default=2.5)), 'not a whole number')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0].update(default='gone')),
                     '"default" "gone" is not one of its option ids')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][1].update(default=1)), 'not true or false')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][1].update(applies='later')),
                     'not live or next-start')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0].update(type='slider')), 'not bool, integer')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0].update(options=[{'id': 'a', 'label': 'A'}])),
                     '(2 to 8)')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0].update(label='x' * 97)), '96 bytes at most')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0].update(label='two\nlines')), 'one line')

    def test_shown_when(self):
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][0].update(shown_when='scene=true')),
                     'names no field before this one')
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][1].update(shown_when='speed=3')),
                     'integer field')
        self.refused(self.variant(lambda p: p['sections'][0]['fields'][1].update(shown_when='al=gone')),
                     'one of that field')
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][1].update(shown_when='scene=yes')),
                     'true or false')
        self.refused(self.variant(lambda p: p['sections'][1]['fields'][1].update(shown_when='scene')), '<field>=<option>')

    def test_text_map(self):
        self.refused(self.variant(lambda p: p['text']['fr'].update(nope='x')), 'text.fr.nope: no such text')
        self.refused(self.variant(lambda p: p['text'].update(en={'al': 'x'})), 'English is the page')
        self.refused(self.variant(lambda p: p['text'].update({'Fr!': {'al': 'x'}})), 'not a language code')
        self.refused(self.variant(lambda p: p['text']['fr'].update(al='é' * 97)), '192 bytes at most')
        self.page(self.variant(lambda p: p['text']['fr'].update({'al.desc': 'é' * 400})))  # 800 bytes: fits
        self.refused(self.variant(lambda p: p['text']['fr'].update({'al.desc': 'é' * 401})), '800 bytes at most')
        self.refused(self.variant(lambda p: p['text']['fr'].update(al=3)), 'not a string')
        self.refused(self.variant(lambda p: p['text']['fr'].update({'title.desc': 'x'})), 'no such text')

    def test_aliases_and_needs(self):
        # the catalog's two field keys (docs/mod-settings.md), and their x- forms for older builds
        def edit(p):
            f = p['sections'][1]['fields']
            f[0].update(aliases=['pace', 'tempo'], needs='tailwind>=2.0')
            f[1].update({'x-aliases': ['bonus'], 'x-needs': 'pose-kit 1.x'})
            p['text']['fr']['speed.aliases'] = ['rythme', 'célérité']
        texts = [l[5:] for l in self.page(self.variant(edit), 'en:speed.aliases', 'en:speed.needs', 'en:extra.aliases',
                                          'en:extra.needs', 'fr:speed.aliases').splitlines() if l.startswith('text ')]
        self.assertEqual(texts, ['pace tempo', 'tailwind>=2.0', 'bonus', 'pose-kit 1.x', 'rythme célérité'])
        bad = lambda **kw: self.variant(lambda p: p['sections'][1]['fields'][0].update(**kw))
        self.refused(bad(aliases='fov'), 'not a list of at most 8 words')
        self.refused(bad(aliases=['w'] * 9), 'not a list of at most 8 words')
        self.refused(bad(aliases=['x' * 33]), '32 bytes at most')
        self.refused(bad(needs='Tailwind'), 'not a mod id')
        self.refused(self.variant(lambda p: p['text']['fr'].update({'nope.aliases': ['x']})), 'no such text')
        # a malformed x- key is an older page's free note: ignored, never a refusal
        out = self.page(self.variant(lambda p: p['sections'][1]['fields'][0].update(
            {'x-aliases': 'not a list', 'x-needs': 7})), 'en:speed.aliases', 'en:speed.needs')
        self.assertIn('page 1', out)
        self.assertEqual([l for l in out.splitlines() if l.startswith('text ')], ['text -', 'text -'])

    def test_an_option_named_aliases_keeps_its_translation(self):
        # "<field>.aliases" is that option's label then, as it was before fields had search words
        def edit(p, **more):
            f = p['sections'][1]['fields'][0]
            for k in ('min', 'max'):
                f.pop(k, None)
            f.update(type='enum', default='aliases', options=[{'id': 'aliases', 'label': 'Other names'}, {'id': 'none', 'label': 'None'}], **more)
            p['text'] = {'fr': {'speed.aliases': 'Autres noms', 'speed.aliases.desc': 'Tous'}}
        texts = lambda **more: [l[5:] for l in self.page(self.variant(lambda p: edit(p, **more)), 'fr:speed.aliases', 'fr:speed.aliases.desc',
                                                         'en:speed.aliases').splitlines() if l.startswith(('text ', 'page 0'))]
        self.assertEqual(texts(), ['Autres noms', 'Tous', '-'])
        self.assertEqual(texts(**{'x-aliases': ['pace']}), ['Autres noms', 'Tous', '-'])   # no place for its words: not kept

    def test_json_errors(self):
        self.refused(None, 'not JSON', raw='{"settings": {"version": 2,}}')
        self.refused(None, 'lone surrogate', raw='{"settings": "\\ud800"}')
        self.refused(None, 'control character', raw='{"settings": 1, "a": "x\ty"}')
        self.refused(None, '"settings" twice', raw='{"settings": 1, "settings": 2}')
        self.refused(None, 'text after the end', raw='{"settings": 1} {}')
        self.assertIn('page 0', self.page(None, raw='{"a": "x\ty"} {}'))   # no page, so nothing to refuse
        self.refused(None, 'not an object', raw='{"settings": [1]}')
        # escapes decode: a label written as \u escapes reads as its UTF-8 text
        out = self.page(None, raw='{"settings": {"version": 2, "id": "p", "title": "\\u0422\\ud83d\\ude00", '
                                   '"fields": [{"id": "on", "type": "bool", "default": true, "label": "\\"On\\""}]}}')
        self.assertIn('title Т😀 sections', out)
        self.assertIn('field on "On" 1', out)

    # ---- data mods' pages
    def mod(self, folder, settings):
        d = self.dir / 'mods' / folder
        d.mkdir(parents=True, exist_ok=True)
        (d / 'mod.json').write_text(json.dumps({'id': folder, 'settings': settings}, ensure_ascii=False),
                                    encoding='utf-8')

    def pages(self, *cmds):
        (self.dir / 'mods').mkdir(exist_ok=True)
        return self.run_check('pages', self.dir / 'mods', self.dir / 'mod-settings', *cmds).splitlines()

    def test_data_page_values_and_saving(self):
        self.mod('ending', PAGE)
        out = self.pages('get:ending', 'set:ending:al:1', 'set:ending:speed:9', 'set:ending:speed:5', 'get:ending',
                         'value:ending:al', 'value:ending:speed', 'value:ending:nope', 'declared:ending',
                         'text:ending:fr:al', 'text:ending:en:al.desc', 'text:ending:fr:nope')
        self.assertEqual(out, ['get 1 al=0 scene=1 speed=3 extra=0', 'set 1', 'set 0', 'set 1',
                               'get 1 al=1 scene=1 speed=5 extra=0', 'value 1 3 1 absent', 'value 1 2 5 -',
                               'value 0 0 0 -', 'declared 1', 'text Al (é)', 'text Whether Al joins.', 'text -'])
        ini = (self.dir / 'mod-settings' / 'ending.ini').read_text()
        self.assertEqual(ini, 'version=1\nal=e:absent\nscene=b:1\nspeed=i:5\nextra=b:0\n')
        # the next start reads them back
        self.assertEqual(self.pages('get:ending'), ['get 1 al=1 scene=1 speed=5 extra=0'])

    def test_a_moving_slider_saves_once(self):
        # changes still moving are kept, not written; a finished change writes them; one left unfinished is written by
        # the Mods tab's next look a second later
        self.mod('ending', PAGE)
        out = self.pages('set:ending:speed:4:0', 'set:ending:speed:2:0', 'ini:ending', 'value:ending:speed',
                         'set:ending:speed:2:1', 'ini:ending', 'set:ending:speed:5:0', 'get:ending', 'ini:ending',
                         'wait', 'get:ending', 'ini:ending')
        self.assertEqual(out, ['set 1', 'set 1', 'ini -', 'value 1 2 2 -',
                               'set 1', 'ini version=1|al=e:meets|scene=b:1|speed=i:2|extra=b:0|',
                               'set 1', 'get 1 al=0 scene=1 speed=5 extra=0',
                               'ini version=1|al=e:meets|scene=b:1|speed=i:2|extra=b:0|',
                               'get 1 al=0 scene=1 speed=5 extra=0',
                               'ini version=1|al=e:meets|scene=b:1|speed=i:5|extra=b:0|'])

    def test_next_start_keeps_the_start_value(self):
        self.mod('ending', PAGE)
        out = self.pages('value:ending:scene', 'set:ending:scene:0', 'value:ending:scene', 'get:ending')
        self.assertEqual(out, ['value 1 1 1 -', 'set 1', 'value 1 1 1 -', 'get 1 al=0 scene=0 speed=3 extra=0'])
        self.assertEqual(self.pages('value:ending:scene'), ['value 1 1 0 -'])   # the next start

    def test_mod_json_read_again(self):
        self.mod('ending', PAGE)
        edited = self.variant(lambda p: p['sections'][1]['fields'][0].update(max=9, default=8))
        edited['sections'][0]['fields'][0]['options'].append({'id': 'later', 'label': 'Later'})
        (self.dir / 'mods' / 'ending' / 'mod.json.next').write_text(
            json.dumps({'id': 'ending', 'settings': edited}, ensure_ascii=False), encoding='utf-8')
        # read again a second after the last look: values stay (speed's 3 still fits), the next-start field keeps its
        # start value, and the new option is there
        out = self.pages('get:ending', 'set:ending:scene:0', 'swap:ending', 'get:ending', 'wait', 'get:ending',
                         'value:ending:scene', 'set:ending:al:2', 'value:ending:al')
        self.assertEqual(out, ['get 1 al=0 scene=1 speed=3 extra=0', 'set 1', 'swap 1',
                               'get 1 al=0 scene=0 speed=3 extra=0', 'get 1 al=0 scene=0 speed=3 extra=0',
                               'value 1 1 1 -', 'set 1', 'value 1 3 2 later'])
        # a page that breaks a rule after an edit: refused from then on, its values file kept
        (self.dir / 'mods' / 'ending' / 'mod.json.next').write_text('{"settings": {"version": 9}}', encoding='utf-8')
        out = self.pages('get:ending', 'swap:ending', 'wait', 'get:ending')
        self.assertEqual(out[:2], ['get 1 al=2 scene=0 speed=3 extra=0', 'swap 1'])
        self.assertIn('page version 9 needs a newer build', out[-1])
        self.assertTrue(out[-1].startswith('get -1'))
        self.assertIn('al=e:later', (self.dir / 'mod-settings' / 'ending.ini').read_text())

    def test_the_pages_we_ship(self):
        """Each folder of tools/data/builtin-mods: this build reads its page, with every field, option and translation in it."""
        read = 0
        for f in sorted((ROOT / 'tools/data/builtin-mods').glob('*/mod.json')):
            page = json.loads(f.read_text(encoding='utf-8')).get('settings')
            with self.subTest(f.parent.name):
                texts = [(lang, key, v) for lang, t in (page or {}).get('text', {}).items() for key, v in t.items()]
                out = self.run_check('page', f, *[f'{lang}:{key}' for lang, key, _ in texts]).splitlines()
                self.assertEqual(out[0], f'page {int(page is not None)}')
                if page is None:
                    continue
                read += 1
                fields = page.get('fields', []) + [x for s in page.get('sections', []) for x in s['fields']]
                got = {line.split()[1]: line.split(' options', 1)[1].split() for line in out if line.startswith('field ')}
                self.assertEqual(got, {x['id']: [o['id'] for o in x.get('options', [])] for x in fields})
                self.assertEqual([line for line in out if line.startswith('text ')], [f'text {v}' for *_, v in texts])
        self.assertGreater(read, 0)

    def test_refused_and_missing_pages(self):
        self.mod('broken', self.variant(lambda p: p.update(colour='red')))
        out = self.pages('get:broken', 'declared:broken', 'value:broken:al', 'get:none', 'declared:none',
                         'get:..', 'get:Bad')
        self.assertTrue(out[0].startswith('log mods: broken/mod.json: settings page refused: settings: unknown key'))
        self.assertTrue(out[1].startswith('get -1 settings: unknown key "colour"'), out[1])
        self.assertEqual(out[2:], ['declared 1', 'value 0 0 0 -', 'get 0', 'declared 0', 'get 0', 'get 0'])

    def test_mod_json_without_a_page_is_never_refused(self):
        # what the mod list reads (a BOM) or leaves to its own reader (JSON this one can't follow, over 1 MB) only
        # refuses a page the file has
        def raw(folder, data):
            d = self.dir / 'mods' / folder
            d.mkdir(parents=True, exist_ok=True)
            (d / 'mod.json').write_bytes(data)
        page = json.dumps({'id': 'bom', 'settings': PAGE}, ensure_ascii=False).encode()
        raw('plain', b'\xef\xbb\xbf{"id": "plain"}')
        raw('bom', b'\xef\xbb\xbf' + page)
        raw('odd', b'{"id": "odd", "parts": [1, 2,')
        raw('oddpage', b'{"id": "oddpage", "parts": [1, 2,, "settings": {}}')
        raw('big', b'{"id": "big", "x": "' + b'a' * (1024 * 1024) + b'"}')
        out = self.pages('get:plain', 'declared:plain', 'get:bom', 'get:odd', 'declared:odd', 'get:big')
        self.assertEqual(out, ['get 0', 'declared 0', 'get 1 al=0 scene=1 speed=3 extra=0', 'get 0', 'declared 0',
                               'get 0'])
        out = self.pages('get:oddpage')
        self.assertTrue(out[-1].startswith('get -1'), out)

    def test_many_pages(self):
        # as many as game-file mods can be on: the last one's stored choice is read, not its default
        names = [f'm{i:03}' for i in range(256)]
        for name in names:
            self.mod(name, PAGE)
        for n in (65, 256):
            last = names[n - 1]
            out = self.pages(*[f'get:{x}' for x in names[:n]], f'value:{last}:speed', f'set:{last}:speed:5',
                             f'value:{last}:speed', f'value:{names[0]}:speed')
            self.assertEqual([x for x in out[:n] if not x.startswith('get 1 ')], [])
            self.assertEqual([x.split()[1:4:2] for x in out[n:n + 1] + out[n + 2:]], [['1', '3'], ['1', '5'], ['1', '3']])
            # the next start, the last mod asked first and then after all the others
            self.assertEqual(self.pages(f'value:{last}:speed')[0].split()[3], '5')
            self.assertEqual(self.pages(*[f'get:{x}' for x in names[:n]], f'value:{last}:speed')[-1].split()[3], '5')

    def test_mods_past_the_limit_are_logged(self):
        # 1024 mods looked at (no folder, so no page), then one with a page
        self.mod('late', PAGE)
        many = ['many:1024']
        out = self.pages(*many, 'value:late:speed', 'value:late:speed')
        self.assertEqual([x.split()[:2] for x in out if x.startswith('value')], [['value', '0']] * 2)
        self.assertEqual(len([x for x in out if 'more than 1024 mods' in x]), 1, out)
        self.assertEqual(self.pages('many:1023', 'value:late:speed')[-1].split()[1], '1')

    def test_a_removed_setting_that_comes_back(self):
        # version 2 of the mod has no "speed"; a change made there keeps its value for version 3, which has it again
        self.mod('ending', PAGE)
        self.pages('set:ending:speed:5', 'set:ending:al:1')
        ini = self.dir / 'mod-settings' / 'ending.ini'
        self.mod('ending', self.variant(lambda p: p['sections'][1]['fields'].pop(0)))
        self.assertEqual(self.pages('get:ending', 'set:ending:extra:1', 'set:ending:scene:0'),
                         ['get 1 al=1 scene=1 extra=0', 'set 1', 'set 1'])
        self.assertEqual(ini.read_text(), 'version=1\nal=e:absent\nscene=b:0\nextra=b:1\nspeed=i:5\n')
        self.mod('ending', PAGE)
        self.assertEqual(self.pages('get:ending', 'set:ending:extra:0'), ['get 1 al=1 scene=0 speed=5 extra=1', 'set 1'])
        self.assertEqual(ini.read_text(), 'version=1\nal=e:absent\nscene=b:0\nspeed=i:5\nextra=b:0\n')
        self.assertFalse((self.dir / 'mod-settings' / 'ending.ini.bak').exists())

    def test_stored_values_checked(self):
        self.mod('ending', PAGE)
        (self.dir / 'mod-settings').mkdir()
        ini, copy = self.dir / 'mod-settings' / 'ending.ini', self.dir / 'mod-settings' / 'ending.ini.bak'
        # one value the page no longer allows, beside good ones and one of another version of the mod
        old = 'version=1\nspeed=i:99\nscene=b:0\nal=e:absent\nolder=i:4\n'
        ini.write_text(old, newline='\n')
        out = self.pages('other', 'get:ending', 'set:ending:extra:1', 'ini:ending')
        # the log's line is English whatever language the page's note is in
        self.assertIn('log mods: ending: Stored values that no longer fit: 1', out[0])
        self.assertEqual(out[1:], ['get 1 al=1 scene=0 speed=3 extra=0', 'set 1',
                                   'ini version=1|al=e:absent|scene=b:0|speed=i:3|extra=b:1|older=i:4|'])
        self.assertEqual(copy.read_text(), old)
        ini.write_text('version=1\nspeed=i:99\n')
        self.pages('get:ending', 'set:ending:extra:1')
        self.assertEqual(copy.read_text(), old)   # and the second loss has a copy of its own
        self.assertEqual(copy.with_name('ending.ini.bak2').read_text(), 'version=1\nspeed=i:99\n')
        (self.dir / 'mod-settings' / 'ending.ini').write_text('version=1\nal=e:absent\nremoved=b:1\n')
        self.assertEqual(self.pages('get:ending'), ['get 1 al=1 scene=1 speed=3 extra=0'])


if __name__ == '__main__':
    unittest.main()
