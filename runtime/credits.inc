// The people and projects of the F1 menu's Credits tab and the README's People section (runtime/credits.c,
// tools/credits.py). Who built each setting is credited beside its row instead (runtime/cfg_rows/README.md, "Credits").
//
//   CREDIT_COLLABORATOR(github name, what they built)  the people who build XCX Recomp together, in the order listed
//   CREDIT_CONTRIBUTOR(github name, what they built)   the people who contributed to it, the most commits first
//                                                      (python tools/credits.py --sort, at each release)
//   CREDIT_CONTRIBUTOR_AS(github name, shown name, what they built)
//                                                      a contributor who goes by another name: the credit lines show it,
//                                                      the tab and the README "shown name (github name on GitHub)"
//   CREDIT_PROJECT(project, by)                        a project XCX Recomp builds on (the main ones of the README's
//                                                      Credits list, which names them all with their licenses)
//
// "What they built" is in English: names and these lines are not translated. A long one goes on as adjacent strings on
// the next lines. A new contributor adds their own line, best in their own words, and whoever cuts a release brings
// every line up to date with what its person built since. Anyone can have their line worded another way.

CREDIT_COLLABORATOR("jmars125", "Started XCX Recomp and leads it: the recompiler and the Vulkan renderer, DLSS and the "
                    "upscalers, HDR, ultrawide, XCX Setup (install, updates, Play), "
                    "the mod manager and the mods library, loose game-file mods, code cheats, crash and bug reports, and "
                    "most of the original settings")
CREDIT_COLLABORATOR("TechnoOerba", "Mods that work together: the Mod Catalog and most of its first mods, Nexus Mods installs, mods "
                    "merged at run time (data tables, map pieces, file patches), WebAssembly mods and mod rules, and "
                    "mods that add regions, enemies and collectibles of their own, with the region mod guide. Updates "
                    "from the game and What's New. Simulated online, the Online modes and how co-op plugs into them, "
                    "split-screen co-op on one PC (after Fainted93's split-screen launcher), and co-op stability "
                    "fixes. Draw distance (grass, objects, crowds), grass bending, ambient occlusion, bloom, depth of "
                    "field, rain droplets, day and night, shader preparation, water reflections, stick dead zones, "
                    "battle results, battle spoils and battle music, 5.1 sound, and frame-rate fixes above 30 fps. "
                    "Test hooks that let scripts drive the game: menus, warps, weather, time of day, game state and "
                    "performance, and the generator of test saves")
CREDIT_COLLABORATOR("WarpedEdge", "An early co-op before the current engine, the game's own Online and squad screens opened "
                    "up for co-op, room size, and rooms that carry on when their creator leaves. Lua mod support with "
                    "hooks into those screens. The name entry and controller keyboard, button "
                    "icons and their styles, Data > Load in the F1 menu, hair sparkle fixes, and the character creator's hairstyles "
                    "and facial hair, with the modify tool hair/facial for more user customization")

CREDIT_CONTRIBUTOR_AS("m90403", "Fainted93", "Development of the seamless open-world co-op engine, including player "
                      "synchronization, shared combat, Skell synchronization and multiplayer progression, the shared world, "
                      "enemies and companions, and encrypted rooms between computers, opened with an invite")
CREDIT_CONTRIBUTOR("ShannoonRuaaa", "Nine menu languages, the interface fit for wide screens, 72 and 80 fps limits, a "
                   "walk key, low memory mode, the frame queue, Vulkan memory diagnostics, screen-space ray ambient "
                   "occlusion, movie shape keeping, background gamepad input, play time, color adjustment "
                   "and audio device selection")
CREDIT_CONTRIBUTOR("HK47196", "Game speed that stays right above 30 fps: hair and cloth, weather, Skells, the camera, "
                   "cutscenes and events. Pausing in the background, shadow and texture fixes, less CPU work in the "
                   "renderer, render targets above 1080p, HDR10 on Wayland, tools and docs that default to game "
                   "version 2.0.0, and the squad and co-op room design")
CREDIT_CONTRIBUTOR("JulienLEUILLIER", "AMD FSR 4 and FSR 3.1, the shared upscaler layer they plug into beside DLSS, "
                   "clean edges on moving characters with DLSS and FSR, the HDR shadow curve, and a fix for RDNA 4 GPUs")
CREDIT_CONTRIBUTOR("Xarishark", "RecompLauncher support: setup without a window, game files handed over by the "
                   "launcher, and its settings reaching the game. Setup from a .nup file")
CREDIT_CONTRIBUTOR("wdiasjunior", "The Linux port: the runtime built and run natively on Linux, the Linux setup as an "
                   "AppImage, the Steam Deck profile, picture fit on screens of other shapes, and cleaner shadows on AMD "
                   "and Intel GPUs")
CREDIT_CONTRIBUTOR("Zey0829", "The Simplified Chinese menu")
CREDIT_CONTRIBUTOR("valentderah", "TotK Recomp, which XCX Recomp is forked from. Here: stability on AMD GPUs, reports "
                   "when the GPU is lost, 3D compressed textures, Linux fixes, and faster code for the game itself (about "
                   "12% less CPU time)")
CREDIT_CONTRIBUTOR("s-ilent", "Anisotropic filtering")
CREDIT_CONTRIBUTOR("ulvvi", "Overdrive music: the idea, and where the game starts the Overdrive theme")
CREDIT_CONTRIBUTOR("simonwjackson", "Linux builds from folders with special characters in their path")
CREDIT_CONTRIBUTOR("GJJS", "The performance overlay scale")
CREDIT_CONTRIBUTOR("lcd1232", "Font rendering in the Linux setup")
CREDIT_CONTRIBUTOR("tuwary", "An alpha-to-coverage fix for older AMD GPUs")
CREDIT_CONTRIBUTOR("Quirkynoodle", "The fix for burnt-out daylight: found why the game's exposure was stuck at its "
                   "brightest, and wrote the change that corrects it")
CREDIT_CONTRIBUTOR("h-a-forster", "A large CPU saving on Linux: each thread asks for its id once, not on every lock")
CREDIT_CONTRIBUTOR("Eaise", "The cheat to ignore level requirements for ground gear")

CREDIT_PROJECT("TotK Recomp", "Valiantsin Dzerakh")
CREDIT_PROJECT("Ryujinx", "the Ryujinx team")
CREDIT_PROJECT("deko3d", "devkitPro")
CREDIT_PROJECT("The 60FPS mod for XCX DE 1.0.1", "Fl4sh_ and StevensND")
CREDIT_PROJECT("Audune Prompts", "Audune")
CREDIT_PROJECT("Kenney Input Prompts", "Kenney")
CREDIT_PROJECT("Switchbrew", "the Switch homebrew community")
