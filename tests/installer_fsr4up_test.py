"""installer/fsr4up.py: fsr4up-vk's source in third_party/ against its pin, copying it safely, failures as OSError,
and (when the release toolchain and AMD's pinned DLL are on this machine) the real build; XCX_SETUP_RELEASE=<unpacked
Linux setup release> also builds with that release's own tools and trimmed sysroot. No network.

Run: python tests/installer_fsr4up_test.py
"""
import os
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import fsr4up  # noqa: E402

# tools/make_release_linux.py's work and download folders: the LLVM release, the sniper sysroot, the Vulkan headers.
# AMD's DLL is not fetched by any tool: put it in RELEASE_DL by hand to run the real build. fsr4up-vk's source archive
# at the pinned commit, also put there by hand, lets SourceTest compare it with the folder.
RELEASE_WORK = ROOT / 'toolchain' / 'release-work'
RELEASE_DL = ROOT / 'toolchain' / 'release-dl'
AMD_DLL = RELEASE_DL / 'amd_fidelityfx_upscaler_vk.dll'
ARCHIVE = RELEASE_DL / f'{fsr4up.FSR4UP_COMMIT}.tar.gz'
SOURCE = ROOT.joinpath(*fsr4up.FSR4UP_DIR.parts)
CXX = RELEASE_WORK / 'llvm-linux' / 'bin' / 'clang++'
SYSROOT = RELEASE_WORK / 'sniper'
VK_INCLUDE = RELEASE_WORK / 'vulkan-headers' / 'include'

# A stand-in for fsr4up-vk's tools/setup.py: writes the two files the build reads
FAKE_SETUP = b"""import sys
out = sys.argv[sys.argv.index('--out') + 1]
open(out + '/assets.bin', 'wb').write(b'x')
open(out + '/assets_gen.h', 'w').write('')
"""


def make_source(folder, files):
    """A stand-in source folder: {relative name: bytes}."""
    for name, data in files.items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)
    return folder


class SourceTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def test_the_folder_is_the_pinned_one(self):
        self.assertEqual(fsr4up.tree_sha256(SOURCE), fsr4up.FSR4UP_TREE_SHA256)
        for name in fsr4up.LICENSE_FILES:
            self.assertTrue((SOURCE / name).is_file(), name)

    @unittest.skipUnless(ARCHIVE.is_file(), 'the fsr4up-vk source archive at the pinned commit is not in '
                         'toolchain/release-dl (put it there by hand to compare)')
    def test_the_folder_is_the_upstream_archive(self):
        # Every file of the archive, its top folder left out, and nothing else
        top = f'fsr4up-vk-{fsr4up.FSR4UP_COMMIT}/'
        with tarfile.open(ARCHIVE) as tar:
            files = {m.name[len(top):]: tar.extractfile(m).read() for m in tar if m.isfile()}
        self.assertEqual(fsr4up.tree_sha256(make_source(self.tmp / 'a', files)), fsr4up.FSR4UP_TREE_SHA256)

    def test_the_hash_names_each_file_and_its_place(self):
        base = fsr4up.tree_sha256(make_source(self.tmp / 'a', {'src/x.cpp': b'int x;', 'LICENSE': b'MIT'}))
        self.assertEqual(fsr4up.tree_sha256(make_source(self.tmp / 'b', {'LICENSE': b'MIT', 'src/x.cpp': b'int x;'})),
                         base)
        for i, files in enumerate(({'src/x.cpp': b'int y;', 'LICENSE': b'MIT'},
                                   {'x.cpp': b'int x;', 'LICENSE': b'MIT'},
                                   {'src/x.cpp': b'int x;'},
                                   {'src/x.cpp': b'int x;', 'LICENSE': b'MIT', 'extra': b''})):
            with self.subTest(files=files):
                self.assertNotEqual(fsr4up.tree_sha256(make_source(self.tmp / f'c{i}', files)), base)

    def test_copy_takes_files_and_folders(self):
        src = make_source(self.tmp / 'src', {'src/x.cpp': b'int x;', 'LICENSE': b'MIT'})
        (src / 'empty').mkdir()
        fsr4up.copy_source(src, self.tmp / 'out')
        self.assertEqual((self.tmp / 'out' / 'src' / 'x.cpp').read_bytes(), b'int x;')
        self.assertTrue((self.tmp / 'out' / 'empty').is_dir())
        self.assertEqual(fsr4up.tree_sha256(self.tmp / 'out'), fsr4up.tree_sha256(src))

    @unittest.skipIf(sys.platform == 'win32', 'symbolic links need a privilege on Windows')
    def test_a_link_fails(self):
        src = make_source(self.tmp / 'src', {'LICENSE': b'MIT'})
        (src / 'link').symlink_to(self.tmp / 'elsewhere')
        with self.assertRaises(OSError):
            fsr4up.copy_source(src, self.tmp / 'out')


class BuildFailureTest(unittest.TestCase):
    """build() with a stand-in source and tools: each failure is an OSError and nothing lands in out_dir."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)
        self.source = make_source(self.tmp / 'fsr4up-vk', {
            'tools/setup.py': FAKE_SETUP, 'src/fsr4up.cpp': b'', 'src/assets.S': b''})
        self.dll = self.tmp / 'amd.dll'
        self.dll.write_bytes(b'MZ')
        self.vk = self.tmp / 'vk'
        (self.vk / 'vulkan').mkdir(parents=True)
        (self.vk / 'vulkan' / 'vulkan.h').write_text('')
        self.lines = []
        self.pin = mock.patch.object(fsr4up, 'FSR4UP_TREE_SHA256', fsr4up.tree_sha256(self.source))
        self.pin.start()

    def tearDown(self):
        self.pin.stop()
        self._tmp.cleanup()

    def build(self, cxx, source=None):
        return fsr4up.build(self.dll, source or self.source, self.tmp / 'work', self.tmp / 'out', cxx=cxx,
                            sysroot=self.tmp, vk_include=self.vk, python=Path(sys.executable), log=self.lines.append)

    def fake_cxx(self, script):
        p = self.tmp / 'clang++'
        p.write_text('#!/bin/sh\n' + script)
        p.chmod(0o755)
        return p

    @unittest.skipIf(sys.platform == 'win32', 'a shell script stands in for clang++')
    def test_compiler_failure(self):
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx('echo "fsr4up.cpp:1: error: no <cstdarg>"; exit 1\n'))
        self.assertIn('clang++ failed (exit code 1)', str(e.exception))
        self.assertIn('cstdarg', str(e.exception))
        self.assertTrue(any('error: no <cstdarg>' in line for line in self.lines))   # the tool's output is logged
        self.assertFalse((self.tmp / 'out').exists())

    @unittest.skipIf(sys.platform == 'win32', 'a shell script stands in for clang++')
    def test_missing_header_is_named(self):   # clang's own words for a header the sysroot does not have
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx("echo \"fsr4up.cpp:38:10: fatal error: 'cstdarg' file not found\"; exit 1\n"))
        self.assertTrue(str(e.exception).startswith("the setup's sysroot lacks cstdarg"), str(e.exception))

    @unittest.skipIf(sys.platform == 'win32', 'a shell script stands in for clang++')
    def test_wrong_library_is_refused(self):
        # a "compiler" whose output is not the library: the ELF check refuses it
        cxx = self.fake_cxx('for a; do prev="$o"; o="$a"; [ "$prev" = -o ] && out="$a"; done\n'
                            'printf "not an elf" > "$out"\n')
        with self.assertRaises(OSError) as e:
            self.build(cxx)
        self.assertIn('not a 64-bit little-endian ELF', str(e.exception))
        self.assertFalse((self.tmp / 'out' / fsr4up.FSR4UP_SO).exists())

    @unittest.skipIf(sys.platform == 'win32', 'a shell script stands in for clang++')
    def test_no_path_in_a_comma_split_argument(self):
        # clang splits -Wa, and -Wl, arguments at commas, and the work folder may be under an install path that holds
        # one ("/run/media/deck/SD, 1TB/XCX"): every path must reach the tools whole
        args = self.tmp / 'args'
        cxx = self.fake_cxx(f'for a; do printf "%s\\n" "$a" >> "{args}"; done\n'
                            'for a; do prev="$o"; o="$a"; [ "$prev" = -o ] && out="$a"; done\n'
                            'printf "not an elf" > "$out"\n')
        self.tmp = self.tmp / 'SD, 1TB'
        self.tmp.mkdir()
        with self.assertRaises(OSError) as e:   # the stand-in's output is no library; the arguments are what counts
            self.build(cxx)
        self.assertIn('not a 64-bit little-endian ELF', str(e.exception))
        lines = args.read_text().splitlines()
        self.assertIn('--version-script=' + str(self.tmp / 'work' / 'obj' / 'exports.map'), lines)
        self.assertIn('-I' + str(self.tmp / 'work' / 'gen'), lines)
        split = [a for a in lines if a.startswith(('-Wa,', '-Wl,', '-Wp,')) and ('/' in a or '\\' in a)]
        self.assertEqual(split, [])

    def test_other_source_is_refused(self):
        with self.assertRaises(OSError) as e:
            self.build(self.tmp / 'missing-clang++')
        self.assertIn('clang++ is missing', str(e.exception))
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx('exit 0\n'), source=self.tmp / 'missing')
        self.assertIn('the fsr4up-vk source is missing', str(e.exception))
        (self.source / 'src' / 'fsr4up.cpp').write_bytes(b'// changed')
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx('exit 0\n'))
        self.assertIn('its files differ', str(e.exception))
        self.assertFalse((self.tmp / 'out').exists())

    @unittest.skipIf(sys.platform == 'win32', 'file names on Windows are always Unicode')
    def test_a_file_name_that_is_not_utf8_is_refused_not_a_crash(self):
        # Linux keeps such a name as surrogate escapes: the hash takes its bytes, the build refuses the source with an
        # OSError (the step warns and retries), and no UnicodeEncodeError reaches the runner
        name = os.fsdecode(b'\xff')
        before = fsr4up.tree_sha256(self.source)
        (self.source / name).write_bytes(b'')
        self.assertNotEqual(fsr4up.tree_sha256(self.source), before)
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx('exit 0\n'))
        self.assertIn('its files differ', str(e.exception))


@unittest.skipUnless(all(p.exists() for p in (AMD_DLL, CXX, SYSROOT, VK_INCLUDE)),
                     'the release toolchain (toolchain/release-work: tools/make_release_linux.py makes it) or '
                     'the pinned input is absent (toolchain/release-dl: the AMD upscaler DLL of installer/steps.py '
                     'FFX_PINS, named as fetched)')
class RealBuildTest(unittest.TestCase):
    def test_build_exports_the_ffx_api_and_needs_glibc_alone(self):
        self.check_build(CXX, SYSROOT, VK_INCLUDE, Path(sys.executable))

    def test_build_under_a_folder_with_a_comma(self):   # the install folder may be "/run/media/deck/SD, 1TB/XCX"
        self.check_build(CXX, SYSROOT, VK_INCLUDE, Path(sys.executable), folder='SD, 1TB')

    @unittest.skipUnless(os.environ.get('XCX_SETUP_RELEASE'),
                         'XCX_SETUP_RELEASE names no unpacked Linux setup release folder')
    def test_build_with_a_release_folders_tools(self):
        # The release's own clang++, Python, Vulkan headers and sysroot: the sysroot is trimmed to what a build reads
        # (tools/make_release_linux.py used_sysroot_files), so this is the test that finds a header it left out
        from installer.layout import release_layout
        lay = release_layout(Path(os.environ['XCX_SETUP_RELEASE']).resolve())
        self.check_build(lay.llvm / 'bin' / 'clang++', lay.sysroot, lay.deps / 'include', lay.python)

    def check_build(self, cxx, sysroot, vk_include, python, folder=''):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp) / folder
            tmp.mkdir(exist_ok=True)
            lines = []
            so = fsr4up.build(AMD_DLL, SOURCE, Path(tmp) / 'work', Path(tmp) / 'out', cxx=cxx, sysroot=sysroot,
                              vk_include=vk_include, python=python, log=lines.append)
            self.assertEqual(so, Path(tmp) / 'out' / fsr4up.FSR4UP_SO)
            needed, exported = fsr4up.elf_dynamic(so)
            self.assertEqual(exported, fsr4up.FFX_EXPORTS)
            self.assertLessEqual(needed, fsr4up.NEEDED_OK)
            self.assertEqual(sorted(p.name for p in (Path(tmp) / 'out').iterdir()), [fsr4up.FSR4UP_SO])
            for name in fsr4up.LICENSE_FILES:
                self.assertTrue((Path(tmp) / 'work' / 'src' / name).is_file(), name)


if __name__ == '__main__':
    unittest.main()
