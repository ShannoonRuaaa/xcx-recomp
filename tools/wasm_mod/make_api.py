"""Writes mod_api.h, the one header a mod in C includes, and runtime/wasm_calls.inc, what the game's own check lets a module ask
for, from tools/data/mod_calls.json: python tools/wasm_mod/make_api.py"""
import json
import textwrap
from pathlib import Path

HERE = Path(__file__).resolve().parent
TABLE = HERE.parent / 'data' / 'mod_calls.json'
INC = HERE.parents[1] / 'runtime' / 'wasm_calls.inc'
C = {'i32': 'uint32_t', 'f32': 'float'}
POINTER = {'text': 'const char *', 'bytes': 'const void *', 'room': 'void *'}   # each with a length after it
WASM = {'i32': 'I32', 'f32': 'F32', **dict.fromkeys(POINTER, 'I32 I32')}
HEAD = '''// Made by make_api.py from tools/data/mod_calls.json: change it there.
// What a mod written in C and compiled to WebAssembly may ask the game for. EXPERIMENTAL: names and meanings can still change.
//
@heard@
//
// A module that draws exports uint32_t draw(uint32_t ms), called every frame while its box is up: 1 to stay up, 0 when there is nothing to
// show; the game then asks again when a value or setting of the mod changes, its script shows or shares something else or a save loads. A call whose
// line begins with "draw" is for draw alone, "script" for the handlers alone, and one that names no side for all. The sides have a memory
// each: only show and state, or share and shared, pass bytes across.
// Places are pixels of a 1280 x 720 picture from the box's top left corner; colors are 0xRRGGBBAA. At most 64 shapes a frame.
//
// A module with a page ("menu" in mod.json, docs/mod-screens.md) exports void screen_open(void), void screen_input(uint32_t down, uint32_t held)
// and void screen_draw(uint32_t ms), with a memory of their own that is new each time the page opens. "screen" calls are for these. Places are
// pixels of the 1280 x 720 page; at most 1024 shapes and 32 KB of text a frame, 512 bytes a text. The game draws the backdrop and reads the pad.
//
// Each call has a limit of steps. A step is a loop turn or a function call, one more for every 32 lines of C in it; a call here is 32.
// Past it, or outside its memory, the mod is stopped. Memory: at most 1 MB, with a largest size declared.
#pragma once
#include <stdint.h>
#define MOD_EXPORT(name) __attribute__((export_name(#name), visibility("default"))) name
#define MOD_IMPORT(name) __attribute__((import_module("host"), import_name(#name)))
static inline uint32_t mod_length(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}
'''


def header(table):
    heard = f'The module exports a function for each thing it wants to hear, all void f(void): {", ".join(table["handlers"])}. ' \
            'The game calls them a moment after the event, as it does a Lua script\'s (docs/lua-mods.md).'
    out = [HEAD.replace('@heard@', textwrap.fill(heard, 130, initial_indent='// ', subsequent_indent='// '))]
    for call in table['calls']:
        args = [a.split() for a in call.get('in', [])]
        ret = C[call['out']] if 'out' in call else 'void'
        raw, short, give = [], [], []
        pointers = sum(kind in POINTER for kind, _ in args)
        for kind, name in args:
            if kind == 'text':
                raw += [f'const char *{name}', 'uint32_t len' if pointers == 1 else f'uint32_t {name}_len']
                short.append(f'const char *{name}')
                give += [name, f'mod_length({name})']
            elif kind in POINTER:
                raw += [f'{POINTER[kind]}{name}', 'uint32_t len']
                short += raw[-2:]
                give += [name, 'len']
            else:
                raw.append(f'{C[kind]} {name}')
                short.append(raw[-1])
                give.append(name)
        n, listed = call['name'], ', '.join(raw) or 'void'
        c = call.get('c', n)
        out.append(f'// {call["say"]}')
        if raw == short:
            out.append(f'MOD_IMPORT({n}) {ret} {n}({listed});')
        else:   # a text by its length, and one that ends with a 0
            out.append(f'MOD_IMPORT({n}) {ret} {c}_n({listed});')
            out.append(f'static inline {ret} {c}({", ".join(short)}) {{ {"return " if ret != "void" else ""}{c}_n({", ".join(give)}); }}')
    for say, names in table['constants']:
        out.append(f'// {say}\nenum {{ {", ".join(f"{k} = {v}" for k, v in names.items())} }};')
    return '\n'.join(out) + '\n'


def calls(table):
    """For wasm_check.c: each call with its types as the .wasm has them, and each handler."""
    out = ['// Made by tools/wasm_mod/make_api.py from tools/data/mod_calls.json: change it there.']
    for c in table['calls']:
        given = ' '.join(WASM[a.split()[0]] for a in c.get('in', ())) or '""'
        out.append(f'CALL("{c["name"]}", {given}, {WASM[c["out"]] if "out" in c else chr(34) * 2})')
    return '\n'.join(out + [f'HANDLER("{h}")' for h in table['handlers']]) + '\n'


def main():
    table = json.loads(TABLE.read_text(encoding='utf-8'))
    files = {HERE / 'mod_api.h': header(table), INC: calls(table)}
    for p, text in files.items():
        p.write_text(text, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
