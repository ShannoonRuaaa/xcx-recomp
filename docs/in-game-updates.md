# In-game updates

A new release of XCX Recomp brings fixes and features, but nothing in the game says when one is out. With the update
check on, the game asks GitHub once a day whether a newer release exists and tells you where you already look: a card
on the title screen, and the version at the top right of the F1 menu, which opens the release notes.

The update window's **Update** button downloads the new release's Setup, checks it, and builds the new version in the
background while you are at the title screen. When you quit (or at once with **Restart and update**) your saves are
backed up, the new version takes the old one's place in a few seconds, and the game starts again at the title screen.
The version it replaced is kept, so you can go back to it. You can still run the newer `XCX-Setup.exe` by hand as
before; the window's **Release page** button opens the release on GitHub (in Steam's Game Mode it shows the address and a
QR code instead).

**Check for updates** (the F1 menu's Game tab, **Updates** group; `update_check` in the `[game]` section of `xcx.ini`):

| Value | What it does |
|---|---|
| `daily` (*Daily*, the default) | once a day, when the title screen shows, the game reads the project's list of releases |
| `off` (*Off*) | no check, no card, and (outside RecompLauncher) no plate; `update/state.json` is not even read |

Only `off` turns the check off; any other word means Daily. The setting applies at once.

## What you see

- **The title card.** When a newer release is out, a card in the corner of the title screen says so for at least 12
  seconds, once per release, in the game's language, a few seconds after the title screen comes up. When any release
  since yours is marked as an important fix, a second line says so. Open the menu while the card shows (F1, or Minus and
  Plus together on a controller: the card shows the buttons of whichever you used last) and the update window opens.
  Loading a save from the F1 menu is not a visit to the title screen: no card and no check then.
- **The version plate.** While a newer release is out, the version at the top right of the F1 menu shows the version
  you have and the one that is available ("0.2.1 available"), in amber for an important fix. Click it, or press Y on a
  controller or U on the keyboard, to open the update window. In the Game menu style the footer's hints add the same
  key ("See 0.2.1"); the Classic style has no hint line, so its plate names the key itself.
- **The status window.** With nothing newer, the version text has the same key beside it, and Y, U or a click opens a
  small window that says how the check stands: up to date, with when it last checked ("checked 5 min ago") and a
  newer release you skipped, if there is one; why the last check failed (no connection, an error from GitHub, GitHub's
  hourly limit for your network, an answer that could not be read, or a check that cannot run here: a game folder it
  cannot write to, or no curl on Linux) and when
  the last good check was; or that the check is off. **Check now** checks at once. It can be pressed once a minute, and
  while it waits it counts the seconds down; after GitHub's hourly limit it waits out the hour. When a check finds a
  newer release, the update window takes the status window's place. While the last update's old version is kept, the
  same key opens the window that offers going back, with the check's status and **Check now** in it ("Going back" below).
- **The update window**, over the F1 menu: your full version (with the build and the game version, as the F1 menu's
  version line has them), the new one, **Skip this version**, **Release page** (it has the cursor when the window
  opens), and the notes of every release since the one you have, newest first. When the important fix is not the
  newest release, the window says which one it is. B or Esc closes it. While it is up, the F1 menu behind it is dimmed
  and takes no clicks.
- **Release page in Game Mode.** In Steam's Game Mode (on a Steam Deck, or another PC whose session is gamescope) a
  browser usually doesn't show over the game, so **Release page** puts the release's address in the notes' place, as
  text and as a QR code to scan with a phone. **Back** (the same button), B or Esc returns to the notes. The same
  happens in a game you start inside `gamescope` yourself, and on a Linux system without `xdg-open`. Everywhere else, a
  Deck's Desktop Mode included, the button opens your browser.

![The title screen with a card at the top left: XCX Recomp 0.2.2 is out, the release title, and Press F1.](images/in-game-updates-card.webp)
*The title card (a test release list)*

![The update window over the F1 menu: the installed and new versions, Skip this version, Release page, and the notes.](images/in-game-updates-window.webp)
*The update window in the Game menu style*

**Skip this version** quiets that release and every older one: the card and the plate come back only for a newer
release. A download or a background build of it stops and a ready package is removed, so nothing installs when you
quit. The menu has no way to undo a skip; the next release shows as usual.

## Updating from the window

**Update** shows only when the release has a Setup package for your system (`XCX-Setup-<version>-windows.zip` on
Windows, the `.AppImage` on Linux) with a SHA-256 digest on GitHub, and never under RecompLauncher.

1. **Downloading.** The package downloads in the background, with its progress in the window. You can close the window
   and play on meanwhile; **Cancel** stops it and removes what was downloaded (it downloads into `update/download/`).
   Before it starts, the game checks that the game's disk has room for the package and the rebuild: on Windows the zip,
   its unpacked files (about four times the zip) and 2 GB; on Linux the AppImage and 2 GB. A release that lists a
   package over 2 GB is not offered.
2. **Checking.** The whole file's SHA-256 must match the digest GitHub lists for it, and its size the listed size. A
   file that does not match is deleted.
3. **Preparing.** On Windows the package is unpacked into `update/setup-<version>/` in the game folder; on Linux the
   AppImage is put there. `xcx-ready.json` in that folder marks it whole and checked.
4. **Ready.** From now on the new version builds in the background ("Building in the background" below), and quitting
   the game (closing the window, or the game's own exit) installs it: Setup waits for the game to close, backs up
   `profile/` to `update/save-backups/`, swaps the built version in (or, while the build is not done, rebuilds the game
   in place) and starts it again. With the background build off ("0.2.1 is ready: it installs when you quit.") the
   quit always rebuilds in place. **Restart and update** does the same at once;
   in the world it asks first, as F1's Restart does, because anything since the last save is lost. **Don't install**
   removes the prepared package, and quitting then changes nothing. A ready package stays ready across restarts: it is
   not downloaded again. **Update** for a newer release replaces a package still ready for an older one. With **Check
   for updates** off, a ready package waits: it installs at a quit once the check is on again.

If anything goes wrong before the game quits (no connection, a broken-off download, a checksum that does not match, too
little room, a file that cannot be written, a package that cannot be unpacked) the window says so and offers **Try
again**: nothing in the game folder has changed. A package is installed from once: as the game starts Setup's update
mode, it writes `xcx-started.json` beside the package's ready mark. When that update ends without the new version
(Setup stopped, or the new release needs your game files again, for a new game update for example), the next start
removes the package, and the window says what happened and offers **Update** again; for game files it asks you to run
XCX-Setup by hand. An update that sends no answer at all (stopped before it began) counts as ended after two hours. No
quit starts a failed update again. If Setup's update mode can't be started after **Restart and update**, the game
starts again as F1's Restart does. Setup's own record of the run is `update/result.json` ([installer.md](installer.md),
"Updating from the game"). After a successful update the game removes the package it downloaded, except when its Setup
is still needed: after a switch that kept the old version, for going back, and after an update in place, to make mods
with a `.wasm` ready ([wasm-mods.md](wasm-mods.md)), until a later update brings another or you press Play in another Setup.

On Linux the AppImage mounts itself through FUSE; where `/dev/fuse` or `fusermount` is missing (some containers), the
game asks it to unpack itself into a temporary folder and run from there instead.

## Building in the background

Once a package is ready, the new Setup builds the new version into `update/staged/` beside the game (its `--stage`,
[installer.md](installer.md), "Updating from the game"), so the switch at quit is a swap of a few seconds instead of a
rebuild of some minutes.

- **At the title screen it starts by itself**, at the lowest priority (Windows' idle class; on Linux nice 19 and the
  lowest autogroup weight), with only as many compile jobs as the memory left free beside the game holds. The window
  shows how far it is, and that it pauses once you load a save.
- **Once a save is loaded it steps aside**: the game asks Setup to stop, and Setup ends its tools at once, so their
  memory and processor time go back to the game. It goes on where it stopped at the next title screen (Return to Title,
  or the next start). In the world the window offers **Keep building while I play**: then it runs on at the lowest
  priority with a quarter of the processor's threads (at least one; two on a Steam Deck), so the game comes first.
  **Pause the build** steps aside again. A build never outlives the game: Setup also stops when the game ends.
  On Linux without FUSE (the AppImage then runs unpacked, as above), a compile running as the game ends may go on
  until it finishes by itself.
- **When it is done**, a card says so ("XCX Recomp 0.2.1 is ready", in the look of the title card; also in the world
  when you kept the build going there, and never over F1), and the window
  says "0.2.1 is built: it switches in a few seconds when you quit." Quitting, or **Restart and update**, then starts
  Setup's swap (`--apply-staged`): it backs up the saves, swaps the new build's files in by renames, keeps the ones it
  replaced in `update/previous/`, and starts the game again. A build finished in an earlier run is found again at the
  next start.
- **A quit before it is done** installs the update the long way, as above: Setup's update mode rebuilds in place.
  The same happens when the background build failed (the window says so in amber), when another Setup kept it from
  running for about twenty minutes, and when the build can't be swapped in at the quit (the install changed since:
  Setup was run by hand, say); it is not tried again in that run.
- **Shaders**: with "Prepare shaders" set to now, the staged build prepares its shader seed as "background" instead,
  so the new version translates its shaders at its first start while you play; the swap stays a matter of seconds.
- **Room**: the build takes the room of a second game build (several GB) in `update/staged/` until the swap, and the
  replaced version stays in `update/previous/` afterwards. `update/staged/` also stays after **Don't install** or
  **Skip this version**, until the next update replaces it.
- No background build with **Check for updates** off (the package then waits, as above) or under RecompLauncher.

## Going back

After a switch the version it replaced stays in `update/previous/`, and the Setup that made the switch in
`update/setup-<version>/`. While nothing newer is out, the version in the F1 title strip reads "0.2.1 · 0.2.0 kept", and
Y, U or a click opens the window with **Go back to 0.2.0**, and under it how the check stands and **Check now**, as in
the status window. The press asks first (a second press goes), then the game closes, Setup's `--rollback` backs up the
saves and swaps the kept version back in, and the game starts again on it. Only one version is kept: the next update
replaces it, and an update installed the long way (a rebuild in place) keeps none. After going back the newer release
shows as available again; **Skip this version** quiets it. After going back, `update/previous/` holds the newer build
until the next update replaces it. With **Check for updates** off the game does not offer going back: the status window
says the check is off. A going back that Setup refused (the kept version was made for other game files, say) is not
offered again.

Starting F1's **Restart** (after a mod change) while an update is ready restarts the game without updating it; the update
then runs at the next quit.

## What's new

The first time the game starts after an update, a **What's new** window opens over the title screen for the version you
now have: its highlights, the people who made the release, and every change, by area. It shows by itself once per
version, works offline, and works the same when RecompLauncher did the updating.

- **Highlights** are cards at the top. A highlight that adds a setting has **Try it**: it closes the window and puts
  the F1 menu's cursor on that setting, on whichever tab has it. When no tab shows it (a setting this system or Menu
  style hides), F1 stays on the tab it was on.
- **The release's contributors** are named on their own strip under the highlights, in at most three lines (a longer
  list ends in "+N"). The strip links to the F1 menu's **Credits** tab: choosing it closes the window and leaves F1
  open there.
- **Every change**, by area (Crashes, Graphics, Game and menus, ...), fills the pane below; the mouse wheel, the
  right stick on a controller (the further it is pushed, the faster), or Page Up and Page Down scroll it, as in the
  update window.
- B or Esc closes the window: over the title screen that leads straight back to the title, with no F1 menu in between.
  The title screen's update cards wait until then.
- After **Try it** or **Credits**, the F1 menu's next B or Esc comes back to What's new, once, with the cursor where it
  was; the footer names it (in the Classic style, the line at the bottom left). Another tab, or closing the F1 menu,
  drops that, and B closes the menu as usual.
- **To open it again**, press Y on a controller or U on the keyboard in the F1 menu, or click the version at its top
  right: the window that opens has a **What's new** button (a small screen may have no room for it in an update window
  full of build progress). Under RecompLauncher the same key opens What's new at once.

**What's new after an update** (the F1 menu's Game tab, **Updates** group; `whats_new` in the `[game]` section of
`xcx.ini`): `1` (*On*, the default) or `0` (*Off*: never). The setting does not depend on the update check.

The notes come with the release, not from the network: Setup writes `whats-new.json` into the game folder when it
installs or updates a release (`installer/whats_new.py`), from the release's changelog fragments. Test builds carry
none, so they never show the window. A release candidate's notes match only that candidate: `0.3.0-rc1` and `0.3.0`
are different versions, each with its own notes and its own first start. The game keeps the version it last started on
in `update/whats-new-seen.txt`; a start on another version with notes for it shows the window, and the window records
the new version as soon as it opens. Going back to an older version counts as another version too, and so does a start
with nothing recorded. A start with What's new off records the version all the same, so turning it on later never
brings up an older release's notes. Notes with neither highlights nor changes (a release of only documentation and
internal changes) show nothing. When the game folder can't be written, the record can't be kept and the window shows at
every start, like the update check's own state.

![What's new at the title screen: three highlights, the release's contributors and the changes by area.](images/in-game-updates-whats-new.webp)
*What's new in the Game menu style (a test release)*

## What is sent

One request a day to `api.github.com`, for the project's public list of releases. Nothing about you or your game goes
with it. **Update** downloads the release's Setup package from GitHub; nothing is sent with that either. Drafts and
pre-releases are left out, and so are tags that are not a plain version number. After a failed check (no connection,
GitHub busy) the game tries again at the next title screen at least an hour after the failed try, or at the next start;
after GitHub's hourly limit, the next start waits out the hour too. The answer is kept in `update/state.json` in the
game folder, so the plate and the notes show at once on the next start, even offline. The file also keeps how the last
check went, so the status window can say so after a restart.

GitHub allows 60 requests an hour without sign-in, shared by everyone behind one address (a household, a school, a
café). The game tells that limit apart from other refusals by the answer's `X-RateLimit-Remaining` header.

## RecompLauncher

When RecompLauncher starts the game (it sets `RECOMPLAUNCHER`), the game never checks: the launcher keeps the game up
to date and its rules ask games not to check for updates themselves. The plate still shows, whatever the setting: it
reads the full version text, then "· RecompLauncher", and opens What's new for the installed version (when the
install has its notes; otherwise nothing). The Check for updates row is grayed out with
"RecompLauncher keeps this game up to date.".

## For release makers

A release whose notes contain the line `<!-- xcx: critical -->` is shown as an important fix, to everyone whose version
is older than it, even after newer releases without the marker. The marker is an HTML comment, so the release page on
GitHub does not show it. The notes are drawn in the window from their Markdown: headings, lists, bold and the text of
links. HTML comments and tags are dropped, and anything else shows as plain text.

The window shows the notes down to the line `<!-- xcx: window end -->`; without that line it shows all of them. The
players' part and the short section for contributors are above it. What is below it (the collapsed list of documentation
and internal changes and the list of pull requests) is only on the release page. `tools/gather_changelog.py` prints the
line where it belongs (`changelog/README.md`, "For contributors"). An important-fix marker counts wherever it is.

For tests, the environment variable `XCX_UPDATE_FEED` (an https URL or a local file in the shape of GitHub's releases
API; it is not an `xcx.ini` setting) replaces the GitHub request, and every title screen then checks. The answer, the
skip and the card then live in `update/state-test.json`, so a test never touches the player's `update/state.json`.
`tests/update_check/feed.json` is such a file. A test feed's assets may name local files (`file:<path>`) instead of
https links; `XCX_UPDATE_TEST_SLOW_MS` slows such a copy down (milliseconds per 64 KB) so the progress can be seen.
With a local feed file, `XCX_UPDATE_FEED_ANSWER` stands in for the server's answer: `offline`, or an HTTP status (`403`
and `429` as GitHub's rate limit sends them, others as an error; `200` reads the file).

`XCX_WHATS_NEW_TEST` (environment only) names a notes file in the shape of `whats-new.json` that is shown whatever
version it names; its record lives in `update/whats-new-seen-test.txt`. A driven start (`--seconds`,
`XCX_INPUT_SCRIPT` or any test key) without it neither shows What's new nor records the version, so a scripted run in a
player's folder never uses up their window.

### Highlights in a release

A changelog fragment proposes itself as a highlight with a `highlight: <title>` line, and may name the setting it adds
(`setting: XCX_KEY`, which gives the card its Try it); `changelog/README.md` ("Highlights") says how. The release
picks one to three of the proposals (`--highlights`); without that it has none and the window shows the notes alone.
The game offers Try it only for a key among its own settings, so a key a later change renamed or removed gives a card
without the button. The window does not draw pictures: the packages carry none yet, and a `picture:` line is ignored.
