// In-game updates, the download and the switch: the update window's Update button downloads
// the release's Setup package (the asset for this system, through mod_fetch_ex on its own thread), checks it against
// the SHA-256 digest GitHub lists for it, and unpacks it into <game>/update/setup-<version>/. Nothing in the install
// changes until the game quits: then (or at the window's Restart button) the game starts that Setup's update mode
// (installer/update.py: --apply-update --wait-pid <game> --relaunch), which backs up the saves, rebuilds the game in
// place and starts it again, back at the title screen. Under RecompLauncher (RECOMPLAUNCHER set) none of it is offered.
//
// Files under <game>/update/: download/<asset>.part while it downloads; setup-<version>.part/ while it unpacks,
// renamed to setup-<version>/ with xcx-ready.json in it once whole (a ready package outlives a restart, so it is not
// fetched again). As the game starts the helper it writes xcx-started.json (with the time) and removes
// xcx-ready.json: a package is tried once, never again at every quit. result.json is the helper's answer
// (installer/update.py), read at the next start. A dropped package is renamed to setup-<version>.part/ first, which
// every start removes. Linux keeps the AppImage itself in setup-<version>/.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "update_check.h"

typedef enum {
    UPG_IDLE,          // nothing downloaded for the newest release (or it was cancelled or dropped)
    UPG_DOWNLOADING,   // done / total bytes
    UPG_VERIFYING,     // the SHA-256 of the whole file
    UPG_UNPACKING,     // done / total entries
    UPG_READY,         // whole and checked: the update runs at the next quit or at Restart
    UPG_FAILED,        // error says why; nothing in the install changed
} UpgState;

typedef enum {
    UPG_ERR_NONE,
    UPG_ERR_CANCELLED,   // the player stopped it (shown as a plain state, not an error)
    UPG_ERR_OFFLINE,     // the server could not be reached
    UPG_ERR_DOWNLOAD,    // the download broke off, or the server refused it
    UPG_ERR_CHECKSUM,    // the file is not the one the release lists (SHA-256 or size)
    UPG_ERR_DISK,        // not enough free space on the game's disk (need says how much)
    UPG_ERR_WRITE,       // a file could not be written
    UPG_ERR_DAMAGED,     // the package could not be unpacked
} UpgError;

// The background build: Setup's --stage builds a ready package's release into <game>/update/staged beside
// the game, so the switch at quit is a swap of seconds (--apply-staged) instead of a rebuild of minutes (--apply-update).
typedef enum {
    UPG_STAGE_NONE,       // no package ready (or nothing of ours updates: RecompLauncher, the check off)
    UPG_STAGE_WAITING,    // ready, not building: in the world (the build steps aside there), or between tries
    UPG_STAGE_BUILDING,   // Setup's --stage runs; stage_frac says how far
    UPG_STAGE_STAGED,     // built: the quit swaps it in
    UPG_STAGE_FAILED,     // the build failed (stage_exit: Setup's exit code); the quit rebuilds in place instead
} UpgStage;

typedef struct {
    UpgState state;
    UpgError error;
    char version[32];    // the release being fetched or ready ("0.2.1")
    char sha256[65];     // its package's digest (lower-case hex); "" for a ready package whose mark has none
    uint64_t done, total;   // bytes (DOWNLOADING, VERIFYING) or entries (UNPACKING); total 0 when unknown
    uint64_t need;       // UPG_ERR_DISK: the bytes it needs free
    UpgStage stage;      // the background build of the ready package (UPG_READY only; else UPG_STAGE_NONE)
    float stage_frac;    // UPG_STAGE_BUILDING: 0 to 1, from Setup's progress lines (update/progress.txt)
    bool stage_kept;     // the player asked it to keep building in the world (upg_stage_keep)
    int stage_exit;      // UPG_STAGE_FAILED: Setup's exit code (3: it needs the game files), -1 when it never started
    char created[24];    // version's release as GitHub dates it (UpdRelease.created), for upd_withdrawn; "" unknown
    char withdrawn[32];  // the version whose download or package went in this run because its release was withdrawn
} UpgStatus;

// The release's Setup package for this system with a digest to check it by: Windows *windows*.zip, Linux *.AppImage.
// NULL when the release has none (then no Update button: the player updates by hand, as before).
const UpdAsset *upg_asset(const UpdRelease *r);
// The Update button is offered: not under RecompLauncher, and the release has such an asset.
bool upg_offered(const UpdRelease *r);
// Starts the download of r's package (a copy of what it needs is kept). False when one runs already, when that package
// is ready already, or when r has none. A package ready for another release (or another file of this one) is dropped, and
// so is a build finished from an earlier download of this version.
bool upg_start(const UpdRelease *r);
// Stops a download or unpack that runs (it ends as UPG_IDLE with UPG_ERR_CANCELLED, its files removed), or drops a
// ready package (its folder is removed; the update then does not run at quit). The stop takes effect between reads; a
// connection still being made ends at WinHTTP's own timeouts (15 s; curl's on Linux) first.
void upg_cancel(void);
// The player skipped the release tag (Skip this version): a running download of it or of an older one stops and a ready
// package goes, with its background build, as with upg_cancel; the window no longer shows them, so it could not cancel
// them. A release's package stays when a candidate is skipped (upd_skip_covers). With neither, nothing changes (the last
// failure stays).
void upg_skipped(const char *tag);
UpgStatus upg_status(void);
// The release of a download that runs, or of a ready package, was withdrawn (upd_withdrawn): it goes, with its background
// build, and does not install at quit. upg_stage_tick and upg_at_quit look by themselves; the update window calls this so it
// can say why the release it showed is gone. True with the version while it stays withdrawn.
bool upg_withdrawn(char *version, size_t n);
// The same version once, for the title card.
bool upg_withdrawn_take(char *version, size_t n);
// Looks at <game>/update/ once per run (later calls return at once): a package left ready by an earlier run becomes
// UPG_READY, a package whose install ended without its version (result.json written since it started) goes, and the
// folders of finished or broken-off updates are removed on a thread. upg_status and upg_start do it
// too; the title screen calls it so a ready package shows before the window opens.
void upg_scan(void);
// Ready, and the package's program is there: true, and the caller closes the game (the helper starts as it quits).
// False otherwise; a package that lost its program is dropped and shows as UPG_ERR_DAMAGED.
bool upg_restart_now(void);
// Called as the game quits cleanly (the window closed, the game's own exit): starts the helper when a package is ready
// for a release newer than this one, unless a menu restart (rt_restart_game) already started a copy, Check for
// updates is off, it is a test build this game no longer takes (upd_takes), or its release was withdrawn (the package
// then goes); from then on no menu restart starts one
// (rt_restart_claim).
void upg_at_quit(void);
// The last in-game update that did not bring a newer version, from <game>/update/result.json: true with the version it
// was for, the helper's message id (installer/text/en.json, "update.*"; may be "") and its exit code (3: it needs the
// game files, so Setup must be run by hand). False when there is none, or the installed version is that one or newer.
bool upg_last_failure(char *version, size_t vn, char *err, size_t en, int *exit_code);

// The background build, from the UI's tick (cheap: it looks at most twice a second). at_title: the title screen shows
// (not a menu Load). At the title a ready package builds by itself; in the world the build stops (Setup ends its tools
// at once, so their memory and cores go back to the game) unless the player kept it going, and resumes where it
// stopped at the next title screen. Nothing under RecompLauncher or with the check off.
void upg_stage_tick(bool at_title);
// The update window's press in the world: keep building while I play (on), or step aside again (off). Kept going, the
// build runs with fewer jobs (UPG_STAGE_GAME_JOBS).
void upg_stage_keep(bool on);
// A build finished in this run since the last call: true once, with its version (the UI's "ready" card).
bool upg_stage_take_done(char *version, size_t n);

// Going back one version (Setup's --rollback): the build the last switch replaced is kept in update/previous/, and
// the Setup that made the switch in update/setup-<installed>/. True with the kept version when both are there.
bool upg_rollback_offered(char *version, size_t n);
// The player asked to go back: true, and the caller closes the game (the helper starts as it quits). False when it
// is not offered.
bool upg_rollback_now(void);
