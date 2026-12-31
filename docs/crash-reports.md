# Crash reports

When a run goes wrong, the game writes `logs\crash.txt` beside `logs\xcx.log`. A player can attach it to a bug report as
it is, and F1 > Advanced > Make a bug report packs it with the logs. The eight newest reports are kept: a new one moves
`crash.txt` to `crash.1.txt`, and so on up to `crash.7.txt`.

Each report starts with the build's version line, the local time, a `Kind:` line and the log it belongs to, and ends
with that log's last 80 lines (a freeze report then gets its `Recovered after` line). A `crash.txt` attached by hand
holds paths as the log does; the bug report masks the user's own folders in it, as in the logs.

## Kinds

| Kind | Written when | What it holds |
|---|---|---|
| `crash` | an access violation, stack overflow, illegal instruction, device loss, an exception in another module, `abort` or a fatal runtime error | the exception, the mod whose code it was in when that is a [WebAssembly mod](wasm-mods.md)'s, the guest thread's registers and place, the host stack, the log tail; the process then ends |
| `freeze` | no frame was presented for `freeze_report` seconds (default 15) while the window was visible and in focus | every guest thread (its wait object, pc, lr, entry), every host thread the runtime started with its stack, the log tail; the game keeps running |
| `ended without a report` | at start-up, when the run before this one ended without a report and without a normal exit, and Windows recorded that end or the run had frozen | what Windows recorded about that process, and the last lines of that run's log (`xcx.1.log`) |

## Freeze report

A host thread wakes once a second and compares the time of the last present, which the runtime keeps for its hang
checks anyway, with the time now. So a frame costs nothing extra. The count runs only while the window is visible and
in focus; out of focus or minimized it starts over, since a game in the background may stop presenting. It also
starts over while the host's text entry (the new-game name box, a save page's name) waits for the player: the game
presents nothing of its own then, and the entry keeps the window's focus. Once the limit is reached it writes the report:

- **guest threads**: for each thread its priority, core and host thread, the object it waits on (kind, address, key,
  handle) or that it waits on nothing (running, sleeping or in a host call), and its entry, pc and lr as module+offset
  with the symbol where one is known. The kernel lock is tried for 2 s and never waited on, so a freeze inside the
  kernel does not freeze the report; without the lock the threads are not listed.
- **host threads**: every thread the runtime started (up to 256; more are counted), by name, with up to 16 frames of
  its stack as module+offset, and the lifted function a frame falls in. On Windows each thread is suspended for the
  moment it takes to copy its registers and the top of its stack (at most 128 KB), then resumed; the copy is read
  after that, so nothing waits on a lock the thread holds.
- the log's last 80 lines from before the report.

The game is never ended. When frames come back, the report gets the line `Recovered after N s`. At most one freeze
report is written per run; a later freeze adds the line `Frozen again later`, and counts when the run ends in it.

Setting: `freeze_report` in `[diagnostics]` of `xcx.ini`, or F1 > Advanced > Diagnostics > Freeze report: seconds
without a frame, 0 to 120, default 15, 0 turns it off. It applies at the next start.

Limits: the watch starts with the first frame, so a hang before the first present is not reported. Opening Task
Manager takes the focus, so a player who does that before the limit gets only the start-up report below. A load that
presents nothing for longer than the limit while in focus also produces a report; its `Recovered after` line tells it
apart. A crash while a report is being written waits for it, or takes over when the report's own thread crashed or the
report has not ended within 3 s. On Linux the host threads are listed by name only: reading another thread's stack is
not available there.

## Ended without a report

A game run writes `logs\running` with its process id and start time, and names that process id in its log. It
removes the file on every exit the game makes itself: the game's own exit, closing the window, the end of a `--seconds`
run, a crash report, Ctrl+C or closing the console, Windows logging off or shutting down, and on Linux SIGHUP, and
SIGTERM (Steam's Exit game) or SIGINT once the window is up. If the file is still there at the next start, the previous run ended in a way nothing in the process saw:

- a fail-fast: Windows ends a process with heap corruption (`0xc0000374`) or a failed security check (`0xc0000409`)
  at once, and no exception handler runs;
- another program ended it (Task Manager, an overlay, a driver);
- it froze and was ended from Task Manager, or Windows closed it as not responding (the run's freeze report, if it
  wrote one, is then `crash.1.txt`, and the start-up report says whether it had recovered from that freeze).

A report is written only with a sign of a crash: a record in the event log (below), or a freeze that run had not
recovered from. Without one, also after a freeze it had recovered from, another program ended the game on purpose (a
launcher's Stop or Close, Task Manager), so the start writes no `crash.txt`, only a log line (`crash: the run before this one (process N) ended without a report or a normal exit,
and ...: taken as ended by another program`). A launcher that asks the game to close first (closing its window, or
SIGTERM on Linux) leaves no file at all, unless the game was frozen (below).

The start-up report lists what the Windows Application event log holds about that process, between its start and
this start: Application Error (event 1000: the exception code, faulting module and offset) and Application Hang (event
1002), both matched by the executable's name and process id, and the Windows Error Reporting record (event 1001: its
parameters P2 to P8) that carries a matched 1000's or 1002's report id. File paths are left out. `wevtapi.dll` is loaded when the
report is written, so the game does not depend on it. Then come the last lines of `xcx.1.log` when that log names the
process; a run that wrote its log elsewhere (a tool's run) gets a line saying the log was not kept.

When the process named in the file is still running and started when the file says (a second copy started in the same
folder), the check leaves the file alone and writes nothing. A process id that another program has taken since is
not mistaken for it.

**A start that hung.** Before its first frame a run has no freeze watch. In a normal start with mods, a second thread looks
instead (`runtime/boot.c`, `start_watch`): when no frame has come and the start has been in the same part for 15 s (the mods)
or 60 s (any other part; waiting for the shaders isn't counted), it adds `start stopped` to `logs\running`, and takes that
back when a frame comes after all. No report is written. A run that ended with that note, or in a freeze it had not
recovered from, or that Windows closed as not responding, counts as hung and not as crashed: the next start asks whether to
run without mods ([when something goes wrong with a mod](mod-catalog/problems.md#if-the-game-stops-responding-as-it-starts)).
The mods' safe start leaves its `ended without a report` report out of its count of crashes. A run that is closed normally at
such a moment (the window's X, Steam's Stop on Linux) moves the file to `logs\running-frozen` instead of deleting it: the
next start asks as well, takes the file away, and writes no report.

Cost: one small file write at start and one delete at exit. After a run that ended without a report, the next start
also queries the event log once (well under a second as a rule). There is no setting.

Limits: on Linux, a SIGTERM in the first seconds of a start, before the window is up, ends the game with the file left,
so the next start logs it. Windows Error Reporting writes its records a few seconds after the end, so a start within
those seconds of a fail-fast may find none yet and only log it. Linux keeps no record of how a process ended that a
game can read without privileges, so there only a run that had frozen gets the report (with the previous log's tail).
On Linux an abort or a fault raises a signal the crash handler catches, so few crashes end that way.

## For developers

`XCX_CRASH_TEST=<present>[:<kind>]` crashes on purpose at that present, to check the reports (`runtime/boot.c`). Kinds:
`write` (default), `null`, `foreign`, `abort`, `fatal`, `freeze` (no present for 25 s, counted out of focus too: the
freeze report and its `Recovered` line) and `failfast` (ends the process the way Windows ends a corrupted one, so no
report now and the `ended without a report` one at the next start; SIGKILL on Linux, where the next start only logs
it), `hang` (no present ever again, counted out of focus too: a freeze that lasts until something ends the game) and `kill`
(ends the process the way another program would, `TerminateProcess`: no report now or at the next start, only its log line).
