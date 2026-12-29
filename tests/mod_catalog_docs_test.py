"""A mod's own documents on its catalog page (docs/mod-page.md): README.md and CHANGELOG.md
read as safe Markdown (runtime/mod_catalog_docs.c).

    python tests/mod_catalog_docs_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import random
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOLD, ITALIC, CODE, LINK = 1, 2, 4, 8


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class DocsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='docs_'))
        cls.exe = cls.tmp / ('docs_check.exe' if os.name == 'nt' else 'docs_check')
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', '-DCAT_MD_COUNT_STEPS', f'-I{rt}', '-o', str(cls.exe),
                        str(ROOT / 'tests/mod_catalog_docs_check.c'), str(rt / 'mod_catalog_docs.c'),
                        str(rt / 'mod_catalog_paths.c'), str(rt / 'mod_catalog_text.c')], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def run_check(self, *args):
        return subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding='utf-8',
                              check=True).stdout.splitlines()

    def md(self, text):
        f = self.tmp / 'doc.md'
        f.write_bytes(text.encode('utf-8') if isinstance(text, str) else text)
        lines = self.run_check('md', f)
        return lines[:-1], lines[-1]

    # ---- blocks
    def test_headings_paragraphs(self):
        blocks, tail = self.md('# Title\n\nFirst line\nsecond line.\n\n## How to ##\n### Small\n#### Smaller\n#nospace\n')
        self.assertEqual(blocks[0], 'h1 L0 | 0:0:Title')
        self.assertEqual(blocks[1], 'para L0 | 0:0:First line second line.')
        self.assertEqual(blocks[2], 'h2 L0 | 0:0:How to')
        self.assertEqual(blocks[3], 'h3 L0 | 0:0:Small')
        self.assertEqual(blocks[4], 'h3 L1 | 0:0:Smaller')   # level: the #s past ###
        self.assertEqual(blocks[5], 'para L0 | 0:0:#nospace')
        self.assertEqual(tail, 'pictures 0 dropped 0 cut 0')

    def test_a_text_of_opening_marks_is_read_once(self):
        """A file as large as the page reads that opens marks and closes none, or only at its end: each search for a closing
        mark once took it to the end of the line again, 20 seconds of a frozen menu. There are eight marks to look for."""
        size = 256 * 1024
        bad = {m: m * (size // len(m)) for m in ('[', '![', '`a', '**a ', '__a ', '*a **b ', '_a ', '[a](', '<a ', '<!-- ', '<!--\n',
                                                 '[*a _b __c **d `e <f ![g](', '> [', '| [ ', '- [a](\n')}
        bad.update({f'{m} closed at the end': m * (size // len(m) - 8) + end
                    for m, end in (('[', ']'), ('[a](', ')'), ('[ `a ', '`'), ('<!--\n', '-->'))})
        for name, text in bad.items():
            with self.subTest(name):
                f = self.tmp / 'steps.md'
                f.write_bytes(text.encode())
                _, steps, _, size_read = self.run_check('steps', f)[0].split()
                self.assertLessEqual(int(steps), 9 * int(size_read))

    def test_marks_found_before(self):
        """What a search found is kept for the next one, and only while it is still ahead."""
        blocks, _ = self.md('[a] [b](x) [c] [d](y) `e` *f* *g* **h** **i** <b>j</b> < k\n\n[l [m](z) \\[n](q) `[o](r)` ***p*** a*b*c [s\n')
        self.assertEqual(blocks, [
            f'para L0 | 0:0:[a]  ~ {LINK}:0:b ~ 0:0: [c]  ~ {LINK}:0:d ~ 0:0:  ~ {CODE}:0:e ~ 0:0:  ~ {ITALIC}:0:f ~ 0:0:  ~ '
            f'{ITALIC}:0:g ~ 0:0:  ~ {BOLD}:0:h ~ 0:0:  ~ {BOLD}:0:i ~ 0:0: j < k',
            f'para L0 | {LINK}:0:l [m ~ 0:0: [n](q)  ~ {CODE}:0:[o](r) ~ 0:0:  ~ {BOLD | ITALIC}:0:p ~ 0:0: a ~ {ITALIC}:0:b ~ 0:0:c [s'])

    def test_inline_styles(self):
        blocks, _ = self.md('Some **bold**, *italic*, _it_, `co*de*` and [a link](https://x.org) and snake_case_name.\n')
        self.assertEqual(blocks[0], f'para L0 | 0:0:Some  ~ {BOLD}:0:bold ~ 0:0:,  ~ {ITALIC}:0:italic ~ 0:0:,  ~ '
                                    f'{ITALIC}:0:it ~ 0:0:,  ~ {CODE}:0:co*de* ~ 0:0: and  ~ {LINK}:0:a link ~ '
                                    f'0:0: and snake_case_name.')

    def test_unclosed_marks_are_text(self):
        blocks, _ = self.md('2 * 3 = 6 and a lone ** here\n')
        self.assertEqual(blocks[0], 'para L0 | 0:0:2 * 3 = 6 and a lone ** here')

    def test_lists(self):
        blocks, _ = self.md('- one\n  goes on\n* two\n  - nested\n1. first\n12) twelfth\n')
        self.assertEqual(blocks, ['item L0 | 0:0:one goes on', 'item L0 | 0:0:two', 'item L1 | 0:0:nested',
                                  'numbered L0 n1 | 0:0:first', 'numbered L0 n12 | 0:0:twelfth'])

    def test_table(self):
        blocks, _ = self.md('| Arcs | You see |\n|---|:--:|\n| All | **every** arc |\n| Only | red \\| arcs |\n')
        self.assertEqual(blocks[0], 'head L0 c2 | 0:0:Arcs ~ 0:1:You see')
        self.assertEqual(blocks[1], f'row L0 c2 | 0:0:All ~ {BOLD}:1:every ~ 0:1: arc')
        self.assertEqual(blocks[2], 'row L0 c2 | 0:0:Only ~ 0:1:red | arcs')

    def test_table_without_separator(self):
        blocks, _ = self.md('| a | b |\n| c | d |\n')
        self.assertEqual(blocks, ['row L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c2 | 0:0:c ~ 0:1:d'])

    def test_quote_code_rule(self):
        blocks, _ = self.md('> **Tip:** in a boss fight\n> guard.\n\n```\nlet x = *1*;\n\tindented\n```\n---\n')
        self.assertEqual(blocks[0], f'quote L0 | {BOLD}:0:Tip: ~ 0:0: in a boss fight guard.')
        self.assertEqual(blocks[1], 'code L0 | 0:0:let x = *1*;')
        self.assertEqual(blocks[2], 'code L0 | 0:0:    indented')
        self.assertEqual(blocks[3], 'rule L0 |')

    def test_pictures_only_from_the_folder(self):
        blocks, tail = self.md('![Night storm](pictures/storm.jpg)\n\n![x](https://evil.org/a.png)\n'
                               '![x](../up.png)\n![x](pictures/Big.PNG)\n![x](a.webp)\n'
                               'Inline ![alt](pictures/i.png) stays text.\n')
        self.assertEqual(blocks[0], 'picture L0 ppictures/storm.jpg | 0:0:Night storm')
        self.assertEqual(blocks[1], f'para L0 | 0:0:Inline  ~ {ITALIC}:0:alt ~ 0:0: stays text.')
        self.assertEqual(tail, 'pictures 1 dropped 4 cut 0')

    def test_picture_limit(self):
        blocks, tail = self.md(''.join(f'![{i}](p/{i}.png)\n' for i in range(10)))
        self.assertEqual(len(blocks), 8)
        self.assertEqual(tail, 'pictures 8 dropped 2 cut 0')

    def test_a_smaller_sign_is_no_tag(self):
        blocks, _ = self.md('Costs <5 ms -> fine, a <3 b, x <b>y</b> <!-- z --> w\n')
        self.assertEqual(blocks, ['para L0 | 0:0:Costs <5 ms -> fine, a <3 b, x y w'])

    def test_bytes_that_are_no_text(self):
        """A file in another encoding, cut in the middle of a character, or with characters that hide or turn text."""
        whole = 'caf\u00e9 \u2014 \U0001f600'
        for name, data, says in (
                ('Latin-1', b'caf\xe9 bar', 'caf bar'), ('cut character', b'end \xe2\x80', 'end '), ('too long', b'a\xc0\xafb', 'ab'),
                ('surrogate', b'a\xed\xa0\x80b', 'ab'), ('past the last', b'a\xf5\x80\x80\x80b', 'ab'), ('zero byte', b'a\x00b', 'ab'),
                ('escape', b'a\x1b[31mb', 'a[31mb'), ('direction', 'a\u202egpj.exe\u2066b'.encode(), 'agpj.exeb'),
                ('good', whole.encode(), whole)):
            with self.subTest(name):
                self.assertEqual(self.md(data + b'\n')[0], [f'para L0 | 0:0:{says}'])
        self.assertEqual(self.md(b'**\xff\xfe** a\n')[0], ['para L0 | 0:0:a'])   # a run with nothing left is none
        blocks, _ = self.md(b'<!-- why -->\n> Text.\n> \xe2\x80\x94 An\xffn\n')
        self.assertEqual(blocks, ['quote L0 k9 sAnn | 0:0:Text.'])
        _, tail = self.md(('x\n' * 200000).encode('utf-16'))   # a UTF-16 file: no crash, read as what is left of it
        self.assertTrue(tail.endswith('cut 1'), tail)

    def test_any_bytes_can_be_read(self):
        """Random cuts and mixes of the marks the reader knows, and of bytes that are no text: it ends, and all it
        returns is UTF-8 (run_check decodes it strictly)."""
        rnd = random.Random(13)
        marks = [b'<!-- why -->\n', b'<!-- stats -->\n', b'<!-- works-with: a -->\n', b'<!-- turn-off -->\n', b'<!-- columns: good bad -->\n',
                 b'<!-- glance -->\n', b'<!-- side -->\n', b'<!-- focus: right 80% -->\n', b'<!--', b'-->', b'> ', b'> [!TIP]\n', b'- ', b'12. ',
                 b'| a | b |\n', b'|---|---|\n', b'|', b'```\n', b'### Q?\n', b'#', b'![c](p/a.png)\n', b'[a](b)', b'**', b'*', b'_', b'`',
                 b'\\', b'\n', b'\n\n', b'\r\n', b'\t', b'&amp;', b'\xe2\x80\x94 ', b'\xe2', b'\xff', b'\x00', b'word ', b'---\n']
        f = self.tmp / 'any.md'
        for _ in range(150):
            f.write_bytes(b''.join(rnd.choice(marks) for _ in range(rnd.randrange(1, 400))))
            self.assertTrue(self.run_check('md', f)[-1].startswith('pictures'))
            self.run_check('log', f)

    def test_html_dropped_entities_read(self):
        blocks, _ = self.md('<script>alert(1)</script>Hi &amp; bye<br>next <img src="x.png"> &lt;tag&gt;\n')
        self.assertEqual(blocks[0], 'para L0 | 0:0:alert(1)Hi & bye next <tag>')

    def test_bom_crlf_and_cut(self):
        blocks, tail = self.md(b'\xef\xbb\xbf# A\r\n\r\ntext\r\n')
        self.assertEqual(blocks, ['h1 L0 | 0:0:A', 'para L0 | 0:0:text'])
        big = ('word ' * 20 + '\n\n') * 3000   # ~300 KB: past CAT_DOC_BYTES
        blocks, tail = self.md(big)
        self.assertTrue(tail.endswith('cut 1'), tail)
        self.assertGreater(len(blocks), 100)

    def test_chinese_and_russian_text(self):
        # The Chinese comes from our own README (the folder of Target Lines), not from this file, which stays
        # free of it. Its ## headings parse whole, and its questions (full-width "?" included) are questions.
        zh = (ROOT / 'tools' / 'data' / 'builtin-mods' / 'target-lines' / 'README.zh-Hans.md').read_text(encoding='utf-8')
        blocks, _ = self.md(zh)
        heads = [l[3:].strip() for l in zh.splitlines() if l.startswith('## ')]
        self.assertTrue(heads)
        self.assertEqual([b.split(':', 2)[2] for b in blocks if b.startswith('h2 ')], heads)
        asks = [l for l in zh.splitlines() if l.startswith('### ')]
        self.assertTrue(asks)
        self.assertEqual(len([b for b in blocks if b.startswith('h3 ') and ' k6 ' in b]), len(asks))
        blocks, _ = self.md('## Où regarder\n**Bleus** les arcs — à vous.\n')
        self.assertEqual(blocks[0], 'h2 L0 | 0:0:Où regarder')
        self.assertEqual(blocks[1], f'para L0 | {BOLD}:0:Bleus ~ 0:0: les arcs — à vous.')

    # ---- the Overview's own blocks (mod_catalog_docs.h): CAT_MD_K_* 1 tip, 2 note, 3 warning, 4 glance, 5 columns,
    # 6 question, 7 answer; tones 1 good, 2 bad
    def test_glance(self):
        blocks, _ = self.md('<!-- glance -->\n| Shows | When | Setting |\n|---|---|---|\n| Arcs | In a fight | All |\n')
        self.assertEqual(blocks, ['head L0 c3 k4 | 0:0:SHOWS ~ 0:1:WHEN ~ 0:2:SETTING',
                                  'row L0 c3 k4 | 0:0:Arcs ~ 0:1:In a fight ~ 0:2:All'])
        blocks, _ = self.md('<!--   GLANCE   -->\n\n| \u0421\u0442\u0430\u0440\u0442 \u0451 | b |\n|---|---|\n| 1 | 2 |\n')
        self.assertEqual(blocks[0], 'head L0 c2 k4 | 0:0:\u0421\u0422\u0410\u0420\u0422 \u0401 ~ 0:1:B')   # any case, a blank line between

    def test_glance_marker_without_a_table(self):
        blocks, _ = self.md('<!-- glance -->\nJust words.\n\n| a | b |\n|---|---|\n| 1 | 2 |\n')
        self.assertEqual(blocks, ['para L0 | 0:0:Just words.', 'head L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c2 | 0:0:1 ~ 0:1:2'])
        blocks, _ = self.md('| a | b |\n|---|---|\n| 1 | 2 |\n<!-- glance -->\n')   # after its table: nothing
        self.assertEqual(blocks, ['head L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c2 | 0:0:1 ~ 0:1:2'])

    def test_unknown_or_broken_comments(self):
        blocks, _ = self.md('<!-- glance\n| a | b |\n|---|---|\n| 1 | 2 |\n')   # never closed: only its line goes
        self.assertEqual(blocks, ['head L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c2 | 0:0:1 ~ 0:1:2'])
        blocks, _ = self.md('<!-- glances -->\n| a |\n|---|\n<!-- anything at all -->\nText\n<!-- over\nlines -->\nMore\n')
        self.assertEqual(blocks, ['head L0 c1 | 0:0:a', 'para L0 | 0:0:Text', 'para L0 | 0:0:More'])
        blocks, _ = self.md('<!-- side --> after\n')   # text after the comment: a paragraph, the comment dropped
        self.assertEqual(blocks, ['para L0 | 0:0:after'])

    def test_columns(self):
        blocks, _ = self.md('<!-- columns: good bad -->\n| Keeps it | Ends it |\n|---|---|\n| Travel | Another family |\n'
                            '| | Fast travel |\n')
        self.assertEqual(blocks, ['head L0 c2 k5 t12 | 0:0:Keeps it ~ 0:1:Ends it',
                                  'row L0 c2 k5 t12 | 0:0:Travel ~ 0:1:Another family',
                                  'row L0 c2 k5 t12 | 0:1:Fast travel'])
        blocks, _ = self.md('<!-- columns -->\n| a | b |\n|---|---|\n')
        self.assertEqual(blocks, ['head L0 c2 k5 | 0:0:a ~ 0:1:b'])
        blocks, _ = self.md('<!-- Columns: purple BAD -->\n| a | b |\n|---|---|\n')   # another word: the default color
        self.assertEqual(blocks, ['head L0 c2 k5 t02 | 0:0:a ~ 0:1:b'])

    def test_columns_need_two(self):
        blocks, _ = self.md('<!-- columns -->\n| a | b | c |\n|---|---|---|\n| 1 | 2 | 3 |\n')
        self.assertEqual(blocks, ['head L0 c3 | 0:0:a ~ 0:1:b ~ 0:2:c', 'row L0 c3 | 0:0:1 ~ 0:1:2 ~ 0:2:3'])
        blocks, _ = self.md('<!-- columns: good bad extra more -->\n| a | b |\n|---|---|\n')   # too many words
        self.assertEqual(blocks, ['head L0 c2 | 0:0:a ~ 0:1:b'])
        blocks, _ = self.md('<!-- columns -->\n- a list\n')
        self.assertEqual(blocks, ['item L0 | 0:0:a list'])

    def test_side_picture(self):
        blocks, _ = self.md('![Arcs](pictures/a.jpg)\n<!-- side -->\n\n#### Who attacks whom\nEvery fighter.\n\nTwo arcs.\n\n'
                            '- a list ends it\n')
        self.assertEqual(blocks[0], 'picture L0 ppictures/a.jpg side b3 | 0:0:Arcs')
        self.assertEqual(blocks[1:4], ['h3 L1 | 0:0:Who attacks whom', 'para L0 | 0:0:Every fighter.', 'para L0 | 0:0:Two arcs.'])
        blocks, _ = self.md('![a](a.jpg)\n<!-- side -->\n#### One\nText.\n#### Two\nMore.\n')   # the next heading ends it
        self.assertEqual(blocks[0], 'picture L0 pa.jpg side b2 | 0:0:a')
        blocks, _ = self.md('![a](a.jpg)\n<!-- side -->\n- only a list\n')   # nothing to put beside: a wide picture
        self.assertEqual(blocks[0], 'picture L0 pa.jpg side b0 | 0:0:a')

    def test_side_and_focus_go_to_the_picture_line_before(self):
        blocks, _ = self.md('![a](a.jpg)\nText\n<!-- side -->\n<!-- focus: right -->\n')
        self.assertEqual(blocks[0], 'picture L0 pa.jpg | 0:0:a')
        blocks, _ = self.md('<!-- side -->\n<!-- focus: left -->\nText\n')
        self.assertEqual(blocks, ['para L0 | 0:0:Text'])
        blocks, _ = self.md('![a](a.jpg)\n![b](B.PNG)\n<!-- side -->\n')   # a refused picture takes its marker along
        self.assertEqual(blocks, ['picture L0 pa.jpg | 0:0:a'])

    def test_focus(self):
        def focus(marker):
            return self.md(f'![a](a.jpg)\n{marker}\n')[0][0]
        self.assertEqual(focus('<!-- focus: right -->'), 'picture L0 pa.jpg f100,50 | 0:0:a')
        self.assertEqual(focus('<!-- focus: left -->'), 'picture L0 pa.jpg f0,50 | 0:0:a')
        self.assertEqual(focus('<!-- FOCUS:  bottom -->'), 'picture L0 pa.jpg f50,100 | 0:0:a')
        self.assertEqual(focus('<!-- focus: top -->'), 'picture L0 pa.jpg f50,0 | 0:0:a')
        self.assertEqual(focus('<!-- focus: center -->'), 'picture L0 pa.jpg | 0:0:a')
        self.assertEqual(focus('<!-- focus: right 80% -->'), 'picture L0 pa.jpg f80,50 | 0:0:a')
        self.assertEqual(focus('<!-- focus: top 25% -->'), 'picture L0 pa.jpg f50,25 | 0:0:a')
        self.assertEqual(focus('<!-- focus: 30% -->'), 'picture L0 pa.jpg f30,50 | 0:0:a')
        for bad in ('<!-- focus: sideways -->', '<!-- focus: right 180% -->', '<!-- focus: right 8x% -->',
                    '<!-- focus -->', '<!-- focus=right -->', '<!-- focus: right -- >'):
            self.assertEqual(focus(bad), 'picture L0 pa.jpg | 0:0:a', bad)
        blocks, _ = self.md('![a](a.jpg)\n<!-- focus: right -->\n<!-- side -->\nText.\n')   # both, either order
        self.assertEqual(blocks[0], 'picture L0 pa.jpg side b1 f100,50 | 0:0:a')

    def test_callouts(self):
        blocks, _ = self.md('> [!TIP]\n> In a boss fight, *one* arc.\n\n> [!note]\n> A note.\n\n> [!WARNING]\n> Careful.\n\n'
                            '> [!IMPORTANT]\n> I.\n\n> [!CAUTION]\n> C.\n')
        self.assertEqual(blocks, [f'quote L0 k1 | 0:0:In a boss fight,  ~ {ITALIC}:0:one ~ 0:0: arc.', 'quote L0 k2 | 0:0:A note.',
                                  'quote L0 k3 | 0:0:Careful.', 'quote L0 k2 | 0:0:I.', 'quote L0 k3 | 0:0:C.'])

    def test_callouts_bad_syntax_stays_a_quote(self):
        blocks, _ = self.md('> [!FOO]\n> text\n\n> [!TIP] on one line\n\n> [!TIP\n\n> Text\n> [!TIP]\n')
        self.assertEqual(blocks, ['quote L0 | 0:0:[!FOO] text', 'quote L0 | 0:0:[!TIP] on one line', 'quote L0 | 0:0:[!TIP',
                                  'quote L0 | 0:0:Text [!TIP]'])
        blocks, _ = self.md('> [!TIP]\n')   # no text: a callout with its label alone
        self.assertEqual(blocks, ['quote L0 k1 |'])

    def test_questions(self):
        blocks, _ = self.md('## Questions\n### Does it change the fight?\nNo. It only draws.\n\nAnother paragraph.\n'
                            '### Full width\uff1f\nYes.\n### Not a question\nText.\n### Ends in a question?\n- a list\n'
                            '#### Deeper?\nText.\n')
        self.assertEqual(blocks[1:4], ['h3 L0 k6 | 0:0:Does it change the fight?', 'para L0 k7 | 0:0:No. It only draws.',
                                       'para L0 | 0:0:Another paragraph.'])
        self.assertEqual(blocks[4:6], ['h3 L0 k6 | 0:0:Full width\uff1f', 'para L0 k7 | 0:0:Yes.'])
        self.assertEqual(blocks[6:8], ['h3 L0 | 0:0:Not a question', 'para L0 | 0:0:Text.'])
        self.assertEqual(blocks[8:10], ['h3 L0 | 0:0:Ends in a question?', 'item L0 | 0:0:a list'])
        self.assertEqual(blocks[10:], ['h3 L1 | 0:0:Deeper?', 'para L0 | 0:0:Text.'])

    def test_a_tab_sets_a_list_item_deeper(self):
        blocks, _ = self.md('- a\n\t- b\n    - c\n - d\n')
        self.assertEqual(blocks, ['item L0 | 0:0:a', 'item L1 | 0:0:b', 'item L1 | 0:0:c', 'item L0 | 0:0:d'])

    def test_an_address_in_angle_brackets_shows(self):
        for address in ('https://example.com/a_b_c', 'http://example.com', 'mailto:a@example.com'):
            blocks, _ = self.md(f'See <{address}> now.\n')
            self.assertEqual(blocks, [f'para L0 | 0:0:See  ~ {LINK}:0:{address} ~ 0:0: now.'])
        blocks, _ = self.md('A <https://> b <https://x y> c <httpsx> d <a href="https://x.org">e</a>\n')   # HTML, or nothing
        self.assertEqual(blocks, ['para L0 | 0:0:A b c d e'])

    # 8 stats, 9 why
    def test_stats(self):
        blocks, _ = self.md('<!-- stats -->\n| Arc modes | A frame (PC) | \u041a\u0430\u0434\u0440 |\n|---|---|---|\n'
                            '| 3 | 0.03 ms | 0.11 ms |\n\nAfter.\n')
        self.assertEqual(blocks, ['head L0 c3 k8 | 0:0:ARC MODES ~ 0:1:A FRAME (PC) ~ 0:2:\u041a\u0410\u0414\u0420',
                                  'row L0 c3 k8 | 0:0:3 ~ 0:1:0.03 ms ~ 0:2:0.11 ms', 'para L0 | 0:0:After.'])
        blocks, _ = self.md('<!--STATS-->\n\n| One |\n|---|\n| 1 |\n')
        self.assertEqual(blocks, ['head L0 c1 k8 | 0:0:ONE', 'row L0 c1 k8 | 0:0:1'])

    def test_stats_bad_forms_are_tables(self):
        blocks, _ = self.md('<!-- stats -->\n| a | b | c | d |\n|---|---|---|---|\n| 1 | 2 | 3 | 4 |\n')   # four cells
        self.assertEqual(blocks, ['head L0 c4 | 0:0:a ~ 0:1:b ~ 0:2:c ~ 0:3:d', 'row L0 c4 | 0:0:1 ~ 0:1:2 ~ 0:2:3 ~ 0:3:4'])
        blocks, _ = self.md('<!-- stats -->\n| a | b |\n|---|---|\n| 1 | 2 |\n| 3 | 4 |\n')   # two rows of values
        self.assertEqual(blocks, ['head L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c2 | 0:0:1 ~ 0:1:2', 'row L0 c2 | 0:0:3 ~ 0:1:4'])
        blocks, _ = self.md('<!-- stats -->\n| a | b |\n|---|---|\n| 1 | 2 | 3 | 4 |\n')   # more values than fit
        self.assertEqual(blocks, ['head L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c4 | 0:0:1 ~ 0:1:2 ~ 0:2:3 ~ 0:3:4'])
        blocks, _ = self.md('<!-- stats -->\n| a | b |\n|---|---|\n\nText\n')   # no values
        self.assertEqual(blocks, ['head L0 c2 | 0:0:a ~ 0:1:b', 'para L0 | 0:0:Text'])
        blocks, _ = self.md('<!-- stats -->\n| a | b |\n| 1 | 2 |\n')   # no head row
        self.assertEqual(blocks, ['row L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c2 | 0:0:1 ~ 0:1:2'])
        blocks, _ = self.md('<!-- stats -->\nWords.\n| a | b |\n|---|---|\n| 1 | 2 |\n')   # before a paragraph
        self.assertEqual(blocks, ['para L0 | 0:0:Words.', 'head L0 c2 | 0:0:a ~ 0:1:b', 'row L0 c2 | 0:0:1 ~ 0:1:2'])

    def test_why(self):
        blocks, _ = self.md('<!-- why -->\n> Big fights get *messy*\n> fast.\n>\n> So I wanted lines.\n>\n'
                            '> \u2014 TechnoOerba\n\nAfter.\n')
        self.assertEqual(blocks, [f'quote L0 k9 sTechnoOerba | 0:0:Big fights get  ~ {ITALIC}:0:messy ~ 0:0: fast.',
                                  'quote L1 k9 | 0:0:So I wanted lines.', 'para L0 | 0:0:After.'])
        for sign in ('-- Ann Bo', '- Ann Bo', '\u2014Ann Bo  '):
            blocks, _ = self.md(f'<!-- WHY -->\n\n> Text.\n> {sign}\n')
            self.assertEqual(blocks, ['quote L0 k9 sAnn Bo | 0:0:Text.'], sign)

    def test_why_bad_forms_are_quotes(self):
        blocks, _ = self.md('<!-- why -->\n> Text.\n>\n> More text.\n')   # no signature
        self.assertEqual(blocks, ['quote L0 | 0:0:Text. More text.'])
        blocks, _ = self.md('<!-- why -->\n> \u2014 Only a name\n')   # nothing but the signature
        self.assertEqual(blocks, ['quote L0 | 0:0:\u2014 Only a name'])
        blocks, _ = self.md('<!-- why -->\nWords.\n\n> Text.\n> \u2014 Ann\n')   # before a paragraph
        self.assertEqual(blocks, ['para L0 | 0:0:Words.', 'quote L0 | 0:0:Text. \u2014 Ann'])
        blocks, _ = self.md('<!-- why -->\n> [!TIP]\n> Text.\n> \u2014 Ann\n')   # a callout stays a callout
        self.assertEqual(blocks, ['quote L0 k1 | 0:0:Text. \u2014 Ann'])
        blocks, _ = self.md('<!-- why -->\n> Text.\n> \u2014 Ann\ngoes on\n')   # a line after it goes on the quote
        self.assertEqual(blocks, ['quote L0 | 0:0:Text. \u2014 Ann goes on'])
        blocks, _ = self.md('<!-- why -->\n> Text.\n> -Ann\n')   # no space after the dash
        self.assertEqual(blocks, ['quote L0 | 0:0:Text. -Ann'])
        blocks, _ = self.md('> Text.\n> \u2014 Ann\n')   # no marker: a quote
        self.assertEqual(blocks, ['quote L0 | 0:0:Text. \u2014 Ann'])

    # 10 works-with
    def test_works_with(self):
        blocks, _ = self.md('## Works with\n\n<!-- works-with: feats -->\nAdds a **section** to\nFeats.\n\n'
                            '<!--Works-With:classic.enemy-index-->\n\nAnother.\n\nAfter.\n')
        self.assertEqual(blocks, ['h2 L0 | 0:0:Works with', f'para L0 k10 sfeats | 0:0:Adds a  ~ {BOLD}:0:section ~ 0:0: to Feats.',
                                  'para L0 k10 sclassic.enemy-index | 0:0:Another.', 'para L0 | 0:0:After.'])

    def test_works_with_bad_forms(self):
        blocks, _ = self.md('<!-- works-with: Feats -->\nText.\n')   # an id is lower case
        self.assertEqual(blocks, ['para L0 | 0:0:Text.'])
        blocks, _ = self.md('<!-- works-with -->\nText.\n')   # no id
        self.assertEqual(blocks, ['para L0 | 0:0:Text.'])
        blocks, _ = self.md('<!-- works-with: a b -->\nText.\n')   # two ids
        self.assertEqual(blocks, ['para L0 | 0:0:Text.'])
        blocks, _ = self.md('<!-- works-with: feats -->\n- a list\n\nText.\n')   # not before a paragraph: to nothing
        self.assertEqual(blocks, ['item L0 | 0:0:a list', 'para L0 | 0:0:Text.'])

    # 11 turn-off
    def test_turn_off(self):
        blocks, _ = self.md('## If you turn it off\n\n<!-- turn-off -->\nYour saves keep\nworking.\n\n'
                            '<!-- columns: bad good -->\n| Stops | Stays |\n|---|---|\n| a | b |\n\nAfter.\n')
        self.assertEqual(blocks[1], 'para L0 k11 | 0:0:Your saves keep working.')
        self.assertIn(' k5', blocks[2])
        self.assertEqual(blocks[-1], 'para L0 | 0:0:After.')

    def test_turn_off_bad_forms(self):
        for md in ('<!-- turn-off: x -->\nText.\n', '<!-- turn-off -->\n- a list\n\nText.\n',
                   '<!-- turn-off -->\n## Head\nText.\n'):   # a word too many; not before a paragraph: to nothing
            blocks, _ = self.md(md)
            self.assertEqual(blocks[-1], 'para L0 | 0:0:Text.')
        blocks, _ = self.md('<!-- turn-off -->\n<!-- works-with: feats -->\nText.\n')   # two markers: the last one
        self.assertEqual(blocks, ['para L0 k10 sfeats | 0:0:Text.'])
        blocks, _ = self.md('<!-- works-with: feats -->\n<!-- turn-off -->\nText.\n')
        self.assertEqual(blocks, ['para L0 k11 | 0:0:Text.'])

    def test_blocks_never_read_past_the_end(self):
        for tail in ('<!--', '<!-- ', '<!-- focus:', '> [!', '> [!TIP]', '<!-- columns -->\n|', '![a](a.jpg)\n<!-- side',
                     '<!-- glance -->\n| a |\n|', '### Q?', '<!-- why -->\n>', '<!-- why -->\n> a\n> -',
                     '<!-- why -->\n> a\n> \u2014', '<!-- stats -->\n| a |\n|---|'):
            blocks, tail_line = self.md(tail)
            self.assertTrue(tail_line.startswith('pictures'), tail)

    def test_version_heading(self):
        f = self.tmp / 'changelog.md'
        f.write_text('# Changelog\n## [1.10.0] - 2026-12-01\n- new\n## v1.1.0\n- older\n## 1.0.0\n', encoding='utf-8')
        self.assertEqual(self.run_check('version', f, '1.1.0'), ['version 3'])
        self.assertEqual(self.run_check('version', f, '1.10.0'), ['version 1'])
        self.assertEqual(self.run_check('version', f, 'v1.0.0'), ['version 5'])
        self.assertEqual(self.run_check('version', f, '1.0'), ['version 5'])    # 1, 1.0 and 1.0.0 are one version
        self.assertEqual(self.run_check('version', f, '1'), ['version 5'])
        self.assertEqual(self.run_check('version', f, '1.1'), ['version 3'])
        self.assertEqual(self.run_check('version', f, '1.0.1'), ['version -1'])
        self.assertEqual(self.run_check('version', f, 'soon'), ['version -1'])
        self.assertEqual(self.run_check('version', f, ''), ['version -1'])
        self.assertEqual(self.run_check('version', f, 'v'), ['version -1'])     # once a search past the heading's end

        f.write_text('## 10\n## 2.0-rc1\n## 1\n', encoding='utf-8')
        for version, at in (('1.0.0', 2), ('v1.0', 2), ('10.0', 0), ('2.0.0-rc1', 1), ('2.0.0', -1)):
            self.assertEqual(self.run_check('version', f, version), [f'version {at}'], version)

        # a heading that starts with it goes before one that only names it, and one of another version never counts
        f.write_text('## 1.3.0 (replaces 1.2.0)\n## 1.2.0\n## 1.0.0-rc1\n## 1\n## Release 0.9.0\n## 2026.12.01\n', encoding='utf-8')
        for version, at in (('1.2.0', 1), ('1.0.0', 3), ('1.0.0-rc1', 2), ('0.9.0', 4), ('2026.12.01', 5)):
            self.assertEqual(self.run_check('version', f, version), [f'version {at}'], version)
        f.write_text('## 01.12.2026 - 1.2.0\n', encoding='utf-8')   # a date is no version
        self.assertEqual(self.run_check('version', f, '1.2.0'), ['version 0'])
        f.write_text('## 1.3.0 (replaces 1.2.0)\n', encoding='utf-8')
        self.assertEqual(self.run_check('version', f, '1.2.0'), ['version -1'])

    def test_a_changelogs_versions_read_one_way(self):
        f = self.tmp / 'changelog.md'
        for written, read in (('1.0.0', '*v1.0.0'), ('1', '*v1'), ('v1.0', '*v1.0'), ('V2', '*v2'), ('1.4.0 - 2026-12-10', '*v1.4.0 - 2026-12-10'),
                              ('[1.2.0] - 2026-12-01', '*v1.2.0 - 2026-12-01'), ('[1.2.0](https://x.org) (new)', '*v1.2.0 (new)'),
                              ('2.0.0-rc1', '*v2.0.0-rc1'), ('1.2b: fixes', '*v1.2b: fixes'), ('1.0.0 2026-12-01', '*v1.0.0 2026-12-01'),
                              ('2 \u2013 big', '*v2 \u2013 big'), ('**1.0**', '*v1.0'),
                              ('Version 1.0', 'Version 1.0'), ('3 new areas', '3 new areas'), ('1.5 times faster', '1.5 times faster'), ('2026', '2026'),
                              ('2026-12-01', '2026-12-01'), ('01.12.2026', '01.12.2026'), ('12-01', '12-01'), ('1st release', '1st release'), ('Unreleased', 'Unreleased'), ('[1.0', '[1.0')):
            f.write_text(f'# Changelog\n## {written}\n- a\n', encoding='utf-8')
            self.assertEqual(self.run_check('log', f), ['Changelog', read], written)

    def test_our_mods_changelogs_say_the_same_versions_in_every_language(self):
        # The installed version's heading is found in the translation too, at the same place as in CHANGELOG.md.
        seen = 0
        for zh in sorted((ROOT / 'tools' / 'data' / 'builtin-mods').glob('*/CHANGELOG.*.md')):
            with self.subTest(mod=zh.parent.name, file=zh.name):
                en = zh.with_name('CHANGELOG.md')
                version = json.loads((zh.parent / 'mod.json').read_text(encoding='utf-8'))['version']
                heads = self.run_check('log', zh)
                self.assertEqual(heads, self.run_check('log', en))
                self.assertIn('*v' + version, heads)
                at = self.run_check('version', zh, version)
                self.assertEqual(at, self.run_check('version', en, version))
                self.assertNotEqual(at, ['version -1'])
                self.assertEqual(*[sum(l.startswith('- ') for l in f.read_text(encoding='utf-8').splitlines()) for f in (zh, en)])
                seen += 1
        self.assertGreaterEqual(seen, 2)

    # ---- reading the file
    def load(self, data):
        f = self.tmp / 'big.md'
        f.write_bytes(data)
        w = self.run_check('load', f)[0].split()
        return dict(zip(w[0::2], w[1::2]))

    def test_load_reads_only_up_to_the_cap(self):
        line = b'A line of a long README, nothing special.\n'
        big = line * (2 * 1024 * 1024 // len(line))                     # about 2 MB, eight times the cap
        got = self.load(big)
        cap = 256 * 1024 + 4096                                        # CAT_DOC_READ
        self.assertEqual(int(got['read']), cap)
        self.assertLessEqual(int(got['furthest']), cap)                # never asked past the cap
        self.assertEqual(got['cut'], '1')
        edited = big + b'A new entry at the end.\n'                  # an edit past the part read: another size, another hash
        self.assertNotEqual(self.load(edited)['hash'], got['hash'])
        small = self.load(line * 10)                                   # a small file: whole, not cut
        self.assertEqual((int(small['read']), small['cut']), (len(line) * 10, '0'))


if __name__ == '__main__':
    unittest.main()
