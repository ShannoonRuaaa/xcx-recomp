"""The C that recomp/saves_ask.py emits where the title's row of choices and the Load screen read a press. No game files."""
import re
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'recomp'))

import saves_ask  # noqa: E402

BASE = 0x7000000000


class Sites(unittest.TestCase):
    def test_each_site_hands_its_register_back_in_a_plain_assignment(self):
        mod = SimpleNamespace(base=BASE)
        for offset, reg in ((saves_ask.TITLE_MOVE, 20), (saves_ask.TITLE_PAD, 0), (saves_ask.TITLE_CHOICE, 20), (saves_ask.LOAD_PAD, 20)):
            code = saves_ask.site(mod, BASE + offset)
            self.assertRegex(code, rf'^c->x\[{reg}\] = rt_saves_ask_\w+\(.*\(uint32_t\)c->x\[{reg}\]\);$')
            self.assertIn(offset, saves_ask.WORDS)
            name = re.search(r'rt_\w+', code).group()
            self.assertIn(name + '(', (ROOT / 'runtime/saves_need.h').read_text(encoding='utf-8'))
        self.assertEqual(saves_ask.site(mod, BASE + saves_ask.LOAD_PAD + 4), '')


if __name__ == '__main__':
    unittest.main()
