# Building from source

Windows 10 or later, an x86-64 CPU with AVX2, and a GPU with Vulkan 1.3 and `VK_EXT_external_memory_host`. Allow about
60 GB for the work folder. Extraction wants about 55 GB free while it runs and keeps about 35 GB afterwards.

Players who only want to play can use the [installer](installer.md) instead: it builds the game on their machine
without this toolchain. To build a branch into a game the installer made, none of the toolchain below is needed either:
git, the XCX-Setup folder and `tools/dev_build.py` are enough ([Dev builds in one command](#dev-builds-in-one-command)).

## Toolchain

Versions are the ones the build was verified with; newer patch releases are fine.

| Tool | Version | Install | Used for |
|---|---|---|---|
| MSYS2 UCRT64 | clang/lld 23.1.3 | msys2.org installer to `C:\msys64`, packages below | compiling the generated C and the runtime |
| Visual Studio Build Tools | 2026, C++ workload, Windows SDK 10.0.26100 | winget `Microsoft.VisualStudio.BuildTools` with `--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended` | the linker .NET NativeAOT calls |
| .NET SDK | 10.0 | winget `Microsoft.DotNet.SDK.10` | the shader translator (`xcx_xlate.exe`) |
| Vulkan SDK | 1.4.363 | winget `KhronosGroup.VulkanSDK` | validation layers, `vulkaninfo` |
| uv | 0.13 | standalone installer from astral.sh | the two Python environments |
| hactool | 1.4.0 @ `1d64a83` | `.venv\Scripts\python tools\build_hactool.py`, see below | NCA and update extraction |
| Rust | stable, optional | rustup.rs, then `python tools/build_builder.py` | `xcx-builder`, which merges the update without copying the base game first, as hactool needs |

MSYS2 packages, after `pacman -Syuu` (run it twice; the first pass updates the core and exits):

```sh
pacman -S --needed --noconfirm mingw-w64-ucrt-x86_64-{clang,lld,ninja,gcc,make,pkgconf,sdl3,opus,libvpx,zstd,vulkan-devel,\
vulkan-memory-allocator,vulkan-validation-layers,shaderc,spirv-tools} base-devel git unzip
```

`ffmpeg` from MSYS2 is a GPLv3 build and is never linked; the movies go through libvpx.

PATH:

- Add `C:\Program Files (x86)\Microsoft Visual Studio\Installer` to the user PATH: NativeAOT needs `vswhere.exe`, or
  the publish fails at the link step (MSB3073).
- Another `cmake` or `ninja` earlier on PATH (a 32-bit winlibs MinGW, for example) is picked up by accident. The build
  scripts call Ninja from `C:\msys64\ucrt64\bin` themselves; from a shell, put `C:\msys64\ucrt64\bin` first.

### hactool

`tools/build_hactool.py` fetches SciresM/hactool at `1d64a83` into `toolchain\src\hactool`, applies the two patches in
`tools/hactool/` and builds a static `toolchain\hactool\hactool.exe` with MSYS2 UCRT64 gcc (a few seconds):

- `portable.patch`: the parts of MacNativeGames' `build_hactool()` that run on Windows, the `MNG_TITLE_KEYS` variable and
  the two BKTR fixes in `nca.c` for the subsection table padding and the subsection layout of newer cumulative updates;
- `unicode.patch`: a manifest with `<activeCodePage>UTF-8</activeCodePage>`, so paths under a non-ASCII user profile
  reach it intact.

hactool reads `-k <prod.keys>`; MSYS2 shells set `HOME`, which hides its default key location, so pass `-k` there.

## Build

From the repository root, in PowerShell. Every step that depends on the game version takes it as `<ver>`, which defaults
to `upd` (XCX:DE 2.0.0).

1. Python environments (once). `.venv` runs the lifter and the build; `.venv-py314` runs the extraction scripts, which
   need the stdlib `compression.zstd` of Python 3.14:

   ```powershell
   uv venv --python 3.12 .venv
   uv pip install --python .venv/Scripts/python.exe -r tools/requirements.txt
   uv venv --python 3.14 .venv-py314
   uv pip install --python .venv-py314/Scripts/python.exe -r tools/requirements-py314.txt
   ```

2. Copy `config.example.toml` to `config.local.toml` and set the paths to your base game, the update and your console's
   keys file. `config.local.toml` is ignored by git. The tools read the keys file themselves.

3. Extract and verify. This verifies the 1.0.0 base ExeFS into `build\extracted\v0` and extracts and verifies the 2.0.0
   update into `build\extracted\upd`, identified by its hash; a hash mismatch stops the run:

   ```powershell
   .venv-py314\Scripts\python tools\extract.py
   ```

4. Shader translator (once; no game files). This publishes `build\xlate\xcx_xlate.exe`:

   ```powershell
   .venv\Scripts\python tools\build_xlate.py
   ```

5. Lift the modules to C, then compile and link `build\upd\xcx.exe`:

   ```powershell
   .venv\Scripts\python recomp\gen.py --exefs build\extracted\upd\exefs --out generated\upd --patches recomp\patches-upd.txt
   .venv\Scripts\python tools\build_game.py
   ```

   Lifting takes about 15 s, a clean compile about 200 s on 24 threads; later builds recompile only what changed.
   `--patches` builds in the frame-rate, resolution and other patch sets, switchable at run time. The link copies
   `SDL3.dll`, `libiconv-2.dll` and `libopus-0.dll` next to the exe.

   To lift again and again into the same `generated\<ver>`, add `--emit-cache` to every lift: gen.py then emits only
   the chunks whose inputs changed since the last lift with it, and keeps the rest. On 2.0.0 that is
   about 1 s with nothing changed and 3-6 s after a patch edit, against a full lift of 18 s on a 16-core CPU (AMD
   Ryzen 9 9950X3D) or 25 s on an 8-core one (Ryzen 7 7800X3D). Each module folder
   gets `.emit-cache.json`, which keys every chunk on the generator's code, options and Python and numpy versions, the
   module's bytes and function starts, the chunk's functions, and the patch sites and spin waits in its address range
   with their set numbers. A chunk file changed or deleted since the last lift is emitted again. The output is the
   same as a full lift's; a lift without the option emits everything, as before. Run one lift at a time per folder.

6. Prepare the shaders (once per build folder and translator). The seed is every shader of the game's data archive
   in its default variant, and each vertex shader also with the motion-vector translation and with vertex input 1 as
   an unsigned integer, the variants play meets (`tools/shader_census.py` reads the archive; about 15 s for 12,813
   shaders, 25,704 seed records, 25,346 distinct variants on 2.0.0); `xcx.exe --prepare-shaders` then translates it
   (about a minute on a recent 8- or 16-core desktop):

   ```powershell
   .venv-py314\Scripts\python tools\prepare_shaders.py build\<ver> --version <ver> --mvprev --attr 1=uint
   ```

   Without this step objects appear late the first time they come into view, while their shaders are translated in
   play; with the seed written but not run (`--no-run`), the game translates it in the background at its next start
   ([shaders.md](shaders.md)).
   The AMD driver keeps its pipeline cache per exe path and holds a limited amount: preparing another build folder can
   evict this one's. `xcx.exe --warm-shaders` rebuilds it from the shader cache.

7. Run. Keep the window in the foreground; an unfocused window stalls the game.

   ```powershell
   build\<ver>\xcx.exe
   ```

Settings live in `xcx.ini` next to `xcx.exe` ([xcx.ini.example](../xcx.ini.example) lists them). Saves go to
`build\profile-upd` (or `build\profile-<ver>` for another `--version`; `build_game.py --profile` changes it); a `profile` folder next to `xcx.exe`, `XCX_PROFILE_DIR` in `xcx.ini` or the environment, or `--profile` on
the command line takes precedence, in that order from weakest to strongest).

### Dev builds in one command

`tools/dev_build.py` runs the lift and the compile in one go and keeps their output between runs, so a second run does
only what changed: it skips the lift when its inputs and its output are what the last run recorded (and where gen.py
has `--emit-cache`, a changed patch emits only its chunks again), and Ninja recompiles only the changed C. Each build
writes `xcx-build.json` beside the exe: commit, branch, changed and new source files, build time, the exe's SHA-256.
One build at a time per work folder; a second one waits.

- **From a dev checkout**, step 5 for 2.0.0 in one command. It lifts `build\extracted\upd\exefs` (which
  `tools\extract_xcx.py` writes) into `generated\upd` and builds `build\upd\xcx.exe` with MSYS2's clang, without an
  execution profile:

  ```powershell
  .venv\Scripts\python tools\dev_build.py
  ```

- **Against a game folder the [installer](installer.md) made**, it builds what the installer's Lift and Compile steps
  build there: the built-in and the mods' code cheats as patch sets (when they fail, it builds without them and says
  so), the mod menu hook, the exe's default ExeFS, RomFS and profile in that folder. It compiles `runtime/` from the
  checkout, where the installer links the release's runtime library. The work folder is
  `build\dev\<folder name>-<hash>` (`gen`, `build`, `logs`). `--setup` takes llvm-mingw, the link dependencies, Ninja
  and the DLLs from an unpacked XCX-Setup release folder, and builds with the checkout's execution profile, so a
  checkout builds with nothing but git and the release; run the script with the release's own Python. `--install`
  copies `xcx.exe`, `romfs-index.bin`, the cheat status, the DLLs and `xcx-build.json` into the game folder; on Windows
  it needs `--setup`, the toolchain the folder's DLLs belong to. While that folder's game runs it stops before copying
  anything, with the build done.

  ```powershell
  <XCX-Setup>\python\python.exe tools\dev_build.py --setup <XCX-Setup> --game <game folder> --install
  ```

  Back up `<game folder>\profile` before installing: with `--game` it is the exe's default profile, the install's
  real save folder, and a branch that breaks saving can damage those saves. Only build branches you trust: the
  branch's own Python (`tools/`, `recomp/`) and the exe it builds run with your rights. `--install` keeps the exe it
  replaces as `xcx.exe.release` (`xcx.release` on Linux) unless it is a dev build itself: renaming it back restores the
  release's exe, and the next setup run restores the rest (`romfs-index.bin`, the cheat status, the DLLs).

  A dev build has no FidelityFX step (`installer/steps.py` `Ffx`): `upscaler = fsr4` finds its library beside the exe
  only if the setup put it there. `--install` copies the exe into a game folder the setup made and leaves the library
  the setup fetched or built there in place. For an exe elsewhere (`build\dev\...`), point `XCX_FFX_LIB` at the
  library (Windows: the setup's `amd_fidelityfx_loader_vk.dll`, which finds the upscaler DLL beside itself or beside the
  exe, so copy both; Linux: its `amd_fidelityfx_upscaler_vk.so`), or copy it beside the exe. The same goes for
  `upscaler = fsr3`, whose Linux library is `libffx_fsr3_vk.so`: the setup copies it from the release (`Fsr3`), and
  `tools/make_release_linux.py --fsr3-lib --out DIR` builds it as the release does.

  The release's shader translator stays in the folder, and a change to a runtime shader needs `tools\build_shaders.py`
  (MSYS2's `glslc`) first. The setup's record of the install (`xcx-install.json`) is left alone: its exe hash no longer
  matches, so the next setup run compiles the release's code again (the folder's `xcx-build.json` then still describes
  the dev build; its `exe_sha256` no longer matches either).

`--force-lift` lifts every chunk even when nothing looks changed, `--cpu x86-64-v2` builds for CPUs without AVX2 (the
installer picks it by itself), and `--no-pgo` builds without the execution profile. `--avatar-hair-hook` lifts with the
character creator's hooks ([character-creator.md](character-creator.md)), which release builds leave out. For a cold
build, delete `generated\upd` and `build\upd` (checkout) or the work folder (`--game`). On Linux the same commands, with
`.venv/bin/python` and POSIX paths, build `xcx` with the system's clang, lld and Ninja, or with `--setup` the Linux
release's toolchain and sysroot.

On 2.0.0, on an 8-core and a 16-core CPU (AMD Ryzen 7 7800X3D, Ryzen 9 9950X3D):

| Change | 8 cores | 16 cores |
|---|---|---|
| first build | 3.1 min | 2.2 min |
| nothing changed | 1.3 s | 1.0 s |
| one runtime file | 1.9 s | 1.6 s |
| a patch edit, gen.py with `--emit-cache` | 9 s | 8 s |
| a patch edit, gen.py without it (every chunk is lifted) | 32 s | 23 s |

The first build is also what the installer spends on every change: it deletes its work after each run.

### Portable folder

`.venv\Scripts\python tools\package_build.py --version <ver>` writes `build\<ver>-portable`, which runs on another of
your machines without MSYS2, Python or .NET. `romfs.bin` stays out unless you pass `--with-romfs`; otherwise put it in
`romfs\` next to the exe or point `XCX_ROMFS` at its folder. Run `xcx.exe --prepare-shaders` once in the copied
folder. The folder holds code and data derived from your game: for your own machines only.

## Profile-guided build

The Windows release compiles the game with an execution profile, as TotK Recomp does: `tools/data/pgo/pgo-upd.profdata.xz`
and its training record `pgo-upd.json`. On a Ryzen 7 9800X3D it gave 4% more frames standing in NLA (a trained scene)
and 9% walking a city of a 60-hour save it was not trained on. The profile holds run counts of the lifted functions,
named by guest address, and no code or data of the game. It is the one game-derived file the repository and the
packages carry, and `tools/check_content.py` lets it through only as an xz stream holding an LLVM indexed profile.

Retrain when `recomp/` or the headers the generated C includes change (`make_release.py` warns when the profile's recomp
tree differs; functions whose generated C changed compile without a profile):

```sh
# an instrumented build: xcx.exe adds its counts to build/<name>/pgo/default_<id>.profraw every minute and at exit
.venv\Scripts\python tools\build_game.py --version upd --pgo gen --toolchain <llvm-mingw> --out build\pgogen ...
# play the training scenes with that exe (scripted runs: --seconds and XCX_INPUT_SCRIPT), then merge and ship
.venv\Scripts\python tools\pgo.py merge build\pgogen --version upd --toolchain <llvm-mingw>
.venv\Scripts\python tools\pgo.py ship --version upd
```

`llvm-profdata` must come from the toolchain the instrumented build used. `build_game.py --pgo FILE` takes the
`.profdata` or the shipped `.profdata.xz` and splits each generated chunk in two (`split_chunks`):

- The functions the training ran, with everything they call in the same chunk, compile at -O2 with the profile. The
  callees stay because clang inlines small ones before it matches a function with the profile; without them the callers
  compile to different code.
- The rest, about 80% of the C, compiles at -O1 without the profile, as in a build without `--pgo`. With the profile's
  zero counts LLVM's register allocator took minutes on a few functions with thousands of labels, and the whole build
  waited for the last one.

## Linux (in progress)

The runtime builds and runs on x86-64 Linux with a window, input and menu on SDL3 (`*_sdl.c`) in place of the Win32
files (`*_win.c`); `runtime/platform/linux.c` implements `platform.h`. Status: the selftest and the probes pass; 2.0.0
builds, probes and plays on RADV and NVIDIA. On a Steam Deck OLED it plays and holds 25-minute sessions
([steam-deck.md](steam-deck.md)).

Requirements:

- Linux 6.7 or later: the write watch uses userfaultfd write protection with `PAGEMAP_SCAN`. SteamOS 3.8 qualifies.
- A Vulkan 1.3 driver with `VK_EXT_external_memory_host` (RADV, NVIDIA).
- Packages on Arch:

  ```sh
  pacman -S --needed clang lld ninja make sdl3 opus libvpx zstd vulkan-headers vulkan-icd-loader \
      vulkan-validation-layers shaderc spirv-tools dotnet-sdk uv git
  ```

  Vulkan Memory Allocator is a single header (AUR `vulkan-memory-allocator`). Without it, `build_game.py` fetches the
  version the Windows release pins (3.4.0) into `toolchain/vma/` on first use and checks its hash.

The steps are the Windows ones with POSIX paths: `.venv/bin/python` in place of `.venv\Scripts\python`, and `xcx` in
place of `xcx.exe`. `build_game.py` takes clang, lld and Ninja from PATH (or the ones in `<dir>/bin` with
`--toolchain <dir>`) and links against the system libraries, with `libstdc++` static. A host build uses
the system SDL3 even when installed in a game folder that has its own `libSDL3.so.0`. Builds with `--deps` or
`--sysroot` keep the `$ORIGIN` rpath so the portable game finds the SDL3 beside it.

`build_hactool.py` builds `hactool` with make. `tools/prepare_shaders.py` needs no shader list for XCX (the census is
the seed); when `refs/MacNativeGames` is there, it reads that list at `origin/HEAD`, which must then be the pinned
commit with its history (the list format changed later).

Memory: on Windows the GPU imports guest memory and `GetWriteWatch` tracks the CPU's writes to it. On Linux,
re-protecting imported memory invalidates the driver's userptr buffer on every submit (about 1.3 ms per 16 MiB on
amdgpu), and importing pins the pages, which drops their write protection. Each CPU-visible pool therefore gets a
host-visible copy (shadow storage, `runtime/vk_memory.c`): the pages the CPU wrote go in before each submit, and the GPU's
writes come back at its fence. In play that costs about 0.2 ms a frame and doubles the memory of those pools (about
1.1 GB). `XCX_SHADOW=1` turns it on under Windows too. The Steam Deck's RADV has `VK_EXT_external_memory_host` as
well: the shadow copies are chosen for the measured cost above, not for a missing extension.

The Deck's GPU (Van Gogh) has no native ASTC, so its textures go through the compute decoder (`runtime/vk_astc.c`,
`XCX_ASTC`) as on desktop AMD GPUs without it; frame times measured there include it.

### FSR 3.1 library for Linux

The Linux release already contains this library and its setup installs it; build it by hand only to change or test it.
AMD ships FSR 3.1 for Vulkan only inside its Windows DLL. `tools/fsr3lib/build.py` builds a Linux library with the same
five `ffx*` functions, `libffx_fsr3_vk.so`, from the FidelityFX SDK's open source. It copies the FFX API front end, the
Vulkan backend and the FSR 3.1 provider out of an SDK checkout, compiles every shader permutation to SPIR-V, writes the
permutation headers AMD's closed shader tool would, and links the library with the C++ runtime inside.

The SDK is tag v2.4.0 (commit `7539ae8b6568ad29ed78a753404351daf3b5cca7`), as a clone or as GitHub's zip of the tag.
`build.py` hashes the files it takes and stops if they are not that version's.

```sh
git clone --depth 1 --branch v2.4.0 https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK build/FidelityFX-SDK
.venv/bin/python tools/fsr3lib/build.py --sdk build/FidelityFX-SDK --out build/fsr3lib
clang -std=c2x -O1 tests/fsr3_lib_check.c -o build/fsr3lib/fsr3_lib_check -lvulkan -ldl -lm
build/fsr3lib/fsr3_lib_check build/fsr3lib/libffx_fsr3_vk.so
```

The shaders need `glslangValidator` (`glslang`; `glslang-tools` on Debian and Ubuntu), 8.13.3743 or newer for
`--target-env vulkan1.2`; tested with 16.6.0. `spirv-val` (`spirv-tools`), when present, checks every module.
`BUILD-INFO.txt` beside the library records the SDK commit, the hash of its files and the compiler, and AMD's
`license.md`, the library's MIT notice, is put there too. glslang's HLSL front end cannot compile the SDK's 16-bit
variants, which FSR 3.1 picks on GPUs with `shaderFloat16`, so those use the fp32 shaders. On an RX 9070 that costs
nothing measurable: 0.800 ms a dispatch against 0.806 ms with the 16-bit variants built by `dxc` (medians, 3840x2160
output at Quality), with the same errors in the check. No handheld has been measured.

The library differs from AMD's build in one filter. On GPUs whose subgroups run 32 to 64 wide, all of AMD's among them,
FSR 3.1 reads the Lanczos weights for its history from a look-up table. Built here, that path blurs fine detail: an error
of 0.040 on the check's still stripes, against 0.013 with the reference Lanczos. So `build.py` compiles those variants
with the reference, which FSR 3.1 uses on every other GPU. The cause is not found (`LUT_OPTION` in `build.py` has what
was tried), and whether AMD's own DLL blurs the same way has not been checked.

`tests/fsr3_lib_check.c` runs the library headless on a device with core features only and compares its output with an
analytic scene: still, panning and suddenly dimmed pictures, and a motion-vector check that zero vectors must lose. It
passes the flags the game passes for FSR 4, and turns on the library's argument checks: an error the library reports
fails the check, a warning is only printed. AMD's source drops these messages outside Windows; `build.py`
(`patch_sources`) passes them on. FSR 3.1 ignores the two flags for gamma-encoded colour; of the game's flags only the
one for an infinite far plane changes what it does.
It passes, with the Vulkan validation layer silent, on an RX 9070, a Ryzen 5 7600X's integrated GPU (both RADV) and
Mesa's CPU driver lavapipe, and also on SwiftShader. Without a GPU, name lavapipe's driver file for the run
(`VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json` on Arch): it takes 10 s on that Ryzen, 16 s on four of its
threads. `MESA_VK_DEVICE_SELECT=<vendor:device>!` picks among Mesa's GPUs.

The library needs two device features beyond plain Vulkan 1.2: `shaderStorageImageWriteWithoutFormat`, for the output
image, whose format the caller picks, and `shaderStorageImageExtendedFormats`. Its two pyramid passes also use subgroup
quad operations in compute shaders. The check stops with exit status 2 without any of these. Every other storage image is
declared with the format FSR creates it with, which `build.py` takes from AMD's resource descriptions, so
`shaderStorageImageReadWithoutFormat` is not needed; going by Mesa's source (not tested) its Intel driver offers that
one by default only from Gfx12.5 on.

AMD's Vulkan backend finds no memory on a device whose device-local memory is all host-visible, and cannot create a
context there; `build.py` (`patch_sources`) adds a fallback. SwiftShader is such a device, and going by Mesa's source
(not tested) so are Intel's integrated GPUs without LLC under the i915 kernel driver.

## Checks

Before a commit:

- `python tools/check_content.py --staged`: nothing game-derived is staged. CI runs the same check;
  `git config core.hooksPath .githooks` runs it before each local commit and refuses pushes to `master` or `main`.
- `build\<ver>\xcx.exe --selftest`: layout, dispatch table and host-function registry, without game files.
- `python tests/test_hooks_gate_test.py`: every test hook is reached only behind `TEST_HOOKS_ON()`, so the hooks cost
  nothing while off ([testing.md](testing.md)). `tools/build_game.py --no-test-hooks` builds without them.

Every pull request runs the PR checks workflow (`.github/workflows/pr-checks.yml`), with no game files; a `ci/<name>`
tag pushed to a fork, or a run started by hand, runs it without a pull request:

- the Windows and Linux release packages, built and checked as `release.yml` does, without publishing them;
- `tools/ci_tests.py`: the tests in `tests/` that need no game files, on both systems. A skip it doesn't expect
  fails the run. `python tools/ci_tests.py --list` shows what runs on this system and what is left out, and why. The
  long tests in its `TOGETHER` run up to four at once (`--jobs`), then every other test runs alone. The two parts
  are two jobs on each system (`--part`);
- `tools/pr_checks.py --base origin/master`: what the change adds, against its base. A patch site one set
  patches twice, two lines of one site that expect different original words (both stop the generator, which only runs
  with the game's modules), or a committed conflict marker fails it. It warns about a site or patch-page slot another set already uses, a new setting row
  (`runtime/cfg_rows/`) that `xcx.ini.example` lacks or gives another default, and patterns earlier reviews caught in the added lines (narrow
  Windows path calls, `open` without `O_CLOEXEC`, `setenv` while the game runs, unbounded string calls, `pacman -Sy`).

The build and test jobs also run on each push to `master` and twice a week, which fills the toolchain caches every
pull request restores: the downloads, the unpacked Linux LLVM and sniper SDK, and the built hactool, `xcx_xlate` and
Linux Tcl/Tk. `tools/ci_cache_keys.py` makes each key from the pins, patches and build scripts of what that cache holds,
so a change to any of them misses on purpose: a pull request that changes one builds it cold, and the next run on
`master` saves the new cache. The builds made with compilers that are not pinned (MSYS2's gcc, the .NET SDK) are made
again at least monthly. A pull request based on another branch restores only the caches whose keys match `master`'s.

The lifter (`recomp/`) and the CPU headers (`runtime/cpu.h`, `runtime/simd.h`, `runtime/simd_fp.h`) are checked against Unicorn. Every lifter
change passes these, all run with `.venv`:

| Test | Checks | Game files |
|---|---|---|
| `tests\diff\lift.py` | instructions sampled from the extracted modules; `--coverage` lists every word the lifter rejects or traps | yes |
| `tests\diff\simd.py` | the whole FP/SIMD encoding space; `--v-locals 8` through the V-locals accessors | no |
| `tests\diff\atomic.py` | exclusive load/store sequences and ARMv8.1 atomics | no |
| `tests\diff\func.py` | whole functions as the generator emits them, loops, jump tables and calls included (calls go to a stub that checks the registers at the call) | yes |
| `tests\flags_check.py` | the function-local flag helpers of `runtime\cpu.h` against its packed ones | no |
| `tests\fcmp_cond_check.py` | the direct FCMP conditions of `recomp/flags.py` against the packed flags | no |
| `tests\tbl_check.py` | TBL/TBX of `runtime\simd.h` against the byte loop | no |
| `tests\vlocals_test.py` | the V-locals rewrite of `recomp/vlocals.py` on made-up functions | no |
| `tests\fpslim_check.py` | the scalar and vector FP ops against those before the TotK Recomp ports, under every FPCR mode (reads the old headers from git history, or `--base-dir`) | no |
| `tests\save_pages_check.py` | the save slot pages: name mapping, page range, label, names file, pad hook | no |
| `tests\save_pages_hook_test.py` | the C the save slot pages emit at the Save/Load screen's pad site | no |
| `tests\excl_mt.py` | the exclusive monitor helpers under contention and ABA, on several threads | no |
| `tests\jumptables_check.py` | `recomp/jumptables.py` against a Unicorn oracle; must report 0 disagreements on 2.0.0 | yes |

Screens are checked by replaying button presses and saving pictures of the window: [ui-testing.md](ui-testing.md).

On Windows, `xcx.exe --probe-vkdevice` reports the change in process private bytes during a temporary 64 MiB
device allocation. It requires a discrete GPU, VK_EXT_memory_budget and at least 256 MiB free on a device-only
memory type. A rise of at least 32 MiB counts as a charge. Other threads can affect the reading and some drivers
charge only on first use. An unavailable reading leaves the device test result alone. Normal launches skip the probe.

Runtime probes, each a mode of `xcx.exe` (the list is at the top of `runtime/main.c`): `--probe-kernel`,
`--probe-vkexec`, `--probe-nvn-tex` and `--probe-shader` cover most runtime changes. `--probe-cheats` checks the cheat
format and interpreter ([cheats.md](cheats.md)).

`tools\mitigated_run.py <cfg|shadow-stack> <program> [arguments]` runs a program with Control Flow Guard or hardware
stack protection (CET shadow stacks) forced on for that process alone, the way Windows Security's Exploit protection
can force them on a player's `xcx.exe`, without changing a setting of the PC. After a change to how guest threads end, run
`xcx.exe --probe-kernel` under both: its ExitThread test fails there when a thread leaves through the C runtime's
`longjmp`.

Shaders: `.venv-py314\Scripts\python tools\shader_census.py --version <ver> --translate` extracts every Maxwell shader
to `build\<ver>\shaders\` and runs it through the translator and `spirv-val`; failure groups go to `failures.txt`.
`tools\xlate_smoke.py` checks the translator alone, without game files.

## Reverse engineering (optional)

- Ghidra 12.1.2 with Adubbz's Ghidra-Switch-Loader in `toolchain\ghidra\` (JDK 21) opens the game modules (NSO).
- `tools\fetch_refs.sh` clones the upstream projects this port builds on into `refs\`, read-only.
