"""The rules of a mod's files (tools/data/mod-check/mod-rules.json): the game's table is written from them and current,
their numbers and names are those of the code that reads a mod, and a rules file with a mistake is refused.

    python tests/mod_rules_table_test.py -v
"""
import copy
import json
import re
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RT = ROOT / 'runtime'
sys.path.insert(0, str(ROOT / 'tools'))
import gen_mod_rules   # noqa: E402

RULES = gen_mod_rules.read()
TYPES = RULES['types']


def code(name):
    return (RT / name).read_text(encoding='utf-8')


def number(file, name):
    """A #define or enum constant that is a plain number, a product or a shift."""
    m = re.search(rf'(?:#define {name}|\b{name} =) *(\(?[0-9][0-9u *<()]*)', code(file))
    if not m:
        raise AssertionError(f'{file}: no {name}')
    text = m[1].replace('u', '').strip()
    return eval(text if text.count('(') == text.count(')') else text.rstrip(')'), {'__builtins__': {}})   # digits, * and << only


class RulesTableTest(unittest.TestCase):
    def test_the_games_table_is_current(self):
        r = subprocess.run([sys.executable, str(ROOT / 'tools/gen_mod_rules.py'), '--check'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_every_type_is_used(self):
        """By another type, by the walk itself, or as one of the files."""
        used = {f['type'] for f in RULES['files'].values()} | {r for t in TYPES.values() for r in gen_mod_rules.refs(t)}
        walk = code('mod_notes.c')
        self.assertEqual([t for t in TYPES if t not in used and not re.search(rf'\b{gen_mod_rules.c_name(t)}\b', walk)], [])

    def test_file_limits(self):
        json_, ini = RULES['files']['mod.json'], RULES['files']['mod.ini']
        for got, name in ((json_['bytes'], 'JSON_BYTES'), (json_['bytes-with-script'], 'SCRIPT_JSON_BYTES'), (json_['levels'], 'JSON_LEVELS'),
                          (ini['bytes'], 'INI_BYTES'), (RULES['script']['bytes'], 'SCRIPT_BYTES')):
            with self.subTest(name):
                self.assertEqual(got, number('mod_limits.h', 'MOD_LIMIT_' + name))
        # the readers that keep a number of their own
        self.assertEqual(json_['bytes'], number('mod_page.c', 'JSON_MAX'))
        self.assertIn('MOD_LIMIT_JSON_BYTES', code('mod_rules.c'))   # and the one that takes the shared one
        self.assertEqual(json_['levels'], number('mod_page.c', 'JSON_DEPTH'))
        self.assertEqual(RULES['script']['bytes'], number('mod_internal.h', 'MOD_SOURCE_LIMIT'))
        package = code('mod_package.c')
        self.assertIn(f'"mod.json",{json_["bytes-with-script"]},', package)
        self.assertIn(f'"mod.ini",{ini["bytes"]},', package)

    def test_the_readers_numbers(self):
        """"max" of a type: a constant, less 1 where that counts the 0 after a text."""
        for type_, file, name, less in (
                ('t64', 'mod_catalog.h', 'CAT_AUTHOR', 1), ('t96', 'mod_catalog.h', 'CAT_NAME', 1), ('t160', 'mod_catalog.h', 'CAT_LINE', 1),
                ('points', 'mod_catalog.h', 'CAT_POINTS', 0), ('tags', 'mod_catalog.h', 'CAT_TAGS', 0), ('gallery', 'mod_catalog.h', 'CAT_SHOTS', 0),
                ('deps', 'mod_catalog.h', 'CAT_NEEDS', 0), ('mod-id', 'mod_limits.h', 'MOD_LIMIT_ID', 0),
                ('name', 'mod_ids.h', 'MOD_ID_NAME', 1), ('neighbor', 'mod_ids.h', 'MOD_ID_SPOT', 1), ('refs', 'mod_ids.h', 'MOD_ID_REFS', 0),
                ('features', 'mod_ids.h', 'MOD_MANIFEST_FEATURES', 0), ('variants', 'mod_ids.h', 'MOD_MANIFEST_VARIANTS', 0),
                ('regions', 'mod_ids.h', 'MOD_MANIFEST_REGIONS', 0), ('game-versions', 'mod_ids.h', 'MOD_MANIFEST_VERSIONS', 0),
                ('p400', 'mod_page.h', 'MOD_PAGE_DESC', 1), ('page-langs', 'mod_page.h', 'MOD_PAGE_LANGS', 0),
                ('fields', 'mod_settings.h', 'MOD_FIELD_MAX', 0), ('sections', 'mod_settings.h', 'MOD_SECTION_MAX', 0),
                ('page-options', 'mod_settings.h', 'MOD_ENUM_MAX', 0),
                ('l-rules', 'mod_rules.h', 'MOD_RULES_MAX', 0), ('l-lines', 'mod_rules.h', 'MOD_RULE_CONDS', 0),
                ('l-actions', 'mod_rules.h', 'MOD_RULE_ACTS', 0), ('l-values', 'mod_rules.h', 'MOD_RULES_VALUES', 0),
                ('l-tables', 'mod_rules.h', 'MOD_RULES_TABLES', 0), ('l-table', 'mod_rules.h', 'MOD_RULES_TABLE_ROWS', 0),
                ('l-texts', 'mod_rules.h', 'MOD_RULES_TEXTS', 0),
                ('l-records', 'mod_feats.h', 'MOD_FEATS_PER_MOD', 0), ('l-feat-id', 'mod_feats.h', 'MOD_FEAT_ID_MAX', 0),
                ('l-feat-name', 'mod_feats.h', 'MOD_FEAT_NAME_MAX', 0), ('l-feat-desc', 'mod_feats.h', 'MOD_FEAT_DESC_MAX', 0),
                ('l-feat-name-langs', 'mod_feats.h', 'MOD_FEAT_LANGS', 0),
                ('was-names', 'mod_was.h', 'MOD_WAS_NAMES', 0), ('was-values', 'mod_was.h', 'MOD_WAS_VALUES', 0)):
            with self.subTest(type_):
                self.assertEqual(TYPES[type_]['max'], number(file, name) - less)

    def test_names_are_the_games(self):
        words = RULES['words']
        self.assertEqual(words['events'], re.findall(r'\[MOD_EV_\w+\] = "([a-z.]+)"', code('mod_events.c')))
        verbs = re.search(r'an action starts with ([a-z, -]+) or ([a-z-]+)"', code('mod_rules.c'))
        self.assertEqual(words['actions'], verbs[1].split(', ') + [verbs[2]])
        self.assertEqual(words['categories'][:-2], re.findall(r'"([a-z-]+)"', re.search(r'\{\s*("other",.*?)\}', code('mod_catalog_category.c'), re.S)[1])
                         [:len(words['categories']) - 2])
        asked = re.search(r'\bquestions\[.*?\] = \{(.*?)\n\};', (RT / 'mod_rules.c').read_text(encoding='utf-8'), re.S)[1]
        asked = re.findall(r'\] = \{"([a-z-]+)"', asked)
        self.assertEqual(TYPES['l-answers']['max'], len(asked))

    def test_the_check_knows_the_capabilities_of_a_start(self):
        """--check-mod (mod_check.c) registers what boot.c does, and so does --check-mods; one missing there makes it call a good mod broken."""
        call = re.compile(r'\bmod_capability_set\((?:"([a-z0-9._-]+)"|(\w+)),')
        features = dict(re.findall(r'#define (AVATAR_\w+_FEATURE) "([a-z-]+)"', code('avatar_hair.h') + code('avatar_beard.h')))
        names = {f: {n or features[c] for n, c in call.findall(code(f))} for f in ('boot.c', 'mod_whole.c', 'mod_check.c')}
        self.assertEqual(names['mod_check.c'], names['boot.c'])
        self.assertEqual(names['mod_whole.c'], names['boot.c'])
        for f in names:
            self.assertIn('mod_capabilities_builtin();', code(f), f)
            self.assertRegex(code(f), r'\bmod_rules_capabilities\(')
        # no other file registers any; mod_state.c has the build's own, mod_rules.c one for each question
        self.assertEqual({p.name for p in RT.glob('*.c') if re.search(r'^\s+mod_capability_set\(', p.read_text(encoding='utf-8'), re.M)},
                         {*names, 'mod_state.c', 'mod_rules.c'})
        questions = re.search(r'\bquestions\[.*?\] = \{(.*?)\n\};', code('mod_rules.c'), re.S)[1]
        every = names['boot.c'] | {n for n, _ in call.findall(code('mod_state.c')) if n} | {
            f'{kind}-{q}' for q in re.findall(r'\] = \{"([a-z-]+)"', questions) for kind in ('answer', 'ask')}
        good = json.loads((ROOT / 'tools/data/mod-check/cases/good-requires/mod/mod.json').read_text(encoding='utf-8'))
        self.assertEqual(set(good['requires']), every)

    def test_a_mistake_is_refused(self):
        def bad(change):
            rules = copy.deepcopy(RULES)
            change(rules)
            with self.assertRaises(gen_mod_rules.Wrong):
                gen_mod_rules.table(rules)
        for change in (lambda r: r.update(format=2),
                       lambda r: r['types']['card'].update(kind='thing'),
                       lambda r: r['types']['card'].update(wrong='gone'),
                       lambda r: r['types']['card'].update(wrng='value'),
                       lambda r: r['types']['card'].pop('keys'),
                       lambda r: r['types']['card']['keys']['hue'].update(takes='hues'),
                       lambda r: r['types']['card']['keys']['hue'].update(needed=True),
                       lambda r: r['types']['card']['keys'].update(card={'takes': 'card'}),   # itself
                       lambda r: r['types']['hue'].update(max=2**40),
                       lambda r: r['types']['hue'].update(max='359'),
                       lambda r: r['types']['scope'].update(words=['all', 'a|b']),
                       lambda r: r['types']['l-event'].update(words='happenings'),
                       lambda r: r['types'].update({'Bad "name"': {'kind': 'any'}}),
                       lambda r: r['words']['categories'].append('battle')):
            bad(change)
        with self.assertRaises(gen_mod_rules.Wrong):
            gen_mod_rules.no_twins([('a', 1), ('a', 2)])


if __name__ == '__main__':
    unittest.main()
