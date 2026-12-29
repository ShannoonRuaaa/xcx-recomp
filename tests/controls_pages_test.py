"""The rows on the Controls tab's pages are known to ctl_page_of (runtime/ui/menu.cpp), which opens the page a row is on
when the cursor is sent to it (What's new's Try it, a test plan). A row left out of its list opens the wrong page and
says nothing, so this reads the pages' code and checks each row's key. No game files, no compiler.

    python tests/controls_pages_test.py
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ['runtime/ui/menu.cpp', 'runtime/ui/binds_page.cpp']
PAGES = {'CTL_HOME': 'ctl_home', 'CTL_PAD': 'ctl_pad_page', 'CTL_KEYS': 'ctl_keys_page'}
# option_rows.h's rows whose first argument is the row's key; the binding rows have a rule of their own
ROWS = {'opt_toggle', 'opt_choice', 'opt_choice_list', 'opt_slider', 'opt_button', 'opt_button_text', 'opt_row_text',
        'opt_choice_text', 'opt_number_text', 'opt_moved'}
# a row's key: the first argument of one of them, or of the helper that passes it on (dead_row)
ROW = re.compile(r'\b(?:%s|dead_row)\(\s*([^,]+?)\s*,' % '|'.join(sorted(ROWS)))


def functions(text):
    """The functions defined at the start of a line: name -> body, comments left out."""
    text = re.sub(r'//[^\n]*', '', text)
    out = {}
    for m in re.finditer(r'^[a-zA-Z][^\n;={}()]*?\b(\w+)\([^;{}]*\)\s*\{([^\n]*\}$|.*?\n\})', text, re.M | re.S):
        out[m.group(1)] = m.group(2)
    return out


class ControlsPages(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.funcs = {}
        for p in SOURCES:
            cls.funcs.update(functions((ROOT / p).read_text(encoding='utf-8')))

    def rows_of(self, name, page, seen):
        """The keys of the rows that name draws on page, through the functions it calls."""
        if name in seen or name not in self.funcs:
            return []
        seen.add(name)
        body = self.funcs[name]
        if name == 'reset_row':   # one function for both pages, a line each
            body = re.sub(r'\belse hit = .*' if page == 'CTL_PAD' else r'\bif \(pad\) hit = .*', '', body)
        if page == 'CTL_PAD':   # a row of the shared binds_rows for the keyboard page only
            body = re.sub(r'\bif \(!pad\) \w+\(.*', '', body)
        keys = ROW.findall(body)
        for call in re.findall(r'\b([a-z]\w+)\(', body):
            if re.search(r'_rows?$', call) and not call.startswith('opt_'):
                self.assertIn(call, self.funcs, f'{name} calls {call}, which is in none of SOURCES: add its file')
            if call not in ('ctl_open', 'ctl_back', 'dead_row'):
                keys += self.rows_of(call, page, seen)
        return keys

    def test_rows_have_their_page(self):
        known = re.findall(r'\{"([^"]+)", (CTL_\w+)\}', self.funcs['ctl_page_of'])
        self.assertTrue(known)
        for page, name in PAGES.items():
            keys = self.rows_of(name, page, set())
            # a page this can't read any more must not pass as one without rows
            self.assertGreater(len(keys), 1, f'{name}: no rows found; update this test')
            for key in keys:
                self.assertRegex(key, r'^"[^"]+"$', f'{name}: a row whose key is not written out: {key}')
                got = next((pg for prefix, pg in known if key.strip('"').startswith(prefix)), 'no page')
                self.assertEqual(got, page, f'{name} draws {key}: add it to ctl_page_of')

    def test_binding_rows_have_their_page(self):
        # cell 2 is the controller's button, 0 and 1 are keys (opt_bind_row)
        self.assertRegex(self.funcs['ctl_page_of'],
                         r'!strncmp\(key, "BIND_", 5\)\) return strstr\(key, "#2"\) \? CTL_PAD : CTL_KEYS;')

    def test_the_tab_draws_only_these_pages(self):
        body = self.funcs['tab_controls']
        cases = dict(re.findall(r'\b(?:case (CTL_\w+)|default): (ctl_\w+)\(', body))
        self.assertEqual(cases, {**{p: f for p, f in PAGES.items() if p != 'CTL_HOME'}, '': PAGES['CTL_HOME']})
        self.assertEqual(ROW.findall(body), [], 'tab_controls draws a row outside its pages')

    def test_every_kind_of_row_is_known_here(self):
        header = (ROOT / 'runtime/ui/option_rows.h').read_text(encoding='utf-8')
        kinds = set(re.findall(r'^(?:bool|int) (opt_\w+)\(const char \*(?:key|id)\b', header, re.M))
        self.assertEqual(kinds - {'opt_row_arrow'}, ROWS | {'opt_bind_row'})   # opt_row_arrow only asks about one


if __name__ == '__main__':
    unittest.main()
