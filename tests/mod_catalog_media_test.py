"""The mod catalog's pictures (docs/mod-catalog-cards.md, "Pictures"): the limits a cover and a gallery picture are
held to (runtime/mod_catalog_media.c), and the card's "gallery" with captions in the menu
languages, the older "shots", "video" and the WebP line (runtime/mod_catalog_card.c).

    python tests/mod_catalog_media_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KB, MB = 1 << 10, 1 << 20
COVER, GALLERY = 0, 1
# The community library's checker has the same numbers (xcx-recomp-mods, tools/mod_page.py: COVER_LIMIT, PICTURE_LIMIT,
# COVER_SIZE, PICTURE_SIZE). It is another repository, so nothing compares the two: change them together.
LIBRARY = {COVER: (300 * 1024, 1280, 720), GALLERY: (500 * 1024, 1920, 1080)}
OK, SCALED, SKIP = 0, 1, 2


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class MediaTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='media_'))
        cls.exe = cls.tmp / ('media_check.exe' if os.name == 'nt' else 'media_check')
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', f'-I{rt}', '-o', str(cls.exe),
                        str(ROOT / 'tests/mod_catalog_media_check.c'), str(rt / 'mod_catalog_media.c'),
                        str(rt / 'mod_catalog_card.c'), str(rt / 'mod_catalog_paths.c'), str(rt / 'mod_catalog_version.c')], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def run_check(self, *args):
        return subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding='utf-8',
                              check=True).stdout.splitlines()

    def judge(self, kind, size, w, h):
        line = self.run_check('judge', kind, size, w, h)[0]
        _, verdict, *why = line.split(' ', 2)
        return int(verdict), (why[0] if why else '')

    def card(self, card, lang='en'):
        f = self.tmp / 'mod.json'
        f.write_text(json.dumps({'id': 'test-mod', 'version': '1', 'card': card}), encoding='utf-8')
        return self.run_check('card', f, lang)

    # ---- where a mod came from
    def test_source_is_the_site_the_browser_opens(self):
        for url, source in (('https://www.nexusmods.com/x', 2), ('https://GameBanana.com/mods/1', 3), ('https://nexusmods.com.example.org/x', 4),
                            ('https://nexusmods.com:x@example.org/', 4), ('https://example.org\\.nexusmods.com/x', 4), ('folder', 0)):
            with self.subTest(url):
                self.assertEqual(self.run_check('source', url), [f'source {source}'])

    # ---- limits
    def test_cover_in_limits(self):
        self.assertEqual(self.judge(COVER, 200_000, 1280, 720), (OK, ''))
        self.assertEqual(self.judge(COVER, 200_000, 854, 480)[0], OK)   # 16:9 within 1 %

    def test_cover_too_big_is_scaled(self):
        v, why = self.judge(COVER, 200_000, 1920, 1080)
        self.assertEqual(v, SCALED)
        self.assertIn('1920 x 1080, over 1280 x 720', why)

    def test_cover_not_16_9(self):
        v, why = self.judge(COVER, 300_000, 960, 720)
        self.assertEqual(v, SCALED)
        self.assertIn('not 16:9', why)

    def test_bytes_skip(self):
        self.assertEqual(self.judge(COVER, 300 * KB + 1, 1280, 720),
                         (SKIP, 'cover is 301 KB, over the 300 KB limit: skipped'))
        self.assertEqual(self.judge(GALLERY, 500 * KB + 1, 1920, 1080),
                         (SKIP, 'picture is 501 KB, over the 500 KB limit: skipped'))
        self.assertEqual(self.judge(GALLERY, 3 * MB, 1920, 1080)[1], 'picture is 3 MB, over the 500 KB limit: skipped')
        self.assertEqual(self.judge(GALLERY, MB + 200 * KB, 1920, 1080)[1],
                         'picture is 1.2 MB, over the 500 KB limit: skipped')

    def test_the_librarys_limits(self):
        """What the library's checker takes, at its limits, the game shows as it is; one byte more is skipped."""
        for kind, (size, w, h) in LIBRARY.items():
            self.assertEqual(self.judge(kind, size, w, h), (OK, ''), kind)
            self.assertEqual(self.judge(kind, size + 1, w, h)[0], SKIP, kind)
            self.assertEqual(self.judge(kind, size, w + 16, h + 9)[0], SCALED, kind)
        self.assertEqual(self.run_check('limits'), [f'limits {LIBRARY[COVER][0]} {LIBRARY[GALLERY][0]}'])

    def test_sizes_in_words(self):
        for n, want in ((1, '1 KB'), (300 * KB, '300 KB'), (300 * KB + 1, '301 KB'), (MB - 1, '1 MB'), (MB, '1 MB'),
                        (MB + 1, '1.1 MB'), (4 * MB, '4 MB'), (4 * MB + 1, '4.1 MB'), (12 * MB + MB // 2, '12.5 MB')):
            self.assertEqual(self.run_check('size', n), [f'size {want}'], n)

    def test_unreadable_and_huge(self):
        self.assertEqual(self.judge(GALLERY, 1000, 0, 0)[0], SKIP)
        self.assertEqual(self.judge(GALLERY, 1000, 5000, 2000)[0], SKIP)
        self.assertEqual(self.judge(GALLERY, 1000, 3840, 2160)[0], SCALED)

    # ---- the card
    def test_gallery_with_captions(self):
        out = self.card({'cover': 'card/cover.jpg', 'gallery': [
            'card/1.jpg',
            {'file': 'card/2.png', 'caption': 'Night storm', 'text': {'fr': 'Tempête de nuit', 'zh-Hans': 'X'}},
            {'file': 'card/3.jpg', 'caption': 'Fog'},
        ], 'video': 'https://example.org/v'})
        self.assertIn('shots 3', out)
        self.assertIn('shot 0 card/1.jpg | ', out)
        self.assertIn('shot 1 card/2.png | Night storm', out)
        self.assertIn('shot 2 card/3.jpg | Fog', out)
        self.assertIn('video https://example.org/v', out)
        fr = self.card({'gallery': [{'file': 'card/2.png', 'caption': 'Night storm', 'text': {'fr': 'Tempête de nuit'}},
                                    {'file': 'card/3.jpg', 'caption': 'Fog'}]}, 'fr')
        self.assertIn('shot 0 card/2.png | Tempête de nuit', fr)
        self.assertIn('shot 1 card/3.jpg | Fog', fr)   # no translation: English

    def test_gallery_limit_and_bad_entries(self):
        out = self.card({'gallery': [f'card/{i}.jpg' for i in range(10)] + [{'caption': 'no file'}]})
        self.assertIn('shots 8', out)
        self.assertTrue(any('more than 8' in l for l in out))
        out = self.card({'gallery': [{'caption': 'no file'}, 'card/ok.jpg', 'card/Bad.jpg', 'card/x.webp', 5]})
        self.assertIn('shots 1', out)
        self.assertIn('shot 0 card/ok.jpg | ', out)
        self.assertTrue(any('no usable "file"' in l for l in out))
        self.assertTrue(any('WebP pictures are not read' in l for l in out))

    def test_shots_still_read(self):
        out = self.card({'shots': ['card/1.jpg', 'card/2.jpg']})
        self.assertIn('shots 2', out)

    def test_webp_cover_line(self):
        out = self.card({'cover': 'card/cover.webp'})
        self.assertIn('cover ', out)
        self.assertTrue(any('WebP pictures are not read' in l and 'use .png or .jpg' in l for l in out))

    def test_video_must_be_https(self):
        out = self.card({'video': 'http://example.org/v'})
        self.assertIn('video ', out)
        self.assertTrue(any('"video" is not an https link' in l for l in out))

@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ShrinkTest(unittest.TestCase):
    """A picture read (runtime/ui/catalog_decode.h) and, when it is larger than it is shown, scaled down
    (runtime/ui/catalog_shrink.h)."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='shrink_'))
        cls.exe = cls.tmp / ('shrink_check.exe' if os.name == 'nt' else 'shrink_check')
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "runtime"}', '-o', str(cls.exe),
                        str(ROOT / 'tests/mod_catalog_shrink_check.c')], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def decode(self, w, h, depth, color, rows, extra=b'', said=None):
        """A PNG's size as the catalog reads it, its first and last texel, and the largest buffer that grew; said: the
        length its data chunk claims."""
        def chunk(kind, data, length=None):
            return struct.pack('>I', len(data) if length is None else length) + kind + data + \
                struct.pack('>I', zlib.crc32(kind + data))
        f = self.tmp / 'p.png'
        f.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, color, 0, 0, self.interlace)) +
                      extra + b''.join(chunk(b'IDAT', p, said) for p in rows) + chunk(b'IEND', b''))
        out = subprocess.run([str(self.exe), 'decode', str(f)], capture_output=True, text=True, check=True).stdout.split()
        return (int(out[1]), int(out[2])), out[3:-1], int(out[-1]), f.stat().st_size

    interlace = 0

    def test_every_kind_of_png_is_read(self):
        """Every depth and color type, plain and interlaced, down to one texel: the bound on what a picture may unpack to
        must refuse none of them."""
        channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
        palette = struct.pack('>I', 3) + b'PLTE' + b'\xff\xff\xff' + struct.pack('>I', zlib.crc32(b'PLTE\xff\xff\xff'))
        passes = ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2))
        for color, depths in ((0, (1, 2, 4, 8, 16)), (2, (8, 16)), (3, (1, 2, 4, 8)), (4, (8, 16)), (6, (8, 16))):
            for depth in depths:
                for w, h in ((1, 1), (1, 4096), (4096, 1), (8, 700), (33, 9), (1280, 720)):
                    for self.interlace in (0, 1):
                        with self.subTest(color=color, depth=depth, size=(w, h), interlace=self.interlace):
                            fill = b'\x00' if color == 3 else b'\xff'
                            parts = [((w - x + dx - 1) // dx, (h - y + dy - 1) // dy) for x, y, dx, dy in passes] \
                                if self.interlace else [(w, h)]
                            raw = b''.join((b'\x00' + fill * ((pw * depth * channels[color] + 7) // 8)) * ph
                                           for pw, ph in parts if pw and ph)
                            z = zlib.compress(raw)
                            size, texels, _, _ = self.decode(w, h, depth, color, [z[i:i + 700] for i in range(0, len(z), 700)],
                                                             palette if color == 3 else b'')
                            self.assertEqual((size, texels), ((w, h), ['ffffffff', 'ffffffff']))
        self.interlace = 0

    def test_a_picture_unpacks_to_its_own_size(self):
        """What a file unpacks to, or says it holds, had no limit but memory: 291 KB of a 16 x 9 picture took 298 MB."""
        size, _, grown, n = self.decode(16, 9, 8, 6, [zlib.compress(bytes(64 << 20), 9)])
        self.assertEqual(size, (0, 0))
        self.assertLess(grown, 2 * n + 16384)
        size, _, grown, _ = self.decode(16, 9, 8, 6, [zlib.compress(bytes(9 * 65))], said=1 << 30)
        self.assertEqual(size, (0, 0))
        self.assertLess(grown, 1 << 20)

    def test_scaled_from_its_own_texels(self):
        """A picture thinner than the factor was read past its last row or column: 4096 x 1 crashed the game."""
        for w, h, max_w, max_h, nw, nh in (
                (1920, 1080, 1280, 720, 960, 540), (1280, 720, 1280, 720, 1280, 720), (4096, 4096, 640, 360, 341, 341),
                (4096, 1, 640, 360, 585, 1), (1, 4096, 640, 360, 1, 341), (4096, 5, 1280, 720, 1024, 1),
                (3, 2000, 640, 360, 1, 333), (1281, 1, 1280, 720, 640, 1), (2, 4095, 1280, 720, 1, 682)):
            with self.subTest(f'{w} x {h} into {max_w} x {max_h}'):
                out = subprocess.run([str(self.exe), 'shrink', *map(str, (w, h, max_w, max_h))], capture_output=True,
                                     text=True, check=True).stdout.split()
                self.assertEqual(out, ['shrink', str(nw), str(nh), '1'])


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class RemoteTest(unittest.TestCase):
    """Available cards' pictures: the index URLs by id, the fetch path the picture thread splits (cache file named after a
    hash of the URL, the URL after the bar)."""

    def bound(self, exe, folder):
        """The folder's size: the pictures fetched longest ago go after a download, and only files the cache named."""
        folder.mkdir()
        new = f'{0xe:016x}.img'

        def fetch(limit, ages):
            for name, age in ages.items():   # 5 bytes each, that many days old
                (folder / name).write_bytes(b'12345')
                os.utime(folder / name, (1_700_000_000 - age * 86400,) * 2)
            (folder / new).unlink(missing_ok=True)
            out = subprocess.run([str(exe), 'bound', str(limit), str(folder / new)], capture_output=True, text=True, check=True).stdout
            self.assertEqual(out.strip(), 'bound|ok|first|0|1')
            return {p.name for p in folder.iterdir()} - {new}

        ours = {f'{1:016x}.img': 4, f'{2:016x}.img': 9, f'{3:016x}.img.part': 7, f'{4:016x}.img': 1}
        others = {'notes.txt': 99, f'{5:016x}.png': 99, f'{6:015x}.img': 99, f'{7:017x}.img': 99, f'{8:016X}'.replace('0', 'G') + '.img': 99}
        (folder / f'{9:016x}.img').mkdir()   # a folder of that name is not one of its files
        rest = set(others) | {f'{9:016x}.img'}
        self.assertEqual(fetch(25, {**ours, **others}), set(ours) | rest)   # 25 bytes with the new one: it fits
        self.assertEqual(fetch(15, ours), {f'{1:016x}.img', f'{4:016x}.img'} | rest)
        self.assertEqual(fetch(1, ours), rest)   # the new one stays in any case

    def test_remote_paths(self):
        rt = ROOT / 'runtime'
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            ext = '.exe' if os.name == 'nt' else ''
            plat = 'win32' if os.name == 'nt' else 'linux'
            libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
            stub = []
            if os.name != 'nt':   # linux.c's one SDL call, as tests/mod_catalog_card_test.py does it
                sdl = out / 'sdl'
                (sdl / 'SDL3').mkdir(parents=True)
                (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
                    '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
                (sdl / 'sdl_stub.c').write_text(
                    '#include <SDL3/SDL_clipboard.h>\nbool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
                stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
            exe = out / ('remote_check' + ext)
            subprocess.run([clang(), '-O1', '-std=gnu17', '-Wall', '-Wextra', '-Wno-missing-field-initializers',
                            '-Wno-sign-compare', f'-I{rt}', f'-I{rt / "platform"}', *stub,
                            str(ROOT / 'tests/mod_catalog_remote_check.c'), str(rt / 'mod_catalog_remote.c'),
                            str(rt / 'sha256.c'), *(['-D__builtin_cpu_supports(feature)=0'] if os.name != 'nt' else []),
                            str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs, '-o', str(exe)],
                           check=True)
            lines = subprocess.run([str(exe)], capture_output=True, text=True, check=True, cwd=tmp).stdout.splitlines()
            fetched = subprocess.run([str(exe), 'fetch', str(out / 'cache.img')], capture_output=True, text=True,
                                     check=True).stdout.splitlines()
            self.bound(exe, out / 'cache')
        got = {l.split()[1]: l.split()[2:] for l in lines if l.startswith('path ')}
        self.assertEqual(got['remote-cover.jpg'][:2], ['1', '1'])
        self.assertEqual(got['remote-cover.jpg'][3], 'https://example.org/cover.jpg')
        self.assertTrue(got['remote-cover.jpg'][2].endswith('.img'))
        self.assertEqual(got['remote-1.jpg'][3], 'https://example.org/a.jpg')
        self.assertEqual(got['remote-2.jpg'][3], 'https://example.org/b.png')
        self.assertNotEqual(got['remote-1.jpg'][2], got['remote-2.jpg'][2])   # one cache file per URL
        self.assertEqual(got['remote-3.jpg'][0], '0')
        self.assertEqual(got['card/cover.jpg'][0], '0')
        self.assertEqual(got['remote-cover.jpg'][4:], ['3', 'cc'])   # what the file must be
        self.assertEqual(got['remote-2.jpg'][4:], ['2', 'bb'])
        # only the file the library lists is kept: nothing of a failed or wrong download is left under either name, a
        # right one is not fetched again, and a replaced picture or a bad file of an earlier build is
        no = 'it is not the file the library lists: size or SHA-256 differ'
        self.assertEqual(fetched, [
            'stopped|the download was stopped|-|0|0', 'offline|offline|-|0|1', f'other-bytes|{no}|-|0|2', f'cut|{no}|-|0|3',
            'longer|the file is larger than the library says|-|0|4', 'over-the-limit|it is larger than the catalog shows|-|0|4',
            'right|ok|first|0|5', 'kept|ok|first|0|5', 'replaced-offline|offline|first|0|6', 'replaced|ok|again|0|7',
            'bad-cache|ok|again|0|8'])
        self.assertIn('bare 0', lines)
        self.assertIn('none 0', lines)
        self.assertIn('again 1 0', lines)


if __name__ == '__main__':
    unittest.main()
