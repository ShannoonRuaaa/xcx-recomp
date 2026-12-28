# Discord Rich Presence

With the Discord desktop client running, turn on **Discord Rich Presence** on the Game tab (or set
`discord_rpc = 1` in `xcx.ini`). Discord shows "Playing XCX Recomp" with the project logo, game and port
versions and elapsed play time. The setting is off by default.

The project application and logo work without extra setup. To use your own, override `discord_app_id` (digits
only) and `discord_image` (an asset key containing letters, digits, `_` or `-`) in the `[game]` section of
`xcx.ini`.

A host thread connects to the first of Discord's `discord-ipc-0..9` pipes that answers and refreshes the activity
every minute. Turning the setting off or quitting the game closes the connection so Discord can clear the status.
`--probe-discord` sends a real activity once even with the setting off. It skips if no client answers.
