"""Simulated online's code patches stay clear of the native Online screen hooks.

jmars125/xcx-recomp#419-#422 (Lua mod hooks for the game's Online screens, split from #142) wrap the entries of a few
main-module functions with checked hooks, and their generator stops when a code patch sits on a hooked function's first
instruction or on one of the call sites they check. Simulated online patches some of the same functions
(recomp/patches-upd.txt, sets sim_online, online_prompt and coop_card), so its sites go one instruction in: the hook
runs first and our patch answers when it doesn't (docs/sim-online/hooks.md). This check keeps it that way. It checks the union of two lists: the entries
and call-site words as #142 had them on 2026-11-22 (ENTRIES and WORDS below), and the hooks in recomp/native_ui.py when
that file is in the tree. The first list stays until all the hooks of the later pieces are in native_ui.py, so the sites
of hooks that are not in this tree yet stay guarded.

Second check: the text rows. #420 borrows a few rows of the game's text in memory (spare rows of the main message
table, the offline toast's row of the notice table: runtime/message_text.h there), and simulated online rewrites a few
rows of its own in the text file at start (runtime/sim_text.c). One owner per row: this fails when a sim_text.c line
lands on a borrowed row. sim_text.c keys rows by their id hash and #420 by row id, so the ids of our rows are recorded
below (read once from the game's English common_ms.bdat); a sim_text.c line not recorded here fails too, until its id
is added.

Third check: the page slots. A site jumps or calls through a slot of the patch page (adrp x16, @page; ldr x16,
[x16, #0x400 + 8 * slot]), and sim_online_init fills the slots from the fns table of runtime/sim_online.c. A site whose
load reads a slot no entry fills jumps to address 0: this fails when a site's slot has no entry in that table.

Run: python tests/sim_online_hooks_test.py   (no game files needed)
"""
from pathlib import Path
import importlib.util
import re
import sys

ROOT = Path(__file__).resolve().parents[1]

# #142's hook entries and the instruction words it checks (main-relative offsets): the guard for hooks whose pieces are not in
# recomp/native_ui.py yet. Kept next to native_ui.py's own list; the check takes the union.
ENTRIES = (0xc89f0, 0x4e3ae4, 0x54ace0, 0xc8860, 0x717460, 0x716370, 0x9262a0, 0xc8960, 0x715e84, 0x8f0218, 0xc8908)
WORDS = (0xc89f0, 0x4e3ae4, 0x54ace0, 0xc8860, 0x717460, 0x40b93c, 0x55faf4, 0x716370, 0x8383e4, 0x78b8e0, 0x78bab0,
         0x716328, 0x716334, 0x716318, 0x7174a0, 0x9262a0, 0x716cb4, 0xc8960, 0x715e84, 0x8f0218, 0x715c80, 0x715ca0,
         0x715d74, 0xc8908, 0x838444)


# #142's borrowed rows (table hash: row ids), until #420's runtime/message_text.h is in this tree: the main message
# table's spare rows and the Details timer label, and the notice table's offline toast row.
BORROWED = {0xD4EE20D2: {0x12EA, 0x12EB, 0x12EC, 0x12F1}, 0x65CE551F: {0x23E}}

# The row ids of sim_text.c's lines (table hash, row id hash): id), from the game's English common_ms.bdat (2.0.0).
ROW_IDS = {
    (0xA72ADBD0, 0x2954C7DE): 0x64, (0xA72ADBD0, 0x7415F568): 0x66, (0xA72ADBD0, 0x83117179): 0x1F7,
    (0xD4EE20D2, 0x5C60CD15): 0x12DF, (0xD4EE20D2, 0x2083BCE4): 0x1443,
    (0xD4EE20D2, 0x5CCC5C05): 0x12E1, (0xD4EE20D2, 0x2B79E083): 0x140A,   # the load prompt's choices
    (0xD4EE20D2, 0x58FEA5E0): 0x140B,
    (0xD4EE20D2, 0xB445B726): 0x12E7, (0xA72ADBD0, 0x13275D19): 0x11B, (0xA72ADBD0, 0x86FED9C9): 0x11D,
    (0xA72ADBD0, 0x3F5AF60E): 0x65,
}


def borrowed():
    """The card hooks' (#420) borrowed rows: from runtime/message_text.h when it is in the tree, else the list above."""
    path = ROOT / 'runtime' / 'message_text.h'
    if not path.exists():
        return BORROWED, 'the rows as of #142 on 2026-11-29'
    text = path.read_text(encoding='utf-8')
    tables = {'MESSAGE_TABLE_MAIN': 0xD4EE20D2, 'MESSAGE_TABLE_NOTICE': 0x65CE551F}
    out = {}
    for table, row in re.findall(r'\{(MESSAGE_TABLE_\w+), (0x[0-9a-fA-F]+),', text):
        out.setdefault(tables[table], set()).add(int(row, 16))
    return out, str(path.relative_to(ROOT))


def text_lines():
    """sim_text.c's lines: (table hash, row id hash, line number)."""
    src = (ROOT / 'runtime' / 'sim_text.c').read_text(encoding='utf-8')
    consts = {k: int(v, 16) for k, v in re.findall(r'#define (\w+) (0x[0-9A-Fa-f]+)u', src)}
    start = src.index('static const Line lines[] = {')
    body = src[start:src.index('enum { NLINES', start)]
    first = src[:start].count('\n') + 1
    out = []
    for m in re.finditer(r'\{(\w+|0x[0-9A-Fa-f]+u), (0x[0-9A-Fa-f]+u|\d+u),', body):
        t = m.group(1)
        table = consts[t] if t in consts else int(t.rstrip('u'), 16)
        out.append((table, int(m.group(2).rstrip('u'), 0), first + body[:m.start()].count('\n')))
    return out


PROMPT_MESSAGE, PROMPT_BYTES = 1549847829, 255   # the load's online prompt: a longer message crashes the game


def prompt_check():
    """The prompt's message fits the game's buffer in every language: (what doesn't, how many texts were read)."""
    src = (ROOT / 'runtime' / 'sim_text.c').read_text(encoding='utf-8')
    bad, n = [], 0
    blocks = src.split('{SCREENS, %du, {' % PROMPT_MESSAGE)[1:]
    for block in blocks:
        # only plain literals up to the comma: a macro or comment between them would hide part of the length
        texts = re.findall(r'\[(\w\w)\] = ((?:"(?:[^"\\]|\\.)*"\s*)+),', block.split('}, 0, ', 1)[0])
        if len(texts) != 9:
            bad.append(f'runtime/sim_text.c: {len(texts)} of 9 languages read in one of the online prompt\'s messages')
        for lang, text in texts:
            size = len(''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', text)).replace('\\n', '\n').encode('utf-8'))
            n += 1
            if size > PROMPT_BYTES:
                bad.append(f'runtime/sim_text.c: the online prompt\'s {lang} message is {size} bytes, over {PROMPT_BYTES}')
    if not blocks:
        bad.append('runtime/sim_text.c: the online prompt\'s message not found: update prompt_check')
    return bad, n


def hooks():
    """The hook entries and checked words: the list above, plus recomp/native_ui.py's own when it is in the tree."""
    path = ROOT / 'recomp' / 'native_ui.py'
    if not path.exists():
        return ENTRIES, WORDS, 'the list as of #142 on 2026-11-22'
    spec = importlib.util.spec_from_file_location('native_ui', path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    entries = set(ENTRIES) | {e for _, _, e, _ in mod.HOOKS}
    words = set(WORDS) | set(mod.WORDS)
    return tuple(sorted(entries)), tuple(sorted(words)), 'the list as of #142 on 2026-11-22 and ' + \
        str(path.relative_to(ROOT))


def sites(set_name):
    out = []
    for n, line in enumerate((ROOT / 'recomp' / 'patches-upd.txt').read_text(encoding='utf-8').splitlines(), 1):
        f = line.split('#', 1)[0].split()
        if len(f) >= 5 and f[0] == 'site' and f[1] == set_name and f[2] == 'main':
            out.append((int(f[3], 16), n))
    return out


SETS = ('sim_online', 'online_prompt', 'coop_card')   # simulated online's patch sets in recomp/patches-upd.txt


def slot_check():
    """Each ldr x<n>, [x<n>, #off] right after an @page:x<n> in SETS reads a slot sim_online.c fills."""
    src = (ROOT / 'runtime' / 'sim_online.c').read_text(encoding='utf-8')
    table = re.search(r'fns\[\] = \{(.*?)\n\};', src, re.S)
    filled = {int(s) for s in re.findall(r'\{(\d+), "', table.group(1))} if table else set()
    bad, loads = [], 0
    path = ROOT / 'recomp' / 'patches-upd.txt'
    for n, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        f = line.split('#', 1)[0].split()
        if len(f) < 5 or f[0] != 'site' or f[1] not in SETS:
            continue
        if any(w.lower().startswith('d63f') for w in f[5:-1]):
            bad.append(f'recomp/patches-upd.txt:{n}: main+{f[3]} has a blr before its last word (recomp/gen.py refuses it)')
        for i, w in enumerate(f[:-1]):
            if not w.startswith('@page:x'):
                continue
            reg, word = int(w[7:]), int(f[i + 1], 16)
            if word >> 22 != 0x3e5 or word & 31 != reg or (word >> 5) & 31 != reg:   # ldr x<reg>, [x<reg>, #imm]
                continue
            off = ((word >> 10) & 0xfff) * 8
            loads += 1
            if off < 0x400 or off >= 0x500 or (off - 0x400) // 8 not in filled:
                bad.append(f'recomp/patches-upd.txt:{n}: main+{f[3]} loads page +{off:#x}, a slot sim_online_init '
                           f'doesn\'t fill (filled: {sorted(filled)})')
    if not filled:
        bad.append('runtime/sim_online.c: the fns table was not found')
    if not loads:
        bad.append('recomp/patches-upd.txt: no page slot loads found in the sets (the check reads nothing)')
    return bad, loads


def kept_check():
    """No host function of sim_online.c writes x19-x29: the generated caller keeps them in locals across the call
    (recomp/regs.py CALLEE_SAVED), so the write is lost and the game goes on with the old value. SP is left out: a hook
    that answers for a function past its frame push pops that frame."""
    src = (ROOT / 'runtime' / 'sim_online.c').read_text(encoding='utf-8')
    return [f'runtime/sim_online.c:{n}: writes x{m.group(1)}, which the generated caller does not read back: return it '
            'in x0 and move it at the site' for n, line in enumerate(src.splitlines(), 1)
            for m in re.finditer(r'\bx\[(19|2[0-9])\]\s*(?:[-+|&^*/]|<<|>>)?=(?!=)', line)]


def main():
    entries, words, source = hooks()
    found = [s for name in SETS for s in sites(name)]   # the load's online prompt's set and the first card's too
    if not found:
        print('FAIL: no sim_online sites in recomp/patches-upd.txt')
        return 1
    bad = []
    for off, n in found:
        if any(e <= off < e + 4 for e in entries):
            bad.append(f'line {n}: main+{off:#x} is a hooked function entry')
        if off in words:
            bad.append(f'line {n}: main+{off:#x} is an instruction the hooks check')
    if not bad:
        print(f'ok: {len(found)} sites of {", ".join(SETS)} clear of {len(entries)} hook entries ({source})')
    rows, rows_source = borrowed()
    lines = text_lines()
    text_bad = []
    for table, key, n in lines:
        rid = ROW_IDS.get((table, key))
        if rid is None:
            text_bad.append(f'runtime/sim_text.c:{n}: table {table:#010x} row hash {key:#010x} has no recorded id: add it '
                            'to ROW_IDS (from the game\'s common_ms.bdat) so the overlap check can see it')
        elif rid in rows.get(table, ()):
            text_bad.append(f'runtime/sim_text.c:{n}: table {table:#010x} row {rid:#x} '
                            'is a row the card hooks (#420) borrow')
    bad += text_bad
    slot_bad, n_loads = slot_check()
    bad += slot_bad + kept_check()
    prompt_bad, n_prompt = prompt_check()
    bad += prompt_bad
    if not prompt_bad:
        print(f'ok: {n_prompt} texts of the online prompt\'s message fit in {PROMPT_BYTES} bytes')
    if not slot_bad:
        print(f'ok: {n_loads} page slot loads of those sets each reach a host function of sim_online.c')
    if not text_bad:
        print(f'ok: {len(lines)} sim_text.c lines clear of {sum(map(len, rows.values()))} borrowed rows ({rows_source})')
    for b in bad:
        print('FAIL:', b)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
