# Surround sound

Xenoblade X mixes its sound for the speakers the console reports: stereo, or 5.1 on a console connected to a 5.1
system. **Speaker setup** sets which of the two the game hears from the PC. It is a row on the F1 menu's Sound tab and the
`[audio]` section of `xcx.ini`, and a change takes effect at once, while the game runs.

| Row | Key | Values | Default |
|---|---|---|---|
| Speaker setup | `speaker_setup` | `stereo` (*Stereo*), `5.1` (*5.1*), `auto` (*Automatic*) | `stereo` (*Stereo*) |

- *Stereo* is the game's own stereo mix, as before this row existed. Keep it for headphones and stereo speakers.
- *5.1* gives the game six channels (front left, front right, center, LFE, rear left, rear right), and the game
  writes its surround mix into them.
- *Automatic* picks 5.1 when the system's default playback device has six or more channels (a 5.1 or 7.1 speaker
  setup in the system's sound settings), and stereo otherwise.

Any other word means Stereo, with a line in the log.

## How it works

The game asks the audio system how many channels the output device has before it opens its sound output, then opens
that output with that many channels and mixes for them. The answer comes from this row; the output itself is an SDL
audio stream with the same channel count, which SDL hands to the system's device.

When the row changes while the game runs, the recomp fires the game's audio device notification, the event a console
fires when it is docked or undocked. The game then asks for the channel count again and opens its sound output again
with the new count. The old output is closed before the count is decided: SDL keeps a device at the channel count it
was opened with while any output is open on it, so the device has to close for the new count to reach it (and for
*Automatic* to see the device's own count rather than the old output's). When the count stays the same (*5.1* to
*Automatic* on a 5.1 device, for example), the game keeps its output and opens none, so the recomp opens the closed
output again itself, with the same channel count.

## Cost and limits

- No cost: the game mixes 5.1 itself, as on a console; the PC only passes the six channels on.
- There is no 7.1 mix: the game writes six channels, and a 7.1 system receives them in SDL's 5.1 layout.
- With *5.1* on headphones or stereo speakers, the system folds the six channels down to two. That is not
  the game's own stereo mix, so *Stereo* is the better choice there.
- A change while the game runs reopens the sound output, so sound already queued is cut off: a short break, as when
  a console is docked or undocked.
- *Automatic* reads the system's speaker setup at start and when a setting changes, not when the system's device
  changes (a headset plugged in, for example).
- The game decides what goes where. In the field it mostly uses the front and rear pairs; the center and LFE carry
  sound in some scenes only.
- `trace = audio` (or `XCX_TRACE=audio`) logs the level of each channel the game writes every 5 seconds, before the
  volume, which shows which channels carry sound.
