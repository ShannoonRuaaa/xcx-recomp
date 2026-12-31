"""Runs the tests in tests/ that need no game files, for the PR checks workflow (.github/workflows/pr-checks.yml).

Each test runs from the repository root with this Python, unittest scripts with -v so that each skip prints its
reason. A test fails the run when it exits with an error, and also when it skips something whose reason is not listed
for it below: on CI a skip for want of a compiler or a package is a pass that tested nothing. The tests that need game
files, that other workflows already run, or that fail on master today are listed in LEFT_OUT with the reason. At the end a table goes to stdout and, under GitHub Actions, to the job summary.

The long tests in TOGETHER run first, several at once (--jobs). Every other test then runs with nothing beside it, one
after the other in the order of TESTS. A test's output is printed when it ends.

    python tools/ci_tests.py                 # every test for this OS
    python tools/ci_tests.py --list          # what would run and what is left out, and why
    python tools/ci_tests.py tests/x.py ...  # only these (the paths as in TESTS)
    python tools/ci_tests.py --jobs 1        # one at a time
    python tools/ci_tests.py --part together # only the tests in TOGETHER; --part alone: only the others
    python tools/ci_tests.py --part alone --shard 2/3   # the second of three shares of the others, one per runner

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
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WIN = sys.platform == 'win32'

# (command after the Python, the OSes it runs on, skip reasons it may give on CI as regexes, what it covers)
BOTH = ('linux', 'win32')
LINUX = ('linux',)
WINDOWS = ('win32',)
TESTS = [
    (['tests/pr_checks_test.py', '-v'], BOTH, [], 'tools/pr_checks.py on a scratch repository'),
    (['tests/ci_tests_test.py', '-v'], BOTH, [], 'which tests this script runs at the same time'),
    (['tests/wide_fit_test.py', '-v'], BOTH, [], 'Ultrawide interface fit'),
    (['tests/shader_outputs_test.py', '-v'], BOTH, [], 'Read packed shader outputs and reject damaged pairs'),
    (['tests/tex_trim_test.py', '-v'], BOTH, [],
     'Texture trim thresholds and headroom'),
    (['tests/spin_waits_test.py', '-v'], BOTH, [], 'tools/spin_waits.py on hand-assembled loops'),
    (['tests/savegen_state_test.py', '-v'], BOTH, [], 'the save generator on invented tables'),
    (['tests/savegen_missions_test.py', '-v'], BOTH, [], 'a mission in progress on invented tables, names and scripts'),
    (['tests/savegen_points_test.py', '-v'], BOTH, [], 'the points inside a chapter on invented tables and scripts'),
    (['tests/savegen_learn_test.py', '-v'], BOTH, [], 'what the story scenes leave in a save, on invented scripts'),
    (['tests/savegen_held_test.py', '-v'], BOTH, [], 'the values real saves hold after each chapter, on invented tables'),
    (['tests/savegen_cleared_test.py', '-v'], BOTH, [], 'the cleared game after chapter 13, on invented tables'),
    (['tests/savegen_relations_test.py', '-v'], BOTH, [], 'talks played, people met, the Affinity Chart, on invented scripts'),
    (['tests/savegen_world_test.py', '-v'], BOTH, [], 'the map of a made save on invented tables'),
    (['tests/savegen_visited_test.py', '-v'], BOTH, [], 'where finished missions took the player, on invented tables'),
    (['tests/savegen_enemies_test.py', '-v'], BOTH, [], 'finding enemies on invented tables and placement files'),
    (['tests/savegen_accepted_test.py', '-v'], BOTH, [], 'the accepted missions ahead of the long blocks of a state'),
    (['tests/savegen_classes_test.py', '-v'], BOTH, [], 'what a class teaches by rank on invented tables'),
    (['tests/savegen_compare_test.py', '-v'], BOTH, [], 'a made save read back and checked against what was asked'),
    (['tests/hide_malware_comments_test.py', '-v'], BOTH, [],
     'tools/hide_malware_comments.py: which comments it hides, its calls to GitHub, what its workflow may do'),
    (['tests/discord_feed_test.py', '-v'], BOTH, [],
     'tools/discord_feed.py: its posts for made-up issues, releases and merges, what its workflow may do'),
    (['tests/installer_test.py', '-v'], BOTH, [], "the installer's bookkeeping with fake steps"),
    (['tests/installer_shortcuts_test.py', '-v'], LINUX, [r'gio is unavailable'], 'Linux game shortcuts'),
    (['tests/installer_update_test.py', '-v'], BOTH, [],
     'updating from the game (installer/update.py) with fake steps: in place, staged, swap and rollback'),
    (['tests/installer_mod_folders_test.py', '-v'], BOTH, [], "our mods' folders put into mods/, repaired and replaced"),
    (['tests/folder_text_test.py', '-v'], BOTH, [], "the texts and the tutorial of a mod's folder"),
    (['tests/ui_pic_mod_test.py', '-v'], BOTH, [r'no Vulkan headers'], "artwork from a mod's folder"),
    (['tests/game_check_test.py', '-v'], BOTH, [], 'the RomFS table reader and the starter of the tool scripts'),
    (['tests/installer_extracted_test.py', '-v'], BOTH, [], 'installer/extracted.py on synthetic files'),
    (['tests/fence_writeback_test.py', '-v'], BOTH, [], 'Fence writeback policy and render streak'),
    (['tests/installer_game_test.py', '-v'], BOTH, [r'holds its files only off Windows'],
     'the game given to Setup, and installs of earlier releases'),
    (['tests/import_game_test.py', '-v'], BOTH, [], 'tools/import_game.py on made-up game folders'),
    (['tests/installer_nup_test.py', '-v'], BOTH, [], '.nup game files read in place, on synthetic packages'),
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
    (['tests/creator_facial_hair_icons_test.py', '-v'], BOTH, [],
     "tools/creator_facial_hair_icons.py: its plans, cut-out, palette PNGs, margin check and the .bc7 files"),
    (['tests/worktree_test.py', '-v'], BOTH, [], "tools/worktree.py's links and the repository's .gitignore"),
    (['tests/target_lines_test.py', '-v'], BOTH, [], 'the fighter reader and the Target Lines arcs on a fake game memory'),
    (['tests/stack_size_test.py', '-v'], BOTH, [], "Bigger Item Stacks: the game's checks and its quantity box, for every item type and count"),
    (['tests/squad_position_test.py', '-v'], BOTH, [],
     "Party AI Positioning: a mod's list of arts, where a member is sent, and how a request of the game's AI is held"),
    (['tests/fight_lab_test.py', '-v'], BOTH, [], 'the plan line lab on a fake game memory (needs clang)'),
    (['tests/build_game_rules_test.py', '-v'], BOTH, [], "tools/build_game.py's rules that take many files"),
    (['tests/build_game_jobs_test.py', '-v'], BOTH, [],
     "tools/build_game.py's parallel compiles from the processors and the installed or free memory"),
    (['tests/collect_sheets_test.py', '-v'], BOTH, [],
     "runtime/collect_sheets.c growing a picture sheet made in the test"),
    (['tests/mod_tutorials_test.py', '-v'], BOTH, [], "when the tutorials of the player's mods open"),
    (['tests/tutorials_test.py', '-v'], BOTH, [],
     "runtime/tutorials.c: our rows in copies of made-up tip tables, the shown marks, the first opening, the pictures"),
    (['tests/cheats_clash_test.py', '-v'], BOTH, [], "tools/cheats.py's pairs of cheats that cannot act together"),
    (['tests/cheats_groups_test.py', '-v'], BOTH, [], "the Cheats tab's group rows against the built-in cheat list"),
    (['tests/cheats_pace_test.py', '-v'], BOTH, [], "tools/cheats.py's frame-rate step for caves that add a constant each run"),
    (['tests/cheats_cave_test.py', '-v'], BOTH, [], "tools/cheats.py's code caves inside main's image, past its code (#681)"),
    (['tests/build_game_quoting_test.py', '-v'], LINUX, [], "tools/build_game.py's arguments through Ninja and /bin/sh"),
    (['tests/build_game_lifted_ld_test.py', '-v'], LINUX, [], "tools/build_game.py's lifted.ld section isolation under ld.lld"),
    # By module name: tests/release has no __init__.py, so unittest discover refuses it as a start directory.
    (['-m', 'unittest', '-v', 'tests.release.test_mod_packaging'], BOTH, [],
     'the mod packaging of the release and the installer steps that use it'),
    (['tests/appendage_glyph_test.py'], LINUX, [], 'runtime/glyph_art.inc against its regenerated glyph tiles'),
    (['tests/flags_check.py'], BOTH, [], "runtime/cpu.h's flag helpers"),
    (['tests/ui_widgets_test.py'], BOTH, [], "shared native layout widget helpers (runtime/ui_widgets.c)"),
    (['tests/save_pages_check.py'], BOTH, [], 'the save slot pages: path mapping, names, pad hook'),
    (['tests/save_pages_hook_test.py', '-v'], BOTH, [], "recomp/save_pages.py's hook text"),
    (['tests/saves_ask_hook_test.py', '-v'], BOTH, [], "recomp/saves_ask.py's hook text"),
    (['tests/saves_need_test.py', '-v'], BOTH, [], "saves that need a mod: mod.json's saves_need, the list in the state "
     'file, a New Game, and which mods run'),
    (['tests/saves_ask_test.py', '-v'], BOTH, [], "saves that need a mod which isn't running: the labels, and the "
     'question before one loads'),
    (['tests/saves_ask_box_test.py', '-v'], BOTH, [], "the box that asks before a save loads without a mod it needs, by pad, without a game"),
    (['tests/tbl_check.py'], BOTH, [], "runtime/simd.h's TBL/TBX against the byte loop"),
    (['tests/fcmp_cond_check.py'], BOTH, [], 'the direct FCMP conditions of recomp/flags.py against the packed flags'),
    (['tests/vlocals_test.py'], BOTH, [], "recomp/vlocals.py's rewrite on made-up functions"),
    (['tests/avatar_hair_check.py'], BOTH, [], "the creator's hairstyle hooks and the other gender's fit on a made-up UI object"),
    (['tests/creator_fit_check.py'], BOTH, [], "the player's own hairstyle and facial hair values and their file"),
    (['tests/creator_modify_check.py'], BOTH, [], "the creator's Modify row and window on a made-up UI object, list and slider"),
    (['tests/avatar_beard_check.py'], BOTH, [], "the creator's Mustache and Beard styles on a made-up UI object, head and picks file"),
    (['tests/player_model_check.py'], BOTH, [], "which field models are the player's, on a made-up region of holder records"),
    (['tests/diff/atomic.py'], BOTH, [], 'exclusive load/store and atomics against Unicorn'),
    (['tests/diff/simd.py'], BOTH, [], 'the FP/SIMD encoding space against Unicorn'),
    (['tests/diff/simd.py', '--v-locals', '8'], BOTH, [], 'the FP/SIMD encoding space through the V-locals accessors'),
    (['tools/prepare_lua.py'], BOTH, [], 'deps/lua against its pins, and the patched copy'),
    (['tests/mods/check.py'], LINUX, [], 'the Lua mod runtime, packages and settings'),
    (['tests/providers/check.py'], LINUX, [r'native release gate'], 'native mod providers and their loader'),
    (['tests/actions/check.py'], LINUX, [r'native release gate'], 'the mod service ABI and Lua dispatch'),
    (['tests/menu/check.py'], BOTH, [], 'Lua menu registration'),
    (['tests/native_ui/check.py'], BOTH, [],'the native Online screen hooks: Lua registration and the hook answers'),
    (['tests/menu/check_docs.py'], BOTH, [], "the mod author guides' links and example"),
    (['tests/menu/test_validation.py', '-v'], BOTH, [], 'menu validation rejections'),
    (['tests/game_menu_test.py', '-v'], BOTH, [], "the test plan's gamemenu lines on a made-up main menu (needs clang)"),
    (['tests/menu/load_menu_check.py'], LINUX, [], "the Load menu hooks on synthetic memory (it maps memory at the "
     "game's addresses: POSIX only)"),
    (['tests/file_cancel_test.py', '-v'], BOTH, [], 'a file holder that may only cancel its own read'),
    (['tests/catalog_feature_battle_test.py', '-v'], BOTH, [], 'Target Lines and Battle Spoils: greyed on other game builds'),
    (['tests/enemy_index_test.py', '-v'], BOTH, [], 'the Enemy Index fields a number of defeats shows'),
    (['tests/layout_files_test.py', '-v'], BOTH, [], 'a layout file kept loaded while live layout nodes use it'),
    (['tests/online_route_test.py', '-v'], BOTH, [], "the Online routing table and the co-op add-on registration"),
    (['tests/credits_test.py', '-v'], BOTH, [], "the credit lines beside the settings rows and the README's People section"),
    (['tests/session_answers_test.py', '-v'], BOTH, [], "the answer table for the game's online checks"),
    (['tests/party_slots_test.py', '-v'], BOTH, [], 'party entries held by a co-op add-on'),
    (['tests/plan_log_test.py', '-v'], BOTH, [], "the test plan's log: condition: lines written after the wait began, on made-up log lines"),
    (['tests/screenshot_test.py', '-v'], BOTH, [], "the F12 screenshot's PNG file: its pixels, its name and what a failed one reports"),
    (['tests/movie_fit_check.py', '-v'], BOTH, [], "the movie shape fit (runtime/ov_movie.c) against synthetic I420 planes"),
    (['tests/discord_frames_check.py', '-v'], BOTH, [], "the Discord Rich Presence frame reader (runtime/discord_rpc.c) with in-memory IPC, no client"),
    (['tests/pad_background_check.py', '-v'], BOTH, [], "the background gamepad pick (runtime/input_map.c) for every setting and Steam state"),
    (['tests/playtime_test.py', '-v'], BOTH, [], "play time (runtime/playtime.c) with the real platform file: the Windows sharing lock, a damaged counter kept as .bad, and --probe-playtime"),
    (['tests/binds_reset_test.py', '-v'], BOTH, [], "the Controls tab's resets: the keys or the controller's buttons, never both"),
    (['tests/page_cursor_test.py', '-v'], BOTH, [], "What's new's cursor: every key that moves or scrolls the page (needs clang)"),
    (['tests/menu_keys_test.py', '-v'], BOTH, [r'^window messages are Windows only$'],
     "the keyboard's way into the F1 menu: every key its pages read, typing, and a key after a button of the controller (needs clang)"),
    (['tests/controls_pages_test.py', '-v'], BOTH, [], "the Controls tab's rows: each one's page is known where the cursor is sent to a row"),
    (['tests/plan_cond_test.py', '-v'], BOTH, [], "the test plan's conditions on made-up game values (needs clang)"),
    (['tests/clipboard_text_test.py', '-v'], BOTH, [], "the menu's clipboard text: cut at the size and after a whole character, kept until the next call"),
    (['tests/pad_choice_test.py', '-v'], BOTH, [], "which controller each of two games on one computer uses"),
    (['tests/start_copy_test.py', '-v'], BOTH, [], "the environment a restarted game gets, and on Linux the same process again"),
    (['tests/coop_wire_test.py', '-v'], BOTH, [], "the co-op datagram's header, and splitting and joining messages"),
    (['tests/coop_hub_test.py', '-v'], BOTH, [], "the co-op hub: a room's members and the forwarding between them"),
    (['tests/coop_transport_test.py', '-v'], BOTH, [],
     'the co-op transport, plain and encrypted: four games join, send, split, leave; the budget; forged traffic'),
    (['tests/coop_link_test.py', '-v'], BOTH, [],
     'the encrypted link between two co-op members: secrets, altered and repeated datagrams, bad networks'),
    (['tests/coop_session_test.py', '-v'], BOTH, [],
     'the co-op session and roster on a fake transport, then on the real ones: join late, drop, a second generation'),
    (['tests/coop_invite_test.py', '-v'], BOTH, [],
     'the invite to a co-op room: there and back, as typed by a player, every single mistake refused'),
    (['tests/cfg_shown_test.py', '-v'], BOTH, [],
     "Copy system info's settings: the co-op room's secret, addresses and start setting are only '(set)'"),
    (['tests/coop_addon_test.py', '-v'], BOTH, [],
     'the built-in co-op add-on: a room from the Create and Join cards and from the settings, by port and by invite'),
    (['tests/coop_addon_text_test.py', '-v'], BOTH, [],
     "the co-op add-on's words and the squad screen's \"in squad\" fit the game's rows in every language"),
    (['tests/coop_game_test.py', '-v'], BOTH, [],
     "the co-op provider and players: the session's start, stations, packets and end, party entries, with a stand-in game"),
    (['tests/sim_online_hooks_test.py'], BOTH, [], "simulated online's patch sites and text rows clear of the "
     "native screen hooks (#419-#422)"),
    (['tests/sim_online_session_test.py', '-v'], BOTH, [], "the squad session, simulated and an add-on's at once"),
    (['tests/mirror_coverage_test.py', '-v'], BOTH, [],
     'Distinct mirror regions and conservative buffer ranges'),
    (['tests/sim_online_saves_test.py', '-v'], BOTH, [], 'simulated online writes its own files only, none in saves'),
    (['tests/vk_commit_probe_test.py', '-v'], BOTH, [r'^Vulkan headers unavailable$'],
     'Host commit readings around a Vulkan allocation'),
    (['tests/render_list_frees_test.py', '-v'], BOTH, [],
     "frees from another thread stay out of the render job's open command list"),
    (['tests/headroom_reserve_test.py', '-v'], BOTH, [], 'System memory reserve for spare Vulkan blocks'),
    (['tests/mem_readable_test.py', '-v'], BOTH, [], "plat_mem_readable on the real platform file: owned memory, the null "
     "page, ranges that wrap past the top"),
    (['tests/kern_prio_test.py', '-v'], BOTH, [],
     "the virtual cores' priority inheritance table against the wait-list walk it replaces, on random wait lists"),
    (['tests/collectopedia_pictures_test.py', '-v'], BOTH, [],
     "tools/collectopedia_pictures.py's BC7 encoder, DDS files and banner grading, on pictures made in the test"),
    (['tests/grass_bend_test.py', '-v'], BOTH, [],
     "the trail bent grass keeps, on paths made in the test, and that the grass shaders read it where it is written"),
    (['tests/mod_place_test.py', '-v'], BOTH, [r'on Windows only'], "a mod is whole after a close of the game at any step of its install"),
    (['tests/mod_journal_test.py', '-v'], BOTH, [], "an update that waits for the next start, and the version before, are whole after a close of the game at any step"),
    (['tests/mod_room_test.py', '-v'], BOTH, [], "a mod that isn't for co-op doesn't start in a co-op room: its switch, an update of it and the way back"),
    (['tests/mod_update_values_test.py', '-v'], BOTH, [], "a mod's stored settings and saved state are untouched by its update and the way back, also after a close of the game at any step"),
    (['tests/water_test.py', '-v'], BOTH, [r'needs spirv-val'],
     "runtime/water.c: water shaders of the three forms, made in the test, rewritten to mirror the screen"),
    (['tests/mod_events_test.py', '-v'], BOTH, [], "runtime/mod_events.c: mods' events, actions at the safe point, toasts"),
    (['tests/mod_rules_test.py', '-v'], BOTH, [], "runtime/mod_rules.c: a mod.json's rules, their errors, three mods at once, "
     "the Mods tab line, a chain as rules against a C model, what mods answer when the game asks"),
    (['tests/mod_notes_test.py', '-v'], BOTH, [], "notes for a mod's author: what is wrong in mod.json, mod.ini or the script, "
     'where, and what the game does; against the readers of the card and the settings page'),
    (['tests/mod_rules_table_test.py', '-v'], BOTH, [], "the rules of a mod's files: the game's table is current, and the numbers and names are the readers'"),
    (['tests/mod_check_test.py', '-v'], BOTH, [r'links to files need a privilege on Windows'], "example mods: what the game and Setup do with each, and that the author's notes tell of every loss"),
    (['tests/wasm2c_test.py', '-v'], BOTH, [], "tools/build_wasm2c.py: WABT's files against their pins, and that the built wasm2c needs nothing beside it"),
    (['tests/kill_chain_test.py', '-v'], BOTH, [r'no zig'], "Kill Chain: main.wasm is the one made of its main.c, the game takes it, what it needs"),
    (['tests/wasm_mod_build_test.py', '-v'], BOTH, [], "the builder of WebAssembly mods: what it refuses, that a built mod is stopped, its tools' limits"),
    (['tests/mod_wasm_test.py', '-v'], BOTH, [], "runtime/mod_wasm.c in the mod runtime: the same mod in C and in Lua, broken mods beside good ones, author mode"),
    (['tests/wasm_make_test.py', '-v'], BOTH, [r'XCX_SMALL_DISK', r'an AppImage is a Linux thing'], "runtime/wasm_make.c: the game makes mods' libraries itself, whatever a player's PC does to it"),
    (['tests/mod_make_test.py', '-v'], BOTH, [], "runtime/mod_make.c: the game makes a mod's files from its own: progress, a failure and Try again, off, an older version's, removing"),
    (['tests/wasm_draw_test.py', '-v'], BOTH, [], "runtime/wasm_draw.c: what a mod may draw, with wild numbers, broken texts and random bytes"),
    (['tests/wasm_page_test.py', '-v'], BOTH, [], "runtime/wasm_page.c: what a mod's page may hold, names and their parts, with wild numbers and random bytes"),
    (['tests/screen_page_test.py', '-v'], BOTH, [], "runtime/ui/screen_page.cpp: a mod's page as painted, with Dear ImGui and no window"),
    (['tests/mod_screen_test.py', '-v'], BOTH, [], "runtime/mod_screen.c: which mods get a row in the game's menu, what of the pad a page hears, a page that is stopped"),
    (['tests/mod_box_test.py', '-v'], BOTH, [], "runtime/ui/mod_box.cpp: a mod's box as painted, with Dear ImGui and no window"),
    (['tests/mod_draw_test.py', '-v'], BOTH, [], "runtime/mod_draw.c: which mods get a box, when each is asked, one that is stopped, where boxes go"),
    (['tests/chest_roll_test.py', '-v'], BOTH, [], "runtime/chest_roll.c: a chest's rank roll, the game's own with no mod's answer"),
    (['tests/game_watch_test.py', '-v'], BOTH, [], "runtime/game_watch.c: fast travel, wipe, zone move and New LA on a made-up "
     'game memory'),
    (['tests/feats_test.py', '-v'], BOTH, [], "Feats: its table, what counts, and the file it keeps"),
    (['tests/game_field_test.py', '-v'], BOTH, [], "runtime/game_field.c: the field's HUD, the game's notice, enemy.defeated"),
    (['tests/deck_keys_test.py', '-v'], BOTH, [],
     "when the Steam Deck Desktop Layout tip is due: a Deck the game was not started on by Steam, once a run"),
    (['tests/update_check_test.py', '-v'], BOTH, [r'Windows downloads without curl', r'Windows counts the bytes itself', r'Linux downloads with curl'],
     'the in-game update check: release list, version order, skip, launcher refusal, state file'),
    (['tests/mod_archive_test.py', '-v'], BOTH, [], "the archive reader in its own process: zip, RAR and 7z, hostile and "
     'damaged archives, a crash, a hang, a caller that is gone'),
    (['tests/mod_read_test.py', '-v'], BOTH, [], "the reader for files others can write: limits, hostile files, ids in paths, texts for the screen"),
    (['tests/mod_file_list_test.py', '-v'], BOTH, [], 'the archives Install from a file offers, and the reading of the picked one'),
    (['tests/mod_found_test.py', '-v'], BOTH, [], "a mod's files found in Downloads or the mods folder, by their content"),
    (['tests/mod_files_test.py', '-v'], BOTH, [], "installing the player's own mod files: which of the library's they are, questions, "
     'Cancel, all or none, the end of the process anywhere'),
    (['tests/mod_oldver_test.py', '-v'], BOTH, [], "what a mod's data tables lack of the game's"),
    (['tests/rom_archive_has_test.py', '-v'], BOTH, [], "whether the game has a file: the archive's index and the loose files, against Setup's answers"),
    (['tests/mod_layout_c_test.py', '-v'], BOTH, [], "where an archive's files go: the game's rules against Setup's, on "
     "the archives of mods_archive_test.py and made-up ones"),
    (['tests/file_name_case_test.py', '-v'], BOTH, [], 'names in includes, mod.json and links match the files in upper and '
     'lower case'),
    (['tests/update_get_test.py', '-v'], BOTH, [],
     'the in-game update download: SHA-256 check, unpack (Windows), cancel, offline, no room, the helper at quit, a '
     'failed install that must not run again'),
    (['tests/mod_settings_keep_test.py', '-v'], BOTH, [r'is a Windows thing'], "what a mod's stored settings keep when a value no longer fits"),
    (['tests/mod_was_test.py', '-v'], BOTH, [], "a mod's renamed settings: \"was\" in mod.json, forward and back"),
    (['tests/mod_catalog_profiles_test.py', '-v'], BOTH, [], "the mod catalog's profiles: saving, comparing, applying and going back"),
    (['tests/mod_catalog_was_test.py', '-v'], BOTH, [], 'a profile from before a mod renamed its settings'),
    (['tests/mod_catalog_profiles_tab_test.py', '-v'], BOTH, [],
     'the Profiles tab: applying, saving, renaming and deleting one, by pad, without a game'),
    (['tests/qr_code_test.py', '-v'], BOTH, [], "runtime/qr_code.c: every size of code read back, the update window's addresses"),
    (['tests/dev_state_test.py', '-v'], BOTH, [], 'when XCX_DEV_STATE is applied to a load (needs clang)'),
    (['tests/frame_rate_timers_test.py', '-v'], BOTH, [],
     "runtime/frame_rate.c's shared host 30 Hz sim and render timers on the patch page"),
    (['tests/patch_math_test.py', '-v'], BOTH, [],
     "runtime/patch_math.h inline EMA helpers, @c: helper calls, V-locals, and zero-call codegen"),
    (['tests/mod_card_test.py', '-v'], BOTH, [], "a mod's card in mod.json: every key, translations, limits, hostile files, and "
     "the authors' page's examples"),
    (['tests/mod_catalog_deps_test.py', '-v'], BOTH, [], "mods' version ranges, what needs what, and the health it makes"),
    (['tests/side_by_side_test.py', '-v'], BOTH, [], 'the tests of one file several at a time: the same output, skips and exit code'),
    (['tests/mod_catalog_test.py', '-v'], BOTH, [], "the list of mods: filter, sort and search on its sample rows"),
    (['tests/mod_catalog_card_test.py', '-v'], BOTH, [], "the list of mods from the mods' folders: the card, settings, names, "
     "health, search, and XCX_CATALOG_DUMP"),
    (['tests/mod_catalog_docs_test.py', '-v'], BOTH, [], "a mod's README and CHANGELOG as safe Markdown"),
    (['tests/mod_catalog_news_test.py', '-v'], BOTH, [], "what's new in a mod's update, read from the library before it is installed"),
    (['tests/mod_auto_update_test.py', '-v'], BOTH, [r'Windows downloads without curl'], "mods that update by themselves: what is left to the player, failures, a kill, the player in between"),
    (['tests/mod_catalog_queue_test.py', '-v'], BOTH, [], 'a mod installed with everything it needs, one install after the other'),
    (['tests/mod_catalog_collections_test.py', '-v'], BOTH, [], "the mod catalog's collections: reading them, and what turning one on does"),
    (['tests/mod_catalog_collection_off_test.py', '-v'], BOTH, [], 'which mods a collection turned on, which go off with it, and what the catalog says after'),
    (['tests/mod_catalog_collections_tab_test.py', '-v'], BOTH, [], 'the Collections tab: turning one on and off, its box and its hints, without a game'),
    (['tests/mod_catalog_ask_test.py', '-v'], BOTH, [], '--mod-catalog: when it opens the catalog'),
    (['tests/mod_catalog_features_test.py', '-v'], BOTH, [], "our own mods in the list of mods: the folder's row, and whether the code can run"),
    (['tests/mod_catalog_avail_test.py', '-v'], BOTH, [], "the library in the list of mods: mods not installed, entries in parts "
     "as one row, where each mod came from"),
    (['tests/mod_catalog_job_test.py', '-v'], BOTH, [], "the mod catalog's installs, updates and removals: a row's job and its texts"),
    (['tests/mod_catalog_saves_test.py', '-v'], BOTH, [], 'saves that need a mod in the catalog: the count, when it asks, the words'),
    (['tests/installer_saves_need_test.py', '-v'], BOTH, [], "XCX Setup asks before it turns on a mod whose saves need it"),
    (['tests/mod_catalog_restart_test.py', '-v'], BOTH, [], "the mod catalog's restart bar: when it shows, and its texts"),
    (['tests/mod_safestart_test.py', '-v'], BOTH, [], 'the safe start after a crash, a start without mods, and the question after a hang'),
    (['tests/save_copies_test.py', '-v'], BOTH, [], 'which copies of the save go: the oldest, never a folder of the player'),
    (['tests/mods_off_test.py', '-v'], BOTH, [], 'F1 > Mods: Restart without mods and Back to the last setup that worked ask once'),
    (['tests/catalog_restart_bar_test.py', '-v'], BOTH, [], 'the restart bar: its answer is in view, and Restart now from the load order'),
    (['tests/mods_folder_test.py', '-v'], BOTH, [], 'the mods folder on F1 > Mods: its path, opening it, reading it again when asked'),
    (['tests/mods_replace_test.py', '-v'], BOTH, [], 'the box before an install replaces a mod folder: only Replace itself says yes'),
    (['tests/mod_catalog_text_test.py', '-v'], BOTH, [], "the text helpers the catalog's files share: whole characters, names, JSON"),
    (['tests/mod_language_test.py', '-v'], BOTH, [], "the line for a mod whose text is of one language only"),
    (['tests/button_caps_test.py', '-v'], BOTH, [], "the F1 menu's button hints follow Button Icon Type, drawn without a game"),
    (['tests/mod_catalog_page_test.py', '-v'], BOTH, [], "a mod's page, its tutorial and the footer's hints, drawn without a game"),
    (['tests/mod_page_card_test.py', '-v'], BOTH, [], "what a mod's page shows of its mod.json: credits, frame cost, Save safe; its picture budget"),
    (['tests/mod_catalog_seen_test.py', '-v'], BOTH, [], "NEW and UPDATED in the mod catalog: the record of the mods the player knows"),
    (['tests/mod_catalog_grid_test.py', '-v'], BOTH, [], "the mod catalog's window: installs, switching, the box that asks, filters, search, the banner"),
    (['tests/mod_catalog_media_test.py', '-v'], BOTH, [], "the mod catalog's pictures: limits, reading and scaling them, and the library's by address"),
    (['tests/mod_catalog_lua_test.py', '-v'], BOTH, [], "a Lua mod's settings in the list of mods: the states and the texts"),
    (['tests/mod_catalog_running_test.py', '-v'], BOTH, [], "a running mod in the Cheats category counts as a cheat for achievements"),
    (['tests/ui_plural_test.py', '-v'], BOTH, [], "counted menu texts: one and many in English"),
    (['tests/cloth_step_test.py', '-v'], BOTH, [],
     'runtime/cloth_step.c: fixed-30 Hz cloth stepping and bone interpolation (needs clang)'),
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
    ('tests/fpslim_check.py', BOTH, "compares runtime/simd_fp.h with an upstream commit's headers read from git history"),
    ('tests/bdat_merge_serve_test.py, bdat_merge_damage_test.py', BOTH, 'run by Data table merge tests'),
    ('tests/bdat_merge_test.py, region_paint_test.py, mods_priority_test.py, romfs_mods_test.py, mod_ids_test.py, '
     'row_keys_test.py, row_of_test.py, mod_strict_test.py, region_guide_test.py, gimk_merge_test.py, '
     'file_patch_test.py', BOTH,
     'run by Data table merge tests'),
    ('tests/mod_whole_test.py', BOTH, 'run by Data table merge tests'),
    ('tests/far_zone_test.py', BOTH, 'run by Data table merge tests'),
    ('tests/mods_archive_test.py, mods_manager_test.py, mod_library_keep_test.py', BOTH, 'run by Mod manager tests'),
    ('tests/mod_status_test.py', BOTH, 'run by Mod manager tests'),
    ('tests/day_length_test.py, battle_results_test.py, battle_spoils_test.py, battle_music_test.py, '
     'region_book_test.py, collect_regions_test.py, grass_empty_test.py, menu_text_test.py, ini_sections_test.py',
     BOTH, 'run by Content guard'),
    ('tests/cfg_rows_test.py, changelog_test.py, dev_build_test.py, emit_cache_test.py, release_tools_test.py, '
     'run_game_test.py, run_suite_test.py, test_hooks_gate_test.py, whats_new_test.py', BOTH, 'run by Content guard'),
    ('tests/hook_sites_test.py, mod_state_test.py, cheats_state_test.py, cheats_registers_test.py, '
     'region_layout_test.py, region_sets_test.py, region_order_test.py, minimap_tiles_test.py, '
     'mod_zip_test.py, builtin_mods_test.py, mod_folders_test.py, mod_carry_test.py', BOTH,
     'run by Mod manager tests'),
    ('tests/shader_census_test.py', BOTH, 'run by Shader census tests (it needs lz4)'),
    ('tests/mod_page_test.py', BOTH, 'run by Mod manager tests'),
    ('tests/map_overlay_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/map_place_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/map_place_coli_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/havok_writer_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/ground_builder_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/map_ground_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/map_sea_test.py', BOTH, 'run by Map pieces tests'),
    ('tests/thread_stack_test.py, creator_layout_test.py, crash_watch_test.py, log_place_test.py', BOTH,
     'run by Data table merge tests'),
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

# The tests that run at the same time, longest first: more than half of the whole time. They only compute: none of them
# has a short time limit, opens a window or writes a folder another test uses. A test that isn't here runs alone, as
# many need it: some have limits (a co-op member silent for 600 ms is dropped, an update must stop within 8 s) that a
# busy Windows runner misses, and several share build/lua-src or the display. (The co-op checks overlap their own few
# runs, which mostly wait.)
TOGETHER = ['tests/diff/simd.py', 'tests/coop_link_test.py', 'tests/hide_malware_comments_test.py',
            'tests/diff/atomic.py', 'tests/tbl_check.py', 'tests/flags_check.py', 'tests/fcmp_cond_check.py']

# About how many seconds a test of --part alone takes on GitHub's runners (Linux, Windows; December 2026), from 5 up:
# --shard gives each runner about the same time by them. A test that isn't here counts as OTHER_SECONDS. A wrong or
# missing number only makes one runner finish later than the others. The table at the end of a run has the times.
OTHER_SECONDS = 2
SECONDS = {
    'tests/mod_archive_test.py': (46, 99),
    'tests/wasm_mod_build_test.py': (24, 70),
    'tests/coop_transport_test.py': (64, 70),
    'tests/mod_journal_test.py': (14, 68),
    'tests/wasm_make_test.py': (24, 54),
    'tests/mod_layout_c_test.py': (22, 46),
    'tests/mod_make_test.py': (25, 35),
    'tests/coop_addon_test.py': (27, 45),
    'tests/mod_wasm_test.py': (14, 36),
    'tests/installer_update_test.py': (33, 35),
    'tests/mod_catalog_card_test.py': (27, 29),
    'tests/mod_update_values_test.py': (8, 25),
    'tests/mod_place_test.py': (7, 22),
    'tests/installer_gui_test.py': (15, 20),
    'tests/native_ui/check.py': (8, 20),
    'tests/wasm2c_test.py': (9, 19),
    'tests/mod_catalog_seen_test.py': (19, 19),
    'tests/mod_catalog_avail_test.py': (22, 28),
    'tests/savegen_missions_test.py': (12, 15),
    'tests/mod_check_test.py': (16, 15),
    'tests/savegen_points_test.py': (10, 14),
    'tests/coop_session_test.py': (8, 14),
    'tests/menu/check.py': (4, 12),
    'tests/patch_math_test.py': (5, 12),
    'tests/savegen_relations_test.py': (8, 11),
    'tests/coop_game_test.py': (5, 11),
    'tests/savegen_learn_test.py': (10, 10),
    'tests/avatar_beard_check.py': (3, 8),
    'tests/mod_catalog_features_test.py': (3, 7),
    'tests/mod_catalog_media_test.py': (4, 7),
    'tests/savegen_held_test.py': (5, 6),
    'tests/mod_catalog_docs_test.py': (4, 8),
    'tests/plan_log_test.py': (3, 6),
    'tests/mod_notes_test.py': (6, 6),
    'tests/mod_catalog_page_test.py': (6, 6),
    'tests/update_check_test.py': (6, 6),
    'tests/update_get_test.py': (3, 6),
    'tests/mods_replace_test.py': (3, 6),
    'tests/menu_keys_test.py': (3, 6),
    'tests/pr_checks_test.py': (0, 5),
    'tests/savegen_cleared_test.py': (5, 5),
    'tests/folder_text_test.py': (3, 5),
    'tests/worktree_test.py': (1, 5),
    'tests/mod_catalog_grid_test.py': (5, 4),
    'tests/appendage_glyph_test.py': (6, 0),
    'tests/mods/check.py': (21, 0),
    'tests/providers/check.py': (12, 0),
    'tests/actions/check.py': (10, 0),
}

# These run in every share: tests/menu/check.py and tests/native_ui/check.py use the build/lua-src it makes.
EVERY_SHARD = ['tools/prepare_lua.py']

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


def run_all(todo, jobs, timeout):
    """Runs the tests, those in TOGETHER first, and yields (test, its run() result) as each ends."""
    together = sorted((t for t in todo if t[0][0] in TOGETHER), key=lambda t: TOGETHER.index(t[0][0]))
    with ThreadPoolExecutor(jobs) as pool:
        running = {pool.submit(run, t[0], timeout): t for t in together}
        for done in as_completed(running):
            yield running[done], done.result()
    for test in todo:
        if test[0][0] not in TOGETHER:
            yield test, run(test[0], timeout)


def shard(tests, number, count, plat):
    """The tests of share `number` (from 1) of `count`, in their order: the longest first, each to the share with the
    least time so far."""
    def seconds(i):
        times = SECONDS.get(tests[i][0][0])
        return times[plat == 'win32'] if times else OTHER_SECONDS
    shares = [[0, []] for _ in range(count)]
    for i in sorted((i for i, t in enumerate(tests) if t[0][0] not in EVERY_SHARD), key=lambda i: -seconds(i)):
        least = min(shares, key=lambda s: s[0])
        least[0] += seconds(i)
        least[1].append(i)
    mine = shares[number - 1][1]
    return [t for i, t in enumerate(tests) if i in mine or t[0][0] in EVERY_SHARD]


def shard_arg(text):
    m = re.fullmatch(r'([1-9]\d?)/([1-9]\d?)', text)
    if not m or int(m[1]) > int(m[2]):
        raise argparse.ArgumentTypeError(f'{text!r} is not a share like 2/3')
    return int(m[1]), int(m[2])


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('only', nargs='*', help='run only these tests')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--timeout', type=int, default=1200, help='seconds per test')
    ap.add_argument('--jobs', type=int, default=min(4, os.cpu_count() or 1),
                    help='tests of TOGETHER at a time (default: the processors, at most 4)')
    ap.add_argument('--part', choices=('all', 'together', 'alone'), default='all',
                    help='only the tests in TOGETHER, or only the others (default: all)')
    ap.add_argument('--shard', type=shard_arg, metavar='N/COUNT',
                    help='with --part alone: only the Nth of COUNT shares of about the same time')
    a = ap.parse_args()
    if a.shard and a.part != 'alone':
        ap.error('--shard needs --part alone')
    if a.jobs < 1:
        ap.error('--jobs must be at least 1')
    plat = 'win32' if WIN else 'linux'
    todo = [t for t in TESTS if plat in t[1]]
    if a.part != 'all':
        todo = [t for t in todo if (t[0][0] in TOGETHER) == (a.part == 'together')]
    part = a.part
    if a.shard:
        todo = shard(todo, *a.shard, plat)
        part += ' %d/%d' % a.shard
    if a.only:
        todo = [t for t in todo if t[0][0] in a.only or ' '.join(t[0]) in a.only]
    if a.only and not todo:
        raise SystemExit(f'none of {a.only} runs on {plat}' + (f' in --part {part}' if a.part != 'all' else ''))
    if a.list:
        for cmd, oses, _, what in TESTS:
            print(f'{"run " if plat in oses else "    "} {" ".join(cmd)}: {what}' + ('' if oses == BOTH else
                                                                                  f' ({"/".join(oses)} only)'))
        for name, oses, why in LEFT_OUT:
            print(f'left out: {name}{"" if oses == BOTH else " on " + "/".join(oses)}: {why}')
        return 0
    rows, failed, start = {}, 0, time.monotonic()
    for (cmd, _, allowed, _), (code, out, secs) in run_all(todo, a.jobs, a.timeout):
        name = ' '.join(cmd)
        print(f'::group::{name}' if os.environ.get('GITHUB_ACTIONS') else f'== {name}', flush=True)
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
        rows[name] = (name, status, ran[-1] if ran else '', len(skips), f'{secs:.0f}')
    table = ['| Test | Result | Ran | Skips | Seconds |', '|---|---|---|---|---|']
    table += [f'| `{n}` | {s} | {r} | {k} | {t} |' for n, s, r, k, t in (rows[' '.join(t[0])] for t in todo)]
    print('\n'.join(table))
    summary = os.environ.get('GITHUB_STEP_SUMMARY')
    if summary:
        with open(summary, 'a', encoding='utf-8') as f:
            f.write(f'### Tests without game files ({plat}, {part})\n\n' + '\n'.join(table) + '\n\n')
            f.write('Left out here: ' + '; '.join(f'`{n}` ({w})' for n, o, w in LEFT_OUT if plat in o) + '.\n')
    print(f'ci_tests: {len(rows) - failed} of {len(rows)} passed in {time.monotonic() - start:.0f} s')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
