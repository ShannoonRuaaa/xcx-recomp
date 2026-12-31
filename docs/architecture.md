# Architecture

How the Switch build of *Xenoblade Chronicles X: Definitive Edition* becomes a native Windows x86-64 program. The upstream projects it builds on are listed under Credits in the [README](../README.md).

## Starting points

Two MIT projects cover different halves of the problem:

| | LAS Recomp | MacNativeGames |
|---|---|---|
| Game | *Link's Awakening* | *Xenoblade Chronicles X: Definitive Edition* 1.0.0 + 2.0.0 |
| CPU | ARM64 lifted to C, runs on x86-64 | Original ARM64 code runs directly on Apple silicon |
| OS boundary | IPC services and SVCs | ~163 `nn::*` SDK functions replaced by symbol, 38 SVCs |
| Graphics | Own NVN layer on Vulkan, own Maxwell translator | NVN front end + Metal 4 back end, Ryujinx translator |
| Useful to us | Lifter, NEON-to-C lowering, Windows memory layer, tests | Everything XCX-specific: host behaviour, NVN front end, version tables, patches, shader list |

MacNativeGames cannot run on x86-64 as is: its CPU path executes ARM64 code natively. LAS Recomp's host only covers what *Link's Awakening* calls. The port takes the CPU half from LAS Recomp and the game half from MacNativeGames, and writes the parts neither has: a lifter that scales to XCX, and a Vulkan back end for the NVN front end.

## Pipeline

### 1. Input

- The game with its 2.0.0 update, already extracted: a folder with `exefs/` and the RomFS, or a `.nup` (`installer/extracted.py`, `installer/nup.py`). XCX Recomp does not open packed game files.
- `tools/import_game.py` puts it into `build/extracted/upd` for a build from a checkout; Setup puts it into the install folder with the same steps.
- Verification: `tools/data/expected-xcx-*.json` hashes (2.0.0 ExeFS and merged RomFS).
- Supported version: XCX:DE 2.0.0, built with `--version upd` and `recomp/patches-upd.txt` (`installer/layout.py` keeps the version-check hook for any future update).

### 2. CPU: lift ARM64 to C

- Modules: `main`, `sdk`, `subsdk0`. `rtld` is dropped and linking is done by the host, as MacNativeGames does.
- Base: LAS Recomp's hand-written decoder (`lifter.py`) and NEON/FP lowering (`simd_c.py`, `simd.h`), MIT. Output: one C function per guest function, direct calls for `BL`, an address-keyed table for indirect branches.
- Rewritten for XCX scale:
  - generator runs in parallel processes, with bounded memory per worker;
  - jump tables resolved by our own symbolic pass instead of Unicorn, which keeps GPL code out of the shipped generator;
  - `LDXP`/`STXP` (128-bit exclusive pairs) supported;
  - no 64 MB limit on `main`; `subsdk*` loaded;
  - NZCV and the six most used general registers of each function kept in C locals instead of the `Cpu`
    (`recomp/flags.py`, `recomp/regs.py`): registers are stored back where they changed, before calls, SVCs and
    exits, and reloaded after them. A call reloads only X0-X18 and X30, as AAPCS64 has the callee preserve X19-X29 and
    SP; `gen.py --no-callee-saved-trust` reloads those too.
  - the eight most used V registers of each function kept in a local `u128 vr[32]` that clang holds in XMM registers
    (`recomp/vlocals.py`, the `RT_VLOCALS` accessors of `runtime/simd.h`, based on TotK Recomp): loaded at entry,
    stored where they may have changed before calls and exits, reloaded after calls. A function that passes the `Cpu`
    to a generator hook keeps every V register in the `Cpu`. `gen.py --v-locals 0` keeps them all there.
  - the `Cpu` addressed from `c + 128`: each generated function rebases its pointer (`rt_cpu_rebase`), so X0-X30 and
    SP (which sits in `x[31]`'s slot) take one-byte displacements. Callers pass the plain pointer.
  - FP results checked against a per-thread threshold in the `Cpu` (`fp_th_s`, `fp_th_d`, `runtime/cpu.h`
    `rt_fpcr_threshold`): a NaN result, one of magnitude exactly the smallest normal, and every result under a
    directed FPCR.RMode go to a slow path that redoes the op as ARM defines it. Code that creates a `Cpu` must call
    `rt_fpcr_threshold`; `rt_fpcr_sync` does after every FPCR write.
  - a B.cond right after an FCMP compares the FCMP's operands directly (`recomp/flags.py` `fcmp_cond`) instead of
    packing and testing NZCV.
- Coverage oracle: MacNativeGames' NSO rewriter lists every site where game code touches the OS (SVCs, TLS reads, counter reads, `x18`, exclusive windows, jump tables; 68,968 sites in TotK 1.4.3 `main`). The lifter must handle every one.
- Memory: guest address equals host address, all below 2^39 (IPC encodes 39-bit addresses). The heap, stacks and the alias region are reserved with `MEM_WRITE_WATCH`, so the graphics back end can ask which pages the CPU wrote since the last upload (`runtime/memory.c`).
- Indirect branches go through `rt_dispatch` (`runtime/dispatch.c`), which looks the target up in the address table and tail-calls it.
- Testing: LAS Recomp's differential harness, every lifted instruction class checked against Unicorn (test-only, never linked into the game).

### 3. Host

- Portable C from MacNativeGames: threads and synchronisation, IPC, memory services, fs/RomFS, time, account, applet, audio renderer and effects. The Apple pieces (mach VM, CommonCrypto, AudioToolbox, GameController) are replaced with Win32 and SDL3.
- SDK boundary at the `nn::*` function level, matching MacNativeGames. Only `audren:u` and `sm:` are real IPC services.
- Window, keyboard and mouse: Win32 (`gfx_window.c`, `input_win.c`). Gamepad and audio output: SDL3. Voice: libopus (BSD). Movies: the SDK's `movie::Decoder` is replaced by a host VP9 decoder over libvpx (BSD, static; `runtime/ov_movie.c`), because FFmpeg from MSYS2 is a GPL build.
- zstd: host `libzstd` (BSD, static) decompresses bundled archives and overlays (`rom_archive.c`, `bdat_merge_serve.c`, `map_overlay.c`, `glyph_art.c`).
- Settings and menu: every key with its default is in one table (`cfg.c`), collected from one row file per area or
  feature (`runtime/cfg_rows/`, its README; `tools/cfg_rows.py` writes the list of them the build includes), read from `xcx.ini` and `XCX_*` variables and written back when the in-game menu changes it. The menu and the performance overlay are Dear ImGui,
  drawn into the swapchain image (`runtime/ui/`); their text is in `ui_text.c` and `runtime/i18n/`.
- Discord Rich Presence (`discord_rpc.c`, after TotK Recomp's; [discord.md](discord.md)). A host thread speaks the
  documented IPC protocol over `plat_ipc_*` to the first `discord-ipc-0..9` pipe that answers, sending the game and
  port versions and the process's start every 60 s. Off by default. When enabled it uses the XCX Recomp application
  and logo unless overridden in `xcx.ini`. The IPC tests are in `tests/discord_frames_check.py`.
- Play time (`playtime.c`, after TotK Recomp's; [playtime.md](playtime.md)). A host thread adds one second at a time
  when the window has the focus and the game presented a frame, capped at two seconds a wake, and writes
  `playtime.txt` in the profile folder every 30 s and at exit. Game > Stats shows the total and the current run; a
  driven start (`--seconds`, an input script, a test key) shows it but adds nothing.
- OS calls the host makes go through `runtime/platform/` (`platform.h`, `win32.c`), so a Linux or macOS host adds one file instead of touching the rest. The split is not finished: `tools/check_platform.py` lists the Win32 uses left in the other files.

#### Threads and cores

Every guest thread is a host thread. XCX assumes Horizon's scheduler: three application cores, a thread runs only on a core in its affinity mask, and a higher-priority thread takes a core from a lower-priority one. The game keeps per-core data without locks and relies on that, so the host models it (`runtime/kernel.c`):

- Three virtual cores. A guest thread runs guest code only while it holds a core; the others wait in a priority-ordered list.
- Preemption. When a waiting thread has a better priority than a holder on a core it may use, exactly one holder is flagged. The holder checks the flag at its next SVC and at every indirect call (`rt_dispatch`: two loads when nobody waits), checks again under the kernel lock that a better thread still waits, and only then hands its core over. The indirect-call check comes from SavageWindRecomp's BotW port; checking only at SVCs left a better thread waiting up to 26 ms.
- Asynchronous preemption (from MacNativeGames 8bf0893, on unless `XCX_ASYNC_PREEMPT=0`). Game code can run for
  milliseconds with neither (`XCX_CORE_DIAG=1` measures it): a waiter that has spun 250 us suspends the holder and,
  if its host rip is in lifted code at host depth 0 (not inside a host call or SVC), moves it to `kern_ap_stub`, which
  saves the volatile registers and gives the core up there. A holder of a guest mutex counts at the priority of its
  best waiter, and one inside an SDK spin lock (TLR+0x100 `disable_count`) is not preempted: its interrupt flag is set
  and the switch happens at SVC 0x36. `XCX_ASYNC_PREEMPT=2` keeps those two without interrupting. The interruption is
  Win32 (SuspendThread, SetThreadContext); another host needs a signal handler there, as MacNativeGames has.
- Host work gives the core back. Queue submits, presents, GPU waits, shader translation, `nn::fs` calls and NVN memory pool setup run without a core (`NVN_BLOCKING`, `kern_core_away`), as the Switch blocks those threads in IPC, so a thread blocked in the driver or on a file does not hold up guest threads.
- Spin waits. Loops that only another thread can end (found by `tools/spin_waits.py`, the
  nxnative search; originally 857 in TotK 1.4.3 and 864 in TotK 1.2.1) send their back-edges through `rt_spin_gate`, which pauses the core once per pass and hands it to a
  waiter after 50 us of polling (`XCX_SPIN`, `XCX_SPIN_HANDOFF_US`).
- `XCX_FREE_CORES=1` turns the gate off, for experiments.
- The render job's command lists (`recomp/render_lists.py`, `runtime/render_lists.c`, 2.0.0 only). The game's render
  job runs on a worker thread and records render state into command lists, in two slots that the render thread flips
  once a frame before it replays the other slot. The game skips its wait for the job before a flip until the worker
  has started its first job, so in the first seconds a flip can land inside the job. Between a list's open and close
  the list then gets a size but no start, and its replay reads address 0 (a crash in `main+0x2a2c60`, more often on a
  busy PC); between two lists, a list can replay under another list's id for a frame. Entry hooks on the job and the
  flip keep the game's own rule from the first frame on: the flip waits while the job runs, the job waits while a flip
  runs; a waiting thread gives its core up. The cost is a few atomic operations per job and per flip, once a frame
  each; a flip waits only in the first seconds, for up to tens of milliseconds. A flip that has waited 2 s goes ahead
  and turns the waits off for the rest of the run (logged), so a job that waits for the render thread costs one stall,
  not a hang. The log counts the waits once, about a minute in. Test keys (environment only; either turns the test
  hooks on, [testing.md](testing.md)): `XCX_RENDER_LIST_WATCH=1` makes the flip not wait and logs the first eight flips
  that meet a running job; `XCX_RENDER_LIST_DELAY_MS=<ms>` (at most 1500) makes the first five list closes on another
  thread than the render thread, once it has flipped, wait that long first. With either key the log names lists that
  close in another slot than they opened in; together they bring the crash out in some boots.
  The same module keeps a second thread out of an open list. The recorders write at the slot's write pointer without a
  lock when the caller is not the graphics thread and a list is open; they don't check that the caller is the job. One
  of them, the free of a graphics resource (`main+0x2a1520`), is also called by the game's main thread for the buffers
  of a character's model that it drops (`main+0x284e40`). The game's online controller drops the models of other
  players' characters in the middle of play, so in an online or co-op session a free can land in the list the job is
  recording: the replay then never ends (a record of size 0) or crashes in `main+0x2a2c60`, or the job crashes while it
  records (`main+0x2a2670` clears a pointer in the list, takes it back and calls through it unless it is null). An
  entry hook queues such a free while a list is open, and the job records it at the end of that list. With no list open
  the free is made at once, as the game does itself. The cost is a short lock at each list open and close, at most ten
  a frame. Only this recorder is covered. By the code, the drop of a model can also reach `main+0x2a1ab0`, which no run
  has seen.
  The same module guards the map objects' frame step (`main+0x28ac40`, run every frame through a frame listener). It
  reads the map object manager that the render thread makes in the graphics setup queued for it at start, without the
  null check that the game's direct readers of that manager's pointer make. When the render thread is slow to start (a
  FIFO swapchain on a display that takes a present only every 250 ms, such as a virtual display with no monitor behind
  it), the step can run before the manager exists and would read near address 0. An entry hook skips the step while the
  manager is null and logs how many frames it skipped. The cost is one load per frame.

### 4. Graphics

- NVN front end from MacNativeGames (`nvn_api_*.c`, `nvn_obj.h`, texture layout and deswizzle). The game records command buffers through it; nothing reaches the GPU until the game submits.
- Vulkan 1.3 back end in place of MacNativeGames' Metal one. At `QueueSubmitCommands` the recorded NVN commands are replayed into Vulkan command buffers (`vk_exec*.c`).
- Memory pools. Apple's unified memory let MacNativeGames use the game's pools zero-copy. The back end imports the pools as host memory (`VK_EXT_external_memory_host`). On a discrete GPU, pools bound as buffers are mirrored in device-local memory and the pages the CPU wrote (write watch, above) are uploaded before a replay; idle pool regions are made read-only so the write-watch queries skip them (`vk_memory.c`). GPU-rendered textures are written back when the CPU reads them: on a pool invalidate, on a CPU copy, and for small targets once the CPU waits for a fence (`vk_texture.c`).
- Replay thread. `replay_async = 1` (*GPU frame prep on its own thread* on the Advanced tab) moves the replay off the submitting thread onto a queue at most one frame behind the game; reads of GPU results wait for the newest writer instead of draining the queue (`vk_backend.c`). It is off by default, except in the Steam Deck's device profile: there, where the game thread's CPU work is the limit, it raises the frame rate by about 36 to 39% with the limit at 60 ([steam-deck.md](steam-deck.md)).
- Snapshot at submit. With async replay the game can reuse vertex and storage data before replay reads it.
  This can stretch models into spikes during camera pans in crowds. Enable *Snapshot GPU data at submit* under
  *GPU frame prep on its own thread* on the Advanced tab (`XCX_MIRROR_COW=1`, off by default) and restart.
  It requires mirrored pools and async replay. First uses (and explicit flushes in lazy or fallback mode) still go through the replay path.
  - `XCX_MIRROR_COW_MODE=eager` is the default when enabled. The submitting thread queries write watch and copies
    dirty 4 KiB pages into staging. A concurrent write from another guest thread can reach the current copy.
    Write watch is already armed again, so the next submission captures that page again. The prologue skips
    overlapping GPU writes from earlier submissions that had yet to complete when capture began. A command may
    read input before overwriting it in the same submission, so those writes do not suppress the upload.
  - `XCX_MIRROR_COW_MODE=lazy` preserves the old contents of protected blocks on the first write. Try this if
    models still stretch. It protects whole blocks in recently written regions of recently used pools.
    `XCX_MIRROR_COW_BLOCK` sets the block size in KiB (4 to 2048, default 64). `XCX_MIRROR_COW_MIB` sets the
    saved-copy arena size (default 256 MiB). If the arena fills, replay reads the affected blocks late and logs a warning.
  - Eager mode reserves up to two 8 MiB host staging chunks at startup outside low-memory mode and caps staging at
    `XCX_MIRROR_COW_MIB` (default 256 MiB, 64 MiB in low-memory mode, rounded up to 8 MiB chunks, maximum 8192 MiB /
    1024 chunks). If staging reaches the cap or allocation fails, eager capture falls back to late live copies and logs
    a warning. See `runtime/vk_memory.c` functions `vk_mem_staging_start`, `eager_submit` and `eager_record`.
- Recorder thread. The Vulkan calls the replay makes into its command buffer are made by a thread of their own (`vk_rec.c`, after Savage Wind Recomp and LAS Recomp): each `vkCmd*` (and `vkUpdateDescriptorSetWithTemplate` of a set it binds next) copies its arguments into a packet of a ring and the recorder makes the calls in order; calls into other command buffers are made at once; the recorder also ends the command buffer, and the submit waits until it has. In the town on an RX 9070 the replay takes 17% less time on the submitting thread. `vk_recorder = 0` (*Recorder thread* on the Advanced tab) makes every call on the submitting thread. It is off by default on AMD GPUs, except on the Steam Deck, whose device profile turns it on with the replay thread: there the replay thread is the limit, and the recorder takes New Los Angeles from 46 to 58 fps with the limit at 60 ([steam-deck.md](steam-deck.md)).
- Uniform snapshot. The game rewrites per-object uniform blocks on other threads soon after it submits the frame
  that reads them, while the replay still records it. At the start of a submission's replay every uniform range it
  binds from CPU-written pools is copied, and the draws bind the copy (`vk_usnap.c`, after MacNativeGames'
  `XCX_UBO_SNAPSHOT`); without it, late draws read another object's matrix.
- Driver data. The NVN driver keeps a per-stage constant bank (c0) that shaders read for things like point size, dispatch size and base instance. The back end fills it the way the driver does.
- Shaders: the Ryujinx translator 1.3.2 with MacNativeGames' patches and ours (`tools/xlate/patches/`), built with .NET 10 NativeAOT as `xcx_xlate.exe` and run as a separate process. Its SPIR-V goes to Vulkan directly. `tools/prepare_shaders.py` (its census, `tools/shader_census.py`, reads the shader containers of the game's data archive) and `xcx.exe --prepare-shaders` translate and compile every game shader's default variant and the vertex shader variants play meets ahead of play (about 25,000 for 2.0.0), in the setup or in the background at the game's first start ([shaders.md](shaders.md)); the rest are translated on first use and cached on disk.
- Pipelines: `VK_EXT_graphics_pipeline_library` where the driver has it with fast linking (off by default on AMD's Windows driver for RX 6000 and older; `gpl` in `xcx.ini`). Shader stages are compiled ahead into libraries; a draw that meets a new state links them at once (fast link), and an optimised pipeline replaces the linked one when a background thread finishes it. Pipeline keys seen in play are saved and built at boot. A draw whose pipeline is not ready is skipped when one of its pass's targets was rendered in the previous frame, and waits otherwise, so one-shot passes are never lost; a full-screen draw is skipped as well rather than waiting (`XCX_PIPE_SKIP`); the stage libraries a waiting draw needs are built on idle workers in parallel (`XCX_PIPE_WAIT`). Without the libraries, a missing pipeline is built on a worker and the draw waits or is skipped by the same rule.
- Resolution. `resolution.c` rewrites the game's resolution table (`main+0x17fe914`) from `output_res`, uses patch sets (`resbuf`, `viewsize`, `scene`, `scenefull`, `uifit`, `rtguard`, `rtpool`) for buffer sizes, model views, `render_scale` and ultrawide interface scaling, and grows the GPU root heap, 0xa4 render-target pool and application pool to match. When the window is larger than the output, `vk_fsr.c` runs AMD FSR 1 (EASU,
  RCAS) on the present. `upscaler = rcas` (Bilinear + sharpen) keeps the bilinear blit in EASU's place and runs RCAS
  alone, at any size, the game resolution included.
- DLSS (`upscaler = dlss`, read at start; ported from TotK Recomp's `vk_dlaa.c`). NVIDIA DLSS through the driver's
  NGX core loaded at run time (no SDK code compiled in), with `nvngx_dlss.dll` next to the exe. `vk_upscale.c` is the
  part any temporal upscaler shares (the frame analysis, jitter, motion vectors, bias mask, work images and output
  pass); `vk_dlss.c` is the NGX backend behind its `VkUpscaler` interface (`vk_upscale.h`). DLSS replaces the
  game's FXAA draw, which is also its scaling draw: it reads the post-processed light target at the scene size and
  writes the output-sized picture the interface is drawn over (DLAA at render scale 100, upscaling below). The scene's
  draws get a sub-pixel Halton viewport jitter (full-screen draws excepted); camera motion vectors are reprojected from
  the scene depth through this and last frame's view-projection of the scene camera block (vertex c3, 0x300 bytes), in
  double precision on the CPU. Objects that move on their own get their own motion (`vk_exec_draw.c`, `XCX_DLSS_OBJMV`,
  on by default): the shader translator keeps last frame's position output (patch 0010), and a second pass redraws each
  moving draw into the motion target with an equal depth test, reading last frame's place. The game refills one matrix
  palette on the GPU before each animated model, so the pass first runs those writes again, each model's into a slice of
  its own, and keeps last frame's slices for the previous position. A menu's model view (Ground Gear, Fashion Gear) is a G-buffer of its own and
  gets a DLAA feature at its size; its scaling draw writes colour only, so `dlss_rgb.comp` puts DLSS's picture back under
  the target's own alpha.
- FSR 4 (`upscaler = fsr4`, read at start; `vk_ffx.c`). AMD FSR Upscaling 4 as a second backend of `vk_upscale.c`,
  through AMD's FidelityFX C API loaded at run time from the exe's folder (no SDK header compiled in): on Windows AMD's
  signed `amd_fidelityfx_loader_vk.dll`, which loads `amd_fidelityfx_upscaler_vk.dll` (FidelityFX SDK 2.4.0); on Linux
  `amd_fidelityfx_upscaler_vk.so`, fsr4up-vk's native build of the same shaders and networks. `XCX_FFX_LIB` names
  another path. At start it enables the device extensions the networks use where the GPU has them
  (`VK_KHR_cooperative_matrix`, `VK_EXT_shader_float8`: the FP8 network on RDNA 4; `VK_KHR_compute_shader_derivatives`:
  the INT8 ones; the library reads supported features, not enabled ones) and asks the library for its upscaler versions
  with the device: without a 4.x version (a GPU FSR 4 does not run on) it stays off and the game keeps its FXAA. Same
  inputs and output as DLSS: one FidelityFX context per scene and output size, created with the 4.x version, the gamma
  encoded LDR colour as non-linear sRGB with pre-exposure 1, the jitter and motion vectors as they are (scale 1),
  standard depth, the scene camera's near, far and field of view. The library views the images it is handed itself
  (level 0, layer 0, no depth-stencil view), so the depth goes in as an R32F copy and the light target as a copy when it
  is not level 0 and layer 0 of its image. The bias mask is not used as FSR's reactive mask (`XCX_FFX_MASK=1`, a test).
- FSR 3 (`upscaler = fsr3`, read at start; `vk_ffx.c`, the code of FSR 4). AMD FSR 3.1: it runs on most graphics
  cards and is lighter than FSR 4, the choice for a handheld that runs FSR 4 too slowly. The backend asks the
  library for a 3.1 version and adds no device extension, so the device is the one `upscaler = fsr` makes. On Windows
  it comes from FSR 4's DLLs; on Linux from a library of its own, `libffx_fsr3_vk.so`, built from the FidelityFX SDK's
  open source. Without it the game keeps its FXAA; `upscaler = fsr4` never runs FSR 3.1 in its place. The game also
  keeps its FXAA where the library cannot create a context: by the SDK's source, AMD's Windows DLL may be unable to on a
  GPU whose device-local memory is all host-visible (some integrated ones); the Linux library is built with that lifted.
  FSR 3.1 requires an exposure input: both get a 1x1 image of 1.
- Depth of field (`bokeh`, `vk_bokeh.c`, live, off by default). As the game's scaling pass begins (before DLSS and
  FXAA read the light target), three compute passes blur what is far away: a half-size copy in linear light with a
  blur radius from each pixel's distance (the scene depth through the scene camera block's projection), a disc gather
  that keeps sharp near objects out of the blur and weighs bright taps more (bokeh), and a full-size blend that keeps
  the game's own pixels where the radius is under half a pixel, blitted back into the light target. Its scene
  detection follows `vk_upscale_pass`; the interface is drawn later, so it stays sharp. The sky (depth exactly 1) stays
  sharp unless `bokeh_sky = 1`. The clouds, drawn over it without depth by one program (recognised by its guest code
  hash in `vk_exec_draw.c`), get their own row (`bokeh_clouds`): at their first draw the open render pass is ended and
  the light target copied, and copied again when the next pass begins; the difference is a cloud mask.
- Water reflections (`water_reflections`, live, off by default; [effects.md](effects.md#water-reflections)). A water
  shader's first draw while the row is not Off makes a second version of its SPIR-V (`water.c`, `gfx_shader_water`), found by
  the shader's structure, which marches the mirrored eye ray through the scene depth the shader already samples. The
  draw takes that version once its pipeline is built and the game's own until then. Its fields follow the support buffer
  (`WATER_SUPPORT_OFFSET`), in a buffer of the draw's own. `vk_water_hist.c` supplies the colors: last frame's scene at
  half size, taken as the post passes begin, and in one of its small levels a map of the sky by direction. At `1`
  (*Lakes and rivers*) the open sea, told by its shader having no cube map, stays the game's and the sky map is not kept;
  `2` (*All water*) does both.
- [Target Lines](target-lines.md) (the mod `target-lines`, `vk_lines.c`, live, off by default). A few triangles drawn into the
  window image after the draw that brings the scene there and before the interface's, so the interface covers them.
- Color (`color_*` rows, `vk_color.c`, after TotK Recomp's). On the SDR present, when contrast or
  saturation differs from 100%, a compute pass (`shaders/color_grade.comp`) applies them in that order to
  the crop rectangle of the game's image and writes an RGBA16F copy of its size, which FSR 1 or the blit then scales
  to the window; at the neutral values nothing is recorded. The HUD is adjusted with the picture; the F1 menu is drawn
  over the swapchain image afterwards and is not. An HDR10 swapchain uses the HDR pass below instead.
- HDR (`hdr = 1`, `vk_hdr.c`, after TotK Recomp's). The game's tonemap pass scales its r11g11b10f scene by the
  exposure gain, clamps it to 0..1 and grades it through a 16x16x16 LUT, writing back into the same image; FXAA draws
  that into the 8-bit window texture, which clips it, and the HUD goes on top. With HDR on, the tonemap's fragment
  shader (recognised by its constant and resource names, not a hash) runs as `shaders/hdr_tonemap.frag`: within the
  SDR white it is the game's, above it the LUT grades the colour scaled into range and highlights go on up to the
  display's peak, stored in the float image. The present takes the window texture and, where it shows the scene, adds
  back what the float image holds above the SDR white (a menu or movie frame, drawn without the tonemap, stays SDR);
  a compute pass turns that into PQ code values in Rec. 2020 for an HDR10 swapchain, which FSR 1 or the blit then
  scale; the in-game menu is drawn into an RGBA8 image and blended on at the HUD's white. The 8-bit picture becomes
  light through a 2.2 power (`hdr_gamma = 2.2`: the curve the game's grade encodes with, and how SDR displays and a
  Wayland compositor show SDR), not the piecewise sRGB curve, whose brighter dark tones look washed out next to SDR; the
  tonemap's highlights use the same curve (`hdr_gamma = srgb` keeps the piecewise one throughout). Without an HDR10 surface
  format (Windows with "Use HDR" off, a compositor without colour management) the swapchain and the tonemap stay SDR.
  `XCX_SHOTS` reads the window texture, so its pictures clip highlights in HDR.
- Occlusion queries never block the CPU; a result that is not ready counts as visible.
- XCX:DE 2.0.0's scanned `LBIM` textures use BC1–BC7 and uncompressed formats only (`R8`, `RGBA8`, `RGBA16F`), so BC blocks are uploaded directly and ASTC formats (`0x79`–`0x94`) are unmapped (`runtime/vk_formats.c`, `tex_vk_format`). Guest storage layout calculations (`runtime/nvn_tex.c`, `fmt_of`) keep the ASTC block dimensions.
- Draw state. A draw whose program, bound state and textures repeat reuses the previous draw's shaders and skips rebuilding its descriptor sets; descriptor sets are written through update templates (`vk_exec_draw.c`, `vk_pipeline.c`). Behind the previous draw's pipeline, a 1024-entry table of recent pipeline states (compared whole) catches draws that alternate between a few states. Every replay pipeline has the same dynamic state list, so with `XCX_DYN_DELTA` (on by default) a draw records only the dynamic state commands whose values changed since the last ones in the command buffer, across pipeline binds. Template writes to allocated sets go through the recorder thread's ring (`rec_update_tpl`, `vk_rec.c`) ahead of their bind, so the replay thread does not wait on the driver for them.
- Allocation: Vulkan Memory Allocator. Debugging: Vulkan validation layers, per-pass frame dumps (`XCX_DUMP`, `vk_dump.c`) and a flight recorder (`XCX_FLIGHT`), whose `frames.tsv` has the CPU time each frame of the thread that replays the draws (`replay_cpu_ms`: the replay thread with `replay_async = 1`, else the render thread, which then also does its own work) and of the recorder thread (`rec_cpu_ms`, 0 without it), from the threads' cycle counts on Windows and their CPU clocks on Linux. On Windows the sampling profiler (`XCX_PROFILE`) takes only those threads, with call chains, when `XCX_PROFILE_REPLAY` is set; `tools/prof_report.py` reads its output. RenderDoc cannot capture, because it hides `VK_EXT_external_memory_host` from the application.

Maxwell behaviour the back end has to match, and graphics issues found in other Switch ports: [maxwell.md](maxwell.md).

Why Vulkan rather than D3D12 or wgpu:

- The translator emits SPIR-V, which Vulkan consumes as is. D3D12 would add a SPIR-V to DXIL step; wgpu would add SPIR-V to WGSL through Naga and drop features the game uses (bindless textures, some atomics).
- LAS Recomp's Vulkan back end is a working reference on Windows.
- The same back end runs on Linux.

### 5. Toolchain

- Generated C: MSYS2 UCRT64 Clang + LLD. The generated code uses GNU extensions (`__int128`, `musttail`, vector types) that `cl.exe` cannot compile.
- Host code: the same Clang, C11.
- Builds: `tools/build_game.py` writes a Ninja file and runs MSYS2 Ninja. Every object is hashed before linking, because a faulty RAM module once flipped bits in stored objects.
- Analysis: Ghidra with the Switch loader, Capstone, `llvm-objdump`.
- Players: the installer ([installer.md](installer.md)) builds the game code on the player's machine with a bundled llvm-mingw, so no recompiled code is ever distributed.

