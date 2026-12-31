# Play time

Open **F1 > Game > Stats** to see the time in this session and the total across all saves in this profile.
Each save already shows its own play time. The profile counter starts when the port begins counting and includes
the current session. It never reads or writes your saves, so loading an older save leaves the total unchanged.

## How it counts

One host thread wakes every second and adds the time since its last wake when the window has the focus and the game
presented at least one frame meanwhile. So the shader prewarm before the first frame, a window left in the
background and a hung game do not count; loading screens and the game's own menus do, as they present frames. One
wake adds at most two seconds, so a machine that slept with the game open adds two seconds, not the night.

A driven start, `--seconds`, an input script or a test key, is not play: it shows the total but adds nothing.

## Where it lives

The total is kept in `playtime.txt` in the profile folder, next to `account.uid` and the saves, so it stays with
them when the install is updated or moved. It is plain text, `total_seconds <n>`, written atomically every 30 s
while it grows and once more when the game exits. A crash loses at most 30 s. A file that does not read as that is
kept as `playtime.txt.bad` and the count starts again from zero; if the copy cannot be kept, counting stays off for
that run so a later write cannot replace the unread total. Files larger than 64 KiB are left untouched and
counting stays off for that run.

The Stats button is hidden when the counter is unavailable, for example if the profile folder is missing.
