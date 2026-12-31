# 05 · Native Online screens v1

A loaded Lua mod can ask the game to reuse the four-card **squad screen** behind the Online menu's connect entry as the front end of the mod. The game draws, animates and navigates the screen; the mod decides what each choice does. The connect entry itself is not the mod's to open: it can be chosen early in Online mode Co-op and Hybrid (`docs/sim-online/coop.md`), whatever a mod registers. This page is the whole contract; the mod never touches game memory.

This works only on XCX DE 2.0.0, whose code the generator checks before it adds the hooks (`recomp/native_ui.py`). On any other build `host.online.register_addon` returns `nil,'unsupported'` and the game behaves exactly as before.

**No game text lives in this repository.** The docs, comments and tests describe the game's windows in plain words instead of quoting them, and the code finds the few game rows it borrows by table shape, row ID, length and hash (see "How the borrowed rows are found" below). Please keep it that way: describe a window, do not quote it.

## Register during init

Call after `host.settings.register`, from `init` (or the startup table the host passes to it):

```lua
local added,why=host.online.register_addon {
 version=1,
 create='host',
 join='join',
 leave='leave'
}
if not added then host.log('Online add-on not registered: '..why) end
```

The registration is the whole opt-in; the next section lists its fields and errors. There is one owner per process, claimed first come, first served, like the menu row.

## Register the add-on

The cards of the squad screen belong to the co-op add-on that the Online mode routes them to (`docs/sim-online/coop.md`). A mod registers as that add-on with one call during init:

```lua
local ok,reason=host.online.register_addon {
 version=1,
 create='host',
 join='join',
 friends='friends',
 leave='leave'
}
```

| Field | Meaning |
| --- | --- |
| `version` | Must be `1`. Anything else returns `nil,'unsupported'`. |
| `create`, `join`, `friends` | The id of a **button of your own page** (the `actions` you gave `host.settings.register`) that each handler runs. One of the three is needed. They are the add-on's `create`, `join` and `friends` handlers and serve the create, passcode and friends cards (`OPT_CREATE`, `OPT_PASSCODE`, `OPT_FRIENDS`). The first card (the quick match into a public squad) has no handler. |
| `details` | A table that gives the add-on the game's details screen: `details={start='button'}`, `start` being the id of a button of your own page that the screen's Start button runs. `details={}` opens the screen with no Start action. Leave it out for no details screen. |
| `leave` | The button that the add-on's `leave` handler runs. The card hooks call that handler when a create or join wait times out, and the details screen's Leave button calls it. Nothing calls it when the player leaves the squad any other way yet. |

The runtime fills one `OnlineAddon` (`runtime/host.h`) with C handlers that run the named button as an ordinary `ui.action` for your mod, and passes it to `online_addon_register` (see "The registration call" in `docs/sim-online/coop.md`). It returns `true`, or `nil,reason`:

| Reason | Meaning |
| --- | --- |
| `unsupported` | Unknown version, or an executable without the checked hooks |
| `full` | Another mod holds the registration, or this mod already registered an add-on |
| `unavailable` | Called outside init, or the host is shutting down |
| `refused` | The Online routing took no add-on: one is registered already, or the Online mode already applied |

A refused call takes the add-on's part of the registration back. Malformed values (an action that is not a string, empty, longer than 64 bytes or containing a NUL, `details` that is not a table, or none of `create`, `join` and `friends`) raise a protected Lua error and fault the owner.

## What happens when the player confirms a card

**Create card and join card.** The game raises its own confirmation window first (create asks to confirm making a private squad; join asks to confirm joining with a passcode). Cancel or Back closes it and nothing happens. Confirm queues the mapped button as an ordinary `ui.action` for your mod, exactly like pressing it on the **Settings** tab of the mod's page, **without opening the F1 menu**, and the squad screen waits for your answer for up to 20 seconds of real time, with the game's own busy window up until the wait ends (an answer that is known at once opens no window). The action runs on the mod worker; Lua never runs inside the game's UI thread. The event has the field `wait`, the number of the wait the action answers. Answer with `host.native_ui.report`, handing the number back as the third argument:

```lua
host.native_ui.report('ok', nil, e.wait)                          -- the screen returns to the four cards
host.native_ui.report('failed', nil, e.wait)                      -- the game shows its own failure window
host.native_ui.report('failed', 'Could not reach the host.', e.wait)  -- the same window with your own words
```

**One answer per wait.** Each wait has its own number, and only a wait that is still open takes an answer, once. A late answer of an attempt that has timed out therefore cannot settle a retry: its number is not the retry's. A report with no wait open, a second answer for the same wait, or another wait's number returns `false` and changes nothing. A report without the number returns `false` even while a wait is open, so always pass `e.wait`. When the wait times out, the add-on's `leave` handler runs (your `leave` button), so the attempt can be dropped and the add-on does not go on to host a squad that the game has called failed.

**The passcode for the join card.** After the player confirms the join window, the recomp's own text entry opens (a window on Windows, a field over the squad screen with SDL), not the game's keyboard, so no game memory is read or written for the code. It takes 1 to 64 letters, digits or hyphens (`ONLINE_ADDON_PASSCODE_MAX`, `runtime/host.h`). The text entry blocks, so it runs on a thread of its own; the squad screen keeps running behind it and the game reads no input until the entry closes. Cancel, or confirming with nothing typed, returns to the four cards and nothing is asked. Confirm hands the text to `join` (and to your mod's `join` action as the event field `text`); with a details screen it is also what the screen shows for a join that returned 1. Text that cannot be a passcode (a character other than a letter, digit or hyphen, or more than 64 characters) is not given to your mod: the join ends in the game's own "not found" window. Only one entry can be open at a time.

**A join while a session is up.** The session is native-only: only native code turns it on, with `online_ext_session(1)` (`runtime/host.h`). No call of a Lua mod does, so for a mod registered with `host.online.register_addon` the session is never on, this join never happens and your mod's `join` action always gets the typed `text`. For a native add-on: while its session is on (`online_ext_on()`) and the Online mode is Co-op or Hybrid with the add-on owning the join card and having a details screen (`ONLINE_ADDON_DETAILS` in `flags`), the card asks for no passcode: after the confirmation window the add-on's `join` is called with an empty text. An empty text is no passcode to look up: a native add-on's `join` answers 1 (the player is in that session) or 0 for it. A `join` that returns 1 shows the details screen in the in-squad mode with the passcode the screen showed for this session (an empty field when the session began with none). A passcode shown before the session began (the add-on starts its session after `create` answered) belongs to the session that follows; it is dropped when the attempt ends, by the screen's Leave button or by the add-on's `leave` after a wait that timed out or was left. A native add-on whose session goes on in another room gives the new passcode with `online_addon_session_passcode` (`runtime/host.h`), and the screen shows that one. With no session on, in another Online mode, or for an add-on without a details screen, the entry opens as above. There is no session flag of the screens' own: they read `online_ext_on()`.

A plain `failed` shows the game's own failure text for that card (create has one, join has another), each in the game's own message window. **A failure may carry the text to show:** 1 to 75 printable ASCII characters (a newline is allowed), valid only with `failed`; anything else raises a Lua error. The window is still the game's own (its frame, fonts and buttons); only the words come from the mod. The game has no way to take free text in that window, so the runtime keeps a small pool of three spare rows of the main message table (friends-list notices that no native screen of ours shows: ids `0x12ea`, `0x12eb`, `0x12ec`) and writes the text into one of them in the copy of the table the game holds in memory, in place and zero-filled, then lets the window show that row (`runtime/message_text.h`, `custom_message_id` in `runtime/native_ui_adapter.c`). Nothing is written to disk. The same text reuses its row, a new text takes the least recently used one, so up to three different texts are available at the same time and an older one is replaced when a fourth is used. The rows are looked for when the player confirms create or join (the first search can take a moment); if they are not found (a modified table; at most four searches are made in a session) the game's own text is shown instead. The rows hold the text of the language the game runs in, so their room differs by language: in English each takes 75 characters or more, in Chinese 52 to 64 bytes (every language's lengths are in `runtime/message_text.h`). A text is written only into a row with room for it; when none has, the game's own text is shown. Answering the window returns to the four cards (the game's own offline-fallback failure window is not used, because it leaves the squad screen). No answer in time is treated as `failed`. Leaving the screen during the wait (the player backs out, or the screen is replaced) also ends it: a later report for that wait returns `false`, and the add-on's leave runs once. `report` returns `true` when it was accepted and `false` for any mod that does not hold the registration, or when the text is not valid for the status; a mod that faulted or stopped receives nothing. A mod that is already faulted or stopped when the player confirms is not asked: its handler refuses and the failure window follows. A mod that faults after Confirm sends no answer, so the screen stays on the busy window for the full 20 seconds, then shows the failure window; answering that window brings the four cards back.

**A toast with your own words.** While the native squad screen is open, `host.native_ui.toast(text)` shows the game's own toast (the red "not available offline" one) with the mod's text, for example while the action runs:

```lua
host.native_ui.toast('Creating a squad...')           -- the game's toast, your words
host.native_ui.toast('[ST:col p1=red ]Oops')          -- the game's own text markup passes through (this one is red)
```

The text is 1 to 46 printable ASCII characters on one line (a longer one, a newline or anything else raises a Lua error); it returns true when accepted and false for another mod or no registration. The game has no way to take free text in a toast either, so the runtime borrows the text of that offline toast itself: it writes your words over that row of the game's notice table in memory (row `0x23e` of the notice table, found like the spare rows above), raises the toast the way the game's own squad screen code does (request `0x241` on the game's message manager), and puts the original text back four seconds of real time later (the toast itself is on screen for two to three). The game reads the text when the toast is shown, not when it is requested, so the row has to stay changed for that time. Consequences: only one toast shows at a time (a request made meanwhile waits and the latest one wins); the toast comes from the squad screen hooks, so it appears only while that screen is open; pressing the first or second card during those seconds shows your text instead of the offline text; the put-back also runs from those hooks, so a press inside those four seconds shows your text (the toast itself is up for two to three; in a test run a press right after it went away already showed the offline text), and if the player leaves the squad screen inside the four seconds the row stays changed until the screen is opened again, and the other screens that raise the same offline toast (the game requests `0x241` from at least three other places) would show your text meanwhile; and if the row is not found (a modified table) the request is dropped and the log says so. In every language the toast row has room for 46 bytes or more. Nothing is written to disk.

## The details screen

An add-on registered with `details` (`ONLINE_ADDON_DETAILS` in `runtime/host.h`) gets the game's own details screen after its create or join answered OK. Its parts are the game's: the passcode field, the timer with its label and countdown, and the Start and Leave buttons. The squad screen is hidden behind it and comes back when the player leaves. A create or join of an add-on without `details` behaves as before: the cards return to the four-card screen.

**What the screen shows.** Answer with the numbered report, with a table in place of the failure text:

```lua
host.native_ui.report('ok', {passcode='ABC-123', mode='created', field='ABC', label='Players:', status='1 / 4'}, e.wait)
```

| Field | Meaning |
| --- | --- |
| `passcode` | The code to give to other players: 1 to 64 letters, digits or hyphens. Optional. |
| `mode` | `'created'`, `'joined'` or `'in_squad'` (the already-in-a-squad explanation, with a return button in place of Start). Optional: the card decides (created for the create card, joined for the join card). |
| `field` | A short text for the passcode field: 1 to 6 printable ASCII characters. Optional; see the next paragraph. |
| `label` | Replaces the timer's label: 1 to 13 printable ASCII characters. Optional. Where it cannot be written (see "What hooks it") the label is left empty. |
| `status` | Replaces the countdown: 1 to 8 printable ASCII characters. Optional. |

In the in-squad mode (see "A join while a session is up"), with no `label` and no `status`, the timer slot shows a short "in squad" text of the recomp's own (from its text catalog, in the game's language) and an empty countdown; where that text cannot be written the label is empty too. The other modes keep the screen's own label and countdown. A plain `ok` opens the screen with an empty field and the mode the card implies. The report is the same numbered one as above: it is accepted only while its wait is open, once, and it is the `ok` answer, so a plain `ok` or a second report for the same wait is refused. A wait that timed out, a wait that is closed and wait 0 refuse it. Invalid fields raise a Lua error. `host.native_ui.details_status(text)` changes the countdown text while the screen is open (1 to 8 printable ASCII characters; `true` when accepted, `false` while no details screen is open and for an add-on registered without `details`).

When the handler of a native add-on returns 1 with no report of its own, the screen shows `create`'s passcode buffer (create) or the text the player typed (join), with the mode the card implies. An add-on that answers `2` and reports later passes the same through `online_addon_report_details(wait, &details)` (an `OnlineAddonDetails`, see `runtime/host.h`; `online_addon_details_status` changes the countdown).

**The passcode field.** The game's field was made for six characters. A passcode of up to six shows in it. A longer one does not: the field shows `field` (or stays empty) and the whole passcode is copied to the clipboard (`plat_clipboard_set`) for the player to paste. With no passcode the field shows `field` or stays empty; no placeholder code is made up.

**The buttons.** Start runs the add-on's `start` handler, which `host.online.register_addon` maps to the button named in `details={start=...}` (no handler: the button does nothing from the mod's side). Leave runs the add-on's `leave` handler. The in-squad mode's return button runs neither. Both handlers run on the game's UI thread inside the hook, so they return at once like the others. Closing the screen with Start leaves the Online menu, as the game's own screen does; Leave returns to the squad screen. The game labels Start "Start Game". That fits only the squad screen an online choice at the load's prompt opens, where Start goes on into the field (`sim_online_load_squad`). Opened anywhere else, the screen gets the game's own "Return to Game" on that button (main table row `0x1325`, the in-squad mode's label, in the language the game runs in), since there it only closes the screen (`details_start_label` in `runtime/native_ui_adapter.c`). The button's action is the same in both.

**What hooks it.** Three guest functions are hooked, each answers only while the adapter has the screen open and only from its one call site: the "still online?" query (yes), the countdown refresh (replaced by the status text, or the screen's own initial value) and the close (logged, never answered). The timer's label is a row of the game's message table, borrowed like the toast row and put back when the screen closes (13 bytes in English and French, up to 24 in Japanese and Chinese). When that row is not found (a modified table) or the label is longer than the row, the label's pane is emptied instead for as long as the screen is open, so the status text does not sit beside the game's own label.

**A session that ends.** When the add-on's session ends while the screen is up (`online_ext_session(0)`, or a new session in its place), the "still online?" query answers no. The game then shows its own window and closes the screen itself, from a second call of the close that the close hook takes as well: the squad screen comes back, and neither `start` nor `leave` runs. A screen that has seen no session keeps the yes, so a session that ends before the screen opens is not noticed.

**First card and second card.** The second card (the friends card) runs the `friends` button on Confirm after the game's press animation (no confirmation window, no `report`) when the add-on serves it. In Online mode Co-op the screen then opens with the cursor on that card instead of the first. The first card has no handler. Without a handler, or when the button cannot run, they are answered by the game's own "not available offline" toast instead of its online code, which would crash offline. A create or join card that the add-on owns but has no handler for (its option bit is set, the handler is empty) gets the same toast, not a Confirm that does nothing. Back, direction keys and every other input still use the game's handling.

Because there is no network service behind the screen, the host also answers the game's "is the online service available" questions with *yes* **only while an add-on is registered and the Online mode gives it a card**, and only from the exact call sites that the squad screen flow uses (for the card rows, only for a card the add-on has a handler for and is the create or join card). In Hybrid the connect option stays simulated online's, so the connect state machine's own question is left to the game's code, which simulated online answers (`online_owner(OPT_CONNECT)` is `OWN_SIM`). Nothing else about the game's online state, the save file or the story flags is touched.

**While the add-on's session is up.** This is native-only too (see the join above): a Lua mod's rows stay greyed. The main menu's Online rows ask two questions before they enable: "in an online squad?" (`main+0xc8960`, hook 7) and "online state ready?" (`main+0xc8908`, hook 10); offline both answer no. While `online_ext_on()` is true and the Online mode is Co-op or Hybrid with an add-on owning a card, both are answered through the answer table (`runtime/session_answers.c`, `docs/sim-online/coop.md`, "The answer table for the game's online checks"): one row per named caller, with the reason a yes is safe there. The rows are the enabled checks of the connect row (a yes to the question it asks: the row shows as already connected), the squad-change row, the member-list row and the ranking row (yes to both questions: they enable). Every other caller of the two questions gets the game's own answer, and so does every caller of the game's online check `main+0x4e3ae4` that is not named above (there is no yes for all callers). With Online mode Off or Simulated, or in Hybrid without a session, nothing changes. The log shows the rows when the session begins and each caller once (`session answers: main+0xc8960 from main+0x... gets up (native ui)`), so a run shows which other callers asked and got the game's answer. The HUD's Online globe is not driven by these questions.

## Routing per card

The screens above follow the **Online mode** (Game > Online > Online mode, or `online_mode` in `xcx.ini`). Each card asks the mode's routing table, `online_owner(OPT_*)` in `runtime/online_route.c` (`OPT_QUICK`, `OPT_FRIENDS`, `OPT_CREATE` and `OPT_PASSCODE` for the four cards; the table itself is in `docs/sim-online/coop.md`). What happens depends on who the table gives the card to:

| Routed to | What runs |
| --- | --- |
| `OWN_EXT` (the add-on) | The add-on's handler for the card, from `online_addon()`: `create`, `join` or `friends`, and `leave` when a create or join wait times out (not yet when the player leaves the squad). The add-on is the one `host.online.register_addon` registered. |
| `OWN_SIM` (simulated online) | The game's own code. Simulated online answers its request below the screen, and the hooks here step aside. |
| `OWN_GAME` | The game's own offline answer, which is the toast for a card that has nothing behind it. |

When no card is routed to the add-on (Off, Simulated, or Co-op and Hybrid without an add-on), the squad screen hooks step aside, as if no mod had registered the add-on. The handlers a mod gave `host.online.register_addon` say which cards it serves; a card with no handler is not offered to the add-on.

**The add-on's handlers.** `host.online.register_addon` (above) is the add-on's registration: the handlers it fills in hand the card to the action of your page, and answer `2` (pending) when the mod accepted the action, `0` when it did not. Until an add-on is accepted, Co-op and Hybrid run as Simulated.

A handler answers `0` (failed), `1` (done now) or `2` (pending). With `0` the screen shows the game's failure window. With `2` it keeps waiting for the mod's `host.native_ui.report`, as for any mapped action. With `1` the hooks answer for the handler themselves, using the report call below.

**Native code can answer too.** A native add-on registers with `online_addon_register` and needs no Lua side. Its answers go through two calls in `runtime/host.h`, so it does not include `mod_native_ui.h`: `online_addon_report` for a pending create or join, and `online_addon_toast` for the game's toast with its own words. The card hooks answer for a handler that returned `1` themselves. Both need an add-on registered with `online_addon_register` and no Lua owner or epoch; `online_addon_report` also takes only the open wait's number, once (below). The Lua `report` and `toast` keep their owner check.

The handlers (`create`, `join`, `friends` and `leave`) run on the game's UI thread, inside the squad screen hook. Return at once and hand slow work to a thread of your own.

```c
enum { ONLINE_ADDON_FAILED = 0, ONLINE_ADDON_OK = 1 };
unsigned online_addon_wait(void);
int online_addon_report(unsigned wait, int ok, const char *text);
int online_addon_toast(const char *text);
```

`online_addon_wait()` is the number of the open wait, 0 when none is open. Read it inside `create` or `join`, which run right after the wait opens, on the same thread, and pass it to `online_addon_report`. `ok` is `ONLINE_ADDON_OK` or `ONLINE_ADDON_FAILED`. `text` is the optional text of a failure window (NULL for none; valid only with `ONLINE_ADDON_FAILED`), with the same rules as the Lua `report`. `online_addon_toast` takes the same text as `host.native_ui.toast`. Both return 1 when accepted. The report is the only thing that ends the wait for a pending create or join: an add-on that only calls `online_ext_session(1)` gets the failure window after 20 seconds of real time. The report is accepted only while a wait is open, and takes one answer per wait. A report with wait 0, with the number of a wait that has closed, or with a wait that already has its answer returns 0 and changes nothing. When the wait times out, the add-on's `leave` handler is called once: the add-on must drop the attempt then and report nothing more for it, since a report that arrives after a retry has begun names the old wait and is refused.

## How the borrowed rows are found

Three spare rows and the toast row are the only game rows the adapter ever changes. None of their text is stored here. The runtime scans the game's memory for the two message tables by **shape** (the BDAT magic, three columns, ten-byte rows, first ID 1, and 5,565 rows for the main table or 683 for the notice table, with the column types checked), reads each row by its **ID**, and touches it only when its string has one of the **lengths and FNV-1a hashes** recorded in `runtime/message_text.h`, one per language the game ships its text in (English, Japanese, French, German, Italian, Spanish, Korean, Simplified and Traditional Chinese; the game's Dutch and Portuguese read the Spanish file). It copies the row's original bytes into memory when it finds the row, so it can put them back, and writes into it only a text no longer than that row is in the language found. In a modified table the hash differs and nothing is touched. `tests/native_ui/message_text_test.c` checks all of this on made-up tables; setting `XCX_MESSAGE_TABLE` to the path of your own message table file, in any language, also checks the recorded lengths and hashes against it, without storing anything.

## What this does not do

- It does not make public matchmaking, short codes, friends lists or the first and second cards' own results work; the first card has no handler and always shows the game's offline toast, and the second card shows it unless the add-on serves it with a `friends` button. The cards themselves are not greyed: animation names tried on them had no visible effect.
- It adds no networking. What your action does is up to the mod and its provider.
- It does not call `leave` when the player leaves the squad. A timed-out create or join does, and so does the details screen's Leave button.
- It does not edit saved progression and sets no global unlock flag; nothing here changes the connect entry.
- It is not a general hook API. Eleven functions of one pinned build are checked by build ID, executable hash and original instruction words at generation time; another build gets no hook, and a mismatch on the pinned build stops the generation.

## For maintainers

`recomp/native_ui.py` is the catalogue (hook ids, entry addresses, the guarded caller of each) and the validator. The generator inserts `if (rt_native_ui_hook(id, c)) return;` at the entry of exactly those eleven functions of the main module (the seventh, the game's message post, is guarded to the one call inside the failure state and only swaps that window's message id for a spare row holding the mod's text; the eighth to tenth belong to the details screen, below; the eleventh is the "online state ready" question, answered only through the answer table by caller); a code patch on a checked word stops the generation (`recomp/hook_checks.py`). `runtime/native_ui_adapter.c` answers the connect entry's story question (hook 0) only from its call site and in Online mode Co-op or Hybrid. The other ten hooks answer only from their call sites and only while an add-on owns a card (the details screen's three also only while that screen is open; hook 7 and hook 10 also answer through the answer table, by caller, while the add-on's session is on in Online mode Co-op or Hybrid): `rt_native_ui_route_read()` reads the route from `rt_boot`, right after `sim_online_init()`, and again when the Online mode changes in the run, and each hook tests that one flag first. The registry is `runtime/mod_native_ui.c`; the native intent path is `mod_ui_native_intent_submit` in `runtime/mod_settings.c`. Tests: `python tests/native_ui/check.py [--sanitize]` and `tests/hook_sites_test.py`.
