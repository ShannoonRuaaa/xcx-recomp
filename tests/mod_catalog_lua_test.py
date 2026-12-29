"""A Lua mod's settings on its mod catalog page: runtime/mod_catalog_lua.h's states, its texts in every
language, and that the page's Settings tab (runtime/ui/catalog_settings.cpp) sends the player's input to the mod.

    python tests/mod_catalog_lua_test.py -v      (the state check needs clang: MSYS2 UCRT64, or XCX_CLANG=<path>)

Builds tests/mod_catalog_lua_check.c, which includes runtime/mod_catalog_lua.c.
"""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from menu_text_test import tables
from mod_catalog_test import ROOT, clang


class ModCatalogLuaTextTest(unittest.TestCase):
    def test_every_language_has_the_texts(self):
        texts = {name: {k: v for k, v in entries.items() if k.startswith('UI_CAT_LUA_')}
                 for name, entries in tables().items() if name in ('text_en', 'text_zh_hans')}
        english = texts['text_en']
        self.assertEqual(len(english), 9)
        for name in ('text_zh_hans',):
            self.assertEqual(sorted(texts[name]), sorted(english), name)
            for key, value in english.items():
                self.assertTrue(texts[name][key], f'{name} {key}')
                self.assertEqual(re.findall(rb'%.', texts[name][key]), re.findall(rb'%.', value), f'{name} {key}')

    def test_a_stopped_script_says_where_its_reason_is(self):
        """The Settings tab has no line with the reason: the right pane's Compatibility has it."""
        for name in ('text_en', 'text_zh_hans'):
            t = tables()[name]
            for key in ('UI_CAT_LUA_STOPPED', 'UI_CAT_LUA_BLOCKED'):
                self.assertIn(t['UI_CAT_PAGE_COMPAT'], t[key], f'{name} {key}')


class ModCatalogLuaSourceTest(unittest.TestCase):
    def test_the_mods_tab_has_no_lua_section(self):
        """F1 > Mods leads to the catalog; a script's settings are on its mod's page alone."""
        src = (ROOT / 'runtime/ui/mods_page.cpp').read_text(encoding='utf-8')
        for gone in ('UI_MODS_LUA)', 'UI_MODS_NO_LUA', 'rt_mods_ui_submit', 'rt_mods_ui_intent', 'mod_ui_interaction(1)'):
            self.assertNotIn(gone, src, gone)

    def test_the_settings_tab_takes_lua_input(self):
        src = (ROOT / 'runtime/ui/catalog_settings.cpp').read_text(encoding='utf-8')
        for needed in ('mod_ui_interaction(1)', 'rt_mods_ui_submit', 'rt_mods_ui_intent', 'UI_CAT_LUA_RETRY', 'UI_CAT_LUA_ACTIONS_NOTE',
                       'cat_lua_state'):
            self.assertIn(needed, src, needed)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogLuaStateTest(unittest.TestCase):
    def test_states(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'mod_catalog_lua_check.exe'
            subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', str(ROOT / 'tests/mod_catalog_lua_check.c'),
                            '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
