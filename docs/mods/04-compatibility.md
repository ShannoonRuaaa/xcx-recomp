# 04 · Compatibility and troubleshooting

## Versions and capabilities

The package manifest requires `api=1` or `api=2` (game events and actions, [lua-mods.md](../lua-mods.md); releases 0.2.0 and 0.2.1 accept only `api=1`), `language=lua55-basic-v1` and a three-component numeric package version. Settings schema 1 and optional action declarations use the existing Lua API 1. Menu registration has its own explicit version 1 and location `online`. Native lifecycle ABI 1.0 and command/status ABI 2.0 are distinct exact-version C interfaces; neither silently falls back. Provider manifest schema 2 requires the generic host-service and actual game version when you select that schema. Schema 1 does not carry those compatibility fields. Source-only packages have no native ABI/build requirement.

| Capability | Status | Boundary |
| --- | --- | --- |
| Source package discovery/activation, bounded Lua startup/events and shutdown | Implemented; experimental API | Restricted per-owner state, startup loading |
| Typed settings, Retry save, copied action/status pages | Implemented; experimental API | The **Settings** tab of the mod's page in the Mod Catalog; eight fields/eight actions |
| Game events; items, notices and the mod's own flags | Implemented; experimental API | `api=2`, release 0.3.0 or newer; XCX DE 2.0.0 only |
| Native provider lifecycle and typed asynchronous commands | Implemented/tested on Linux; experimental trusted native ABI | Explicit activation; platform binaries; no hot unload |
| Online child registration v1 | Implemented; experimental API | XCX DE 2.0.0 only; one extra entry |
| Native providers on Windows | Pending native validation | Portable source/runner is not execution evidence |
| Arbitrary menus/widgets/functions or unrestricted hooks | Unavailable | Needs a separately reviewed shared adapter |
| Actor/player/combat/quest/save manipulation | Unavailable | Lua gets only the events and actions above |
| LAN/internet Co-op or gameplay synchronization | Unavailable in the loopback package | Transport-connected is not gameplay-ready |
| More menu locations, independent concurrent controller pages | Proposed, not implemented | Requires contracts and capacity/lifetime validation |
| Hot reload/unload | In the Mod Catalog | Turning a mod with a `mod.json` off and on starts its script again ([when](../lua-mods.md)). A `mod.ini` mod applies at the next start, a change made in XCX Setup when a mod is next turned on or off in the game, or at the next start |

The Lua implementation is 5.5.1 with four recorded upstream fixes applied to a build copy; the language profile exposes selected base/string/table/math operations. `io`, `os`, `package`, `require`, `debug`, dynamic loading, arbitrary filesystem/network access and coroutine services are excluded. Each package has bounded memory/source/instructions and protected callbacks. The host dispatches startup, settings, UI actions, provider events and, with `api=2`, game events; there is no per-frame callback. Host logs are bounded to 16 messages per state, so prefer state transitions over counter spam. See [Lua reference](../lua-mods.md) for exact limits and [provider/action reference](../provider-actions.md) for aggregate fairness.

## Troubleshoot

- **Not listed:** check the selected absolute mods root, catalog/enabled IDs, folder/manifest ID agreement and source files. Discovery is not permission to execute.
- **Disabled:** turn it on in the Mod Catalog, or turn it on in XCX Setup or add the stable package ID to enabled.txt and restart. A catalog line alone does not enable it.
- **No settings page, or rules that do nothing:** a mistake in `mod.json` leaves out the whole part. [Check the files](06-test-your-mod.md#check-the-files): it names the mistakes it finds, with their lines.
- **Incompatible/faulted:** read the bounded page diagnostic and instance log. Check API/language/version/dependencies; a faulted owner stays quarantined until the game restarts, or it is turned off and on if it can switch in play, or until the next save load when it stopped in a game event (`api=2`).
- **Save failed:** session value remains; Retry save repeats persistence. Restore a writable safe settings directory. Do not overwrite rejected startup settings manually as a hidden recovery step.
- **No Online shortcut:** check version/location, page ID and init timing, then unsupported/full/unavailable. Only one slot exists; the mod's page in the Mod Catalog still works. The executable must have the checked generated adapter.
- **Provider unavailable:** enable the Lua package and its separate owner/provider association, verify manifest hashes/ABI/platform requirements and restart. Native libraries are trusted code, not sandboxed Lua.
- **Wrong page or stale input:** close/reopen normally and inspect the owner/page IDs. Do not add a private input stack or retain guest controller pointers.

Keep your test installation separate from your normal one. The examples don't update an existing installation or replace its profile.
