# Discord Rich Presence

The Game tab's **Discord** row shows "Playing XCX Recomp" with the elapsed play time in your Discord status while
the game runs, through the local IPC of a running Discord client. Nothing leaves the machine but the activity
itself. It is off by default.

XCX Recomp has no Discord application of its own, so the status needs one of yours:

1. Register an application at discord.com/developers and note its id (a snowflake, digits only).
2. Put it in `xcx.ini`: `discord_app_id = <id>`. Optionally upload art and set `discord_image` to its asset key
   (letters, digits, `_` and `-`).
3. Turn the row on in the Game tab (or set `discord_rpc = 1`).

Without an app id nothing connects; with one, a host thread connects to the first of Discord's
`discord-ipc-0..9` pipes that answers and re-sends the activity every minute. Discord clears the status itself
when the game ends. `--probe-discord` runs the same exchange once, without the game and without the setting being
on; it skips without a client or an app id.
