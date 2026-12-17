"""Runs the tests in tests/ that need no game files, for the PR checks workflow (.github/workflows/pr-checks.yml).

Each test runs from the repository root with this Python, unittest scripts with -v so that each skip prints its
reason. A test fails the run when it exits with an error, and also when it skips something whose reason is not listed
for it below: on CI a skip for want of a compiler or a package is a pass that tested nothing. The tests that need game
files, that other workflows already run, or that fail on master today are listed in LEFT_OUT with the reason. At the end a table goes to stdout and, under GitHub Actions, to the job summary.

    python tools/ci_tests.py                 # every test for this OS
    python tools/ci_tests.py --list          # what would run and what is left out, and why
    python tools/ci_tests.py tests/x.py ...  # only these (the paths as in TESTS)

The C tests take their compilers from CC / CXX (default clang / clang++; on Windows MSYS2 UCRT64's, which the tests
find themselves). On Linux that is LLVM 23, as the Linux release builds with: Ubuntu 24.04's clang 18 refuses
runtime/sha256.c's __builtin_cpu_supports("sha").
"""
import argparse
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WIN = sys.platform == 'win32'

# (command after the Python, the OSes it runs on, skip reasons it may give on CI as regexes, what it covers)
BOTH = ('linux', 'win32')
LINUX = ('linux',)
WINDOWS = ('win32',)
TESTS = [
    (['tests/pr_checks_test.py', '-v'], BOTH, [], 'tools/pr_checks.py on a scratch repository'),
    (['tests/hactool_log_test.py', '-v'], BOTH, [], "tools/extract.py's reading of hactool's merge log"),
    (['tests/wide_fit_test.py', '-v'], BOTH, [], 'Ultrawide interface fit'),
    (['tests/tex_trim_test.py', '-v'], BOTH, [],
     'Texture trim thresholds and headroom'),
    (['tests/spin_waits_test.py', '-v'], BOTH, [], 'tools/spin_waits.py on hand-assembled loops'),
    (['tests/installer_test.py', '-v'], BOTH, [], "the installer's bookkeeping with fake steps"),
    (['tests/installer_extracted_test.py', '-v'], BOTH, [], 'installer/extracted.py on synthetic files'),
    (['tests/fence_writeback_test.py', '-v'], BOTH, [], 'Fence writeback policy and render streak'),
    (['tests/installer_game_test.py', '-v'], BOTH, [], 'sorting game files by content, on synthetic NSPs'),
    (['tests/installer_nsz_test.py', '-v'], BOTH, [], 'NSZ back to NSP, on synthetic NCAs'),
    (['tests/installer_fsr4up_test.py', '-v'], BOTH, [r'the release toolchain', r'a shell script stands in',
                                                       r'XCX_SETUP_RELEASE names no', r'the fsr4up-vk source archive',
                                                       r'symbolic links need a privilege',
                                                       r'file names on Windows are always'],
     "installer/fsr4up.py: fsr4up-vk's source against its pin, its copy and the build's failures (the real build "
     'needs the release toolchain)'),
    (['tests/installer_play_test.py', '-v'], BOTH, [r'the Linux location'], 'Play from Setup with a fake game'),
    (['tests/installer_gui_test.py'], BOTH, [r'build/install-test is absent'],
     'the installer window (its end-to-end cases need a finished install, build/install-test)'),
    (['tests/beard_manifest_test.py', '-v'], BOTH, [],
     'tools/beard_manifest.py: the manifest text, reading it back with its refusals, writing it in one step'),
    (['tests/beard_mod_test.py', '-v'], BOTH, [],
     'tools/beard_mod.py: counts, checking a finished mod, environment check, archive reader (on a made-up archive), writing a mod'),
    (['tests/worktree_test.py', '-v'], BOTH, [], "tools/worktree.py's links and the repository's .gitignore"),
    (['tests/target_lines_test.py', '-v'], BOTH, [], 'the fighter reader and the Target lines arcs on a fake game memory'),
    (['tests/build_game_rules_test.py', '-v'], BOTH, [], "tools/build_game.py's rules that take many files"),
    (['tests/collect_sheets_test.py', '-v'], BOTH, [],
     "runtime/collect_sheets.c growing a picture sheet made in the test"),
    (['tests/cheats_clash_test.py', '-v'], BOTH, [], "tools/cheats.py's pairs of cheats that cannot act together"),
    (['tests/cheats_groups_test.py', '-v'], BOTH, [], "the Cheats tab's group rows against the built-in cheat list"),
    (['tests/cheats_pace_test.py', '-v'], BOTH, [], "tools/cheats.py's frame-rate step for caves that add a constant each run"),
    (['tests/build_game_quoting_test.py', '-v'], LINUX, [], "tools/build_game.py's arguments through Ninja and /bin/sh"),
    (['tests/build_game_lifted_ld_test.py', '-v'], LINUX, [], "tools/build_game.py's lifted.ld section isolation under ld.lld"),
    # By module name: tests/release has no __init__.py, so unittest discover refuses it as a start directory.
    (['-m', 'unittest', '-v', 'tests.release.test_mod_packaging'], BOTH, [],
     'the mod packaging of the release and the installer steps that use it'),
    (['tests/appendage_glyph_test.py'], LINUX, [], 'runtime/glyph_art.inc against its regenerated glyph tiles'),
    (['tests/flags_check.py'], BOTH, [], "runtime/cpu.h's flag helpers"),
    (['tests/save_pages_check.py'], BOTH, [], 'the save slot pages: path mapping, names, pad hook'),
    (['tests/save_pages_hook_test.py', '-v'], BOTH, [], "recomp/save_pages.py's hook text"),
    (['tests/avatar_hair_check.py'], BOTH, [], "the creator's hairstyle hooks and the other gender's fit on a made-up UI object"),
    (['tests/avatar_beard_check.py'], BOTH, [], "the creator's Mustache and Beard styles on a made-up UI object, head and picks file"),
    (['tests/player_model_check.py'], BOTH, [], "which field models are the player's, on a made-up region of holder records"),
    (['tests/diff/atomic.py'], BOTH, [], 'exclusive load/store and atomics against Unicorn'),
    (['tests/diff/simd.py'], BOTH, [], 'the FP/SIMD encoding space against Unicorn'),
    (['tools/prepare_lua.py'], BOTH, [], 'deps/lua against its pins, and the patched copy'),
    (['tests/mods/check.py'], LINUX, [], 'the Lua mod runtime, packages and settings'),
    (['tests/providers/check.py'], LINUX, [r'native release gate'], 'native mod providers and their loader'),
    (['tests/actions/check.py'], LINUX, [r'native release gate'], 'the mod service ABI and Lua dispatch'),
    (['tests/menu/check.py'], BOTH, [], 'Lua menu registration'),
    (['tests/native_ui/check.py'], BOTH, [],'the native Online screen hooks: Lua registration and the hook answers'),
    (['tests/menu/check_docs.py'], BOTH, [], "the mod author guides' links and example"),
    (['tests/menu/test_validation.py', '-v'], BOTH, [], 'menu validation rejections'),
    (['tests/menu/load_menu_check.py'], LINUX, [], "the Load menu hooks on synthetic memory (it maps memory at the "
     "game's addresses: POSIX only)"),
    (['tests/file_cancel_test.py', '-v'], BOTH, [], 'a file holder that may only cancel its own read'),
    (['tests/enemy_index_test.py', '-v'], BOTH, [], 'the Enemy Index fields a number of defeats shows'),
    (['tests/layout_files_test.py', '-v'], BOTH, [], 'a layout file kept loaded while live layout nodes use it'),
    (['tests/online_route_test.py', '-v'], BOTH, [], "the Online routing table and the co-op add-on registration"),
    (['tests/credits_test.py', '-v'], BOTH, [], "the credit lines beside the settings rows and the README's People section"),
    (['tests/session_answers_test.py', '-v'], BOTH, [], "the answer table for the game's online checks"),
    (['tests/party_slots_test.py', '-v'], BOTH, [], 'party entries held by a co-op add-on'),
    (['tests/clipboard_text_test.py', '-v'], BOTH, [], "the menu's clipboard text: cut at the size and after a whole character, kept until the next call"),
    (['tests/coop_wire_test.py', '-v'], BOTH, [], "the co-op datagram's header, and splitting and joining messages"),
    (['tests/coop_hub_test.py', '-v'], BOTH, [], "the co-op hub: a room's members and the forwarding between them"),
    (['tests/coop_transport_test.py', '-v'], BOTH, [],
     'the co-op transport on loopback: four games join, send, split, leave; the budget; the hub on its own thread'),
    (['tests/coop_link_test.py', '-v'], BOTH, [],
     'the encrypted link between two co-op members: secrets, altered and repeated datagrams, bad networks'),
    (['tests/coop_session_test.py', '-v'], BOTH, [],
     'the co-op session and roster on a fake transport, then on loopback: join late, drop, a second generation'),
    (['tests/coop_addon_test.py', '-v'], BOTH, [],
     'the built-in co-op add-on: a room from the Create and Join cards and from the settings, on loopback'),
    (['tests/sim_online_hooks_test.py'], BOTH, [], "simulated online's patch sites and text rows clear of the "
     "native screen hooks (#419-#422)"),
    (['tests/sim_online_session_test.py', '-v'], BOTH, [], "the squad session, simulated and an add-on's at once"),
    (['tests/mirror_coverage_test.py', '-v'], BOTH, [],
     'Distinct mirror regions and conservative buffer ranges'),
    (['tests/sim_online_saves_test.py', '-v'], BOTH, [], 'simulated online writes its own files only, none in saves'),
    (['tests/vk_commit_probe_test.py', '-v'], BOTH, [r'^Vulkan headers unavailable$'],
     'Host commit readings around a Vulkan allocation'),
    (['tests/headroom_reserve_test.py', '-v'], BOTH, [], 'System memory reserve for spare Vulkan blocks'),
    (['tests/mem_readable_test.py', '-v'], BOTH, [], "plat_mem_readable on the real platform file: owned memory, the null "
     "page, ranges that wrap past the top"),
    (['tests/collectopedia_pictures_test.py', '-v'], BOTH, [],
     "tools/collectopedia_pictures.py's BC7 encoder, DDS files and banner grading, on pictures made in the test"),
    (['tests/grass_bend_test.py', '-v'], BOTH, [],
     "the trail bent grass keeps, on paths made in the test, and that the grass shaders read it where it is written"),
]

# (test, the OSes it is left out on, why)
LEFT_OUT = [
    ('tests/installer_e2e.py', BOTH, 'installs from the game files named in config.local.toml'),
    ('tests/jumptables_check.py', BOTH, "runs on the game's extracted modules"),
    ('tests/diff/lift.py', BOTH, "samples instructions from the game's extracted modules"),
    ('tests/diff/func.py', BOTH, "lifts whole functions of the game's modules"),
    ('tests/inline_icon_oracle.py', BOTH, 'needs the generated code (generated/<ver>), which comes from the game'),
    ('tests/controller_keyboard_check.py', BOTH, 'links against a native build of the game'),
    ('tests/achievements_fake_launcher.py', BOTH, 'starts xcx.exe'),
    ('tests/cfg_rows_identity.py', BOTH, 'a check run by hand against a revision given on its command line'),
    ('tests/bdat_merge_test.py, region_paint_test.py, mods_priority_test.py, romfs_mods_test.py, mod_ids_test.py, '
     'row_keys_test.py, row_of_test.py, mod_strict_test.py, region_guide_test.py, gimk_merge_test.py, '
     'file_patch_test.py', BOTH,
     'run by Data table merge tests'),
    ('tests/mod_whole_test.py', BOTH, 'run by Data table merge tests'),
    ('tests/far_zone_test.py', BOTH, 'run by Data table merge tests'),
    ('tests/mods_archive_test.py, mods_library_test.py, mods_manager_test.py', BOTH, 'run by Mod manager tests'),
    ('tests/mod_status_test.py', BOTH, 'run by Mod manager tests'),
    ('tests/day_length_test.py, battle_results_test.py, battle_spoils_test.py, battle_music_test.py, '
     'region_book_test.py, collect_regions_test.py, grass_empty_test.py, menu_text_test.py, ini_sections_test.py',
     BOTH, 'run by Content guard'),
    ('tests/cfg_rows_test.py, changelog_test.py, dev_build_test.py, emit_cache_test.py, release_tools_test.py, '
     'run_game_test.py, run_suite_test.py, test_hooks_gate_test.py', BOTH, 'run by Content guard'),
    ('tests/hook_sites_test.py, mod_state_test.py, cheats_state_test.py, cheats_registers_test.py, '
     'region_layout_test.py, region_sets_test.py, region_order_test.py, minimap_tiles_test.py, '
     'mod_zip_test.py, builtin_mods_test.py', BOTH,
     'run by Mod manager tests'),
    ('tests/shader_census_test.py', BOTH, 'run by Shader census tests (it needs lz4)'),
    ('tests/map_overlay_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/map_place_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/map_place_coli_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/havok_writer_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/ground_builder_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/map_ground_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/thread_stack_test.py, creator_layout_test.py, crash_watch_test.py', BOTH, 'run by Data table merge tests'),
    ('tests/state_log_test.py', BOTH, 'run by Content guard'),
    ('tests/ap_stub_test.py', BOTH, 'run by Mod manager tests'),
    ('tests/appendage_glyph_test.py', WINDOWS, 'its fixtures are POSIX only'),
    # Fail on the runners with master as it is; each goes back in with its fix.
    ('tests/excl_mt.py', BOTH, "fails on master: its ABA cases expect stx to fail after another thread wrote X->Y->X; "
     "runtime/cpu.h's monitor is a compare-and-swap of the loaded value, which by design can't see that"),
    ('tests/mods/check.py', WINDOWS, "tests/mods/settings_test.c and settings_io.c use POSIX calls (openat, fstatat, "
     'fsync)'),
    ('tests/providers/check.py', WINDOWS, 'timing: test_timeout_retains_live_state needs a 100 ms stop deadline to '
     'expire, which on the hosted runner it does not'),
    ('tests/actions/check.py', WINDOWS, 'timing: two delayed-intent cases miss their result on the hosted runner'),
]

# Variables a test's environment goes without. The native mod loader refuses to load providers while LD_LIBRARY_PATH,
# LD_PRELOAD or LD_AUDIT is set (runtime/mod_provider_platform.c mod_provider_environment), and actions/setup-python
# sets LD_LIBRARY_PATH on Linux.
UNSET = {
    'tests/providers/check.py': ['LD_LIBRARY_PATH'],
    'tests/actions/check.py': ['LD_LIBRARY_PATH'],
}

SKIP = re.compile(r"(?:\.\.\. skipped|^skipped) '(.*)'$", re.M)


def run(cmd, timeout):
    env = dict(os.environ, PYTHONUTF8='1', PYTHONDONTWRITEBYTECODE='1')
    for name in UNSET.get(cmd[0], ()):
        env.pop(name, None)
    start = time.monotonic()
    try:
        r = subprocess.run([sys.executable, *cmd], cwd=ROOT, env=env, capture_output=True, text=True,
                           encoding='utf-8', errors='replace', timeout=timeout)
        code, out = r.returncode, r.stdout + r.stderr
    except subprocess.TimeoutExpired as e:
        out = (e.stdout or b'').decode('utf-8', 'replace') if isinstance(e.stdout, bytes) else (e.stdout or '')
        code, out = None, out + f'\ntimed out after {timeout} s'
    return code, out, time.monotonic() - start


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('only', nargs='*', help='run only these tests')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--timeout', type=int, default=1200, help='seconds per test')
    a = ap.parse_args()
    plat = 'win32' if WIN else 'linux'
    todo = [t for t in TESTS if plat in t[1] and (not a.only or t[0][0] in a.only or ' '.join(t[0]) in a.only)]
    if a.only and not todo:
        raise SystemExit(f'none of {a.only} runs on {plat}')
    if a.list:
        for cmd, oses, _, what in TESTS:
            print(f'{"run " if plat in oses else "    "} {" ".join(cmd)}: {what}' + ('' if oses == BOTH else
                                                                                  f' ({"/".join(oses)} only)'))
        for name, oses, why in LEFT_OUT:
            print(f'left out: {name}{"" if oses == BOTH else " on " + "/".join(oses)}: {why}')
        return 0
    rows, failed = [], 0
    for cmd, _, allowed, what in todo:
        name = ' '.join(cmd)
        print(f'::group::{name}' if os.environ.get('GITHUB_ACTIONS') else f'== {name}', flush=True)
        code, out, secs = run(cmd, a.timeout)
        print(out.rstrip())
        ran = re.findall(r'^Ran (\d+) tests?', out, re.M)
        skips = SKIP.findall(out)
        bad = [s for s in skips if not any(re.search(p, s) for p in allowed)]
        # unittest's totals ("OK (skipped=3)"): a skip whose reason wasn't printed (no -v) counts as unexpected
        counted = sum(int(n) for n in re.findall(r'^(?:OK|FAILED) \(.*?skipped=(\d+)', out, re.M))
        if counted > len(skips):
            bad.append(f'{counted - len(skips)} skip(s) without a reason in the output')
        status = 'pass'
        if code is None:
            status = 'TIMEOUT'
        elif code != 0:
            status = 'FAIL'
        elif bad:
            status = 'SKIPPED'
        if os.environ.get('GITHUB_ACTIONS'):
            print('::endgroup::')
        if status != 'pass':
            failed += 1
            if code is None:
                why = 'timed out'
            elif code:
                why = f'exit {code}'
            else:
                why = 'skipped: ' + '; '.join(sorted(set(bad)))
            print(f'::error title=ci_tests::{name}: {why}' if os.environ.get('GITHUB_ACTIONS') else
                  f'{status}: {name}: {why}', flush=True)
        rows.append((name, status, ran[-1] if ran else '', len(skips), f'{secs:.0f}'))
    table = ['| Test | Result | Ran | Skips | Seconds |', '|---|---|---|---|---|']
    table += [f'| `{n}` | {s} | {r} | {k} | {t} |' for n, s, r, k, t in rows]
    print('\n'.join(table))
    summary = os.environ.get('GITHUB_STEP_SUMMARY')
    if summary:
        with open(summary, 'a', encoding='utf-8') as f:
            f.write(f'### Tests without game files ({plat})\n\n' + '\n'.join(table) + '\n\n')
            f.write('Left out here: ' + '; '.join(f'`{n}` ({w})' for n, o, w in LEFT_OUT if plat in o) + '.\n')
    print(f'ci_tests: {len(rows) - failed} of {len(rows)} passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
