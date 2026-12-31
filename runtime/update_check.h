// In-game update check: reads the project's GitHub releases once a day (on a thread of its own, never the main or
// render thread) and tells the F1 menu whether a newer stable release exists (a release candidate also hears of the later
// candidates of its release). State lives in
// <game folder>/update/state.json. Under RecompLauncher (env RECOMPLAUNCHER) nothing is checked or sent: the launcher
// does the updating (What's new still keeps its own record in update/). Setting: XCX_UPDATE_CHECK (daily / off; while
// off the state file is not even read). Tests set XCX_UPDATE_FEED in the environment: an https URL or a local file read
// instead of GitHub; every title screen then checks, and the state goes to update/state-test.json instead. With a local
// feed, XCX_UPDATE_FEED_ANSWER stands in for a server's answer: offline, or an HTTP status (403 / 429 read as GitHub's
// rate limit).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UPD_REPO "jmars125/xcx-recomp"   // the project's GitHub repository: the release list and the release pages

// The assets' url, size and digest are kept (and saved in the state file) for the download (runtime/update_get.c).
typedef struct UpdAsset {
    char name[128];          // e.g. XCX-Setup-0.2.1-windows.zip
    char url[512];           // browser_download_url (https)
    uint64_t size;
    char sha256[65];         // from the API's "digest" ("sha256:..."), lower-case hex; "" when absent
} UpdAsset;

typedef struct UpdRelease {
    char tag[48];            // v0.2.1
    char version[32];        // 0.2.1 (tag without v)
    char name[96];           // release title
    char published[24];      // ISO 8601 UTC
    char created[24];        // the same for created_at, which orders GitHub's list (upd_withdrawn); "" when absent
    bool critical;           // the body holds the marker <!-- xcx: critical -->
    char *notes;             // Markdown, UTF-8, heap; NULL when empty. The release's whole body in the list and the state
                             // file, only the part the window shows (window_notes) in UpdStatus
    int asset_count;
    UpdAsset *assets;
} UpdRelease;

typedef enum {
    UPD_OFF,                 // setting off
    UPD_LAUNCHER,            // RECOMPLAUNCHER set: never checks (RecompLauncher's rule)
                             // or the split screen's second game (coop_couch.h)
    UPD_IDLE,                // nothing known yet (no check this session, no saved result) and not checking
    UPD_CHECKING,            // nothing known yet and a check runs

    UPD_CURRENT,             // a good list is known; nothing newer (or only skipped, or the installed version has no number)
    UPD_AVAILABLE,           // newer release(s), newest not skipped
    UPD_FAILED               // nothing known yet and the check failed (error: English reason, logged, not shown raw)
} UpdState;

// Why the last check failed, as the status window says it (the English error is for the log).
typedef enum {
    UPD_FAIL_NONE,
    UPD_FAIL_OFFLINE,        // no answer from GitHub (no connection, a timeout, a proxy that drops it)
    UPD_FAIL_GITHUB,         // GitHub answered with an error status
    UPD_FAIL_RATE_LIMIT,     // GitHub's hourly limit for this address is used up (403 with no requests left, or 429)
    UPD_FAIL_BAD_LIST,       // an answer came, but it was no release list we could read (or it broke off)
    UPD_FAIL_LOCAL,          // the check could not run here: update/ not writable, no curl (Linux), no thread
    UPD_FAIL_COUNT
} UpdFail;

#define UPD_CHECK_NOW_GAP 60     // seconds between checks the player asks for (upd_check_now)

typedef struct UpdStatus {
    UpdState state;
    int64_t checked_at;      // unix seconds of the last successful check, 0 never
    char error[128];
    bool checking;           // a check is running now (state still shows what is known)
    bool failed;             // the last check failed (error says why); an older good result still decides state
    int count;               // releases newer than the installed one, newest first (the ones upd_takes);
                             // 0 when state is UPD_CURRENT
    const UpdRelease *newer; // valid until the next upd_status() call from the same thread; copy what you keep
    const UpdRelease *critical;   // the newest of newer marked critical, NULL none (same lifetime as newer)
    uint32_t list_gen;       // changes whenever the release list or Offer test builds does (the notes' text may have changed)
    UpdFail fail;            // with failed: why, for the status window
    int64_t attempt_at;      // unix seconds when the last check started (this session or saved), 0 never
    int64_t check_now_at;    // unix seconds from when upd_check_now may check again (the minute's gap, and the hour after
                             // GitHub's rate limit); 0 at once
    char skipped[32];        // with UPD_CURRENT: the newest version upd_takes, when it is newer and the player skipped it
} UpdStatus;

void upd_init(void);                   // once at start: reads the state file while the check is on; no network
void upd_title_screen(void);           // call when the title screen shows: starts a check if due (once a day)
// The player asked: checks even if not due (still never under the launcher or while off), at most once per
// UPD_CHECK_NOW_GAP seconds after the last check started, and not within the hour after GitHub's rate limit. False when
// no check started (too soon, off, one runs).
bool upd_check_now(void);
int  upd_check_now_wait(void);         // seconds until upd_check_now may check again; 0 now (UpdStatus.check_now_at
                                       // gives the same from a snapshot, without the lock)
int64_t upd_now(void);                 // the check's clock, unix seconds (tests replace it): for "checked 5 min ago"
UpdStatus upd_status(void);            // snapshot. The last good result of a check (this session or an earlier one,
                                       // from the state file) counts: UPD_CURRENT / UPD_AVAILABLE show at once, with notes.
void upd_skip(const char *tag);        // that release and older stay quiet; a newer one shows again. A skipped candidate
                                       // quiets older candidates only, never a release
bool upd_is_skipped(const char *tag);
bool upd_skip_covers(const char *tag, const char *version);   // skipping tag means version is not wanted either
int  upd_version_cmp(const char *a, const char *b); // numeric per dot part; "0.2.0+973c626" == "0.2.0"; candidates
                                       // come before their release: "0.3.0-rc1" < "0.3.0-rc2" < "0.3.0"; tags count too
void upd_version_trim(char *v);        // cuts the build suffix: "0.2.0+973c626" -> "0.2.0", "0.3.0-rc1+973c626" -> "0.3.0-rc1"
void upd_installed(char *out, size_t n);   // the installed version, upd_version_trim's way
bool upd_card_due(const char *tag);    // the title card for that release has not been shown yet (a newer tag is due again;
                                       // releases and candidates apart)
void upd_card_shown(const char *tag);  // records it in state.json ("card_shown"); never under the launcher
const UpdRelease *upd_card_take(const UpdStatus *st);   // the newest of st's releases whose card is due, now recorded as
                                       // shown with the ones under it (its window has their notes too); NULL none
void upd_folder(char *out, size_t n);  // <game folder>/update (the state file's, the download's and Setup's folder)
// RecompLauncher (RECOMPLAUNCHER set) or the split screen's first game does the updating: this one does none.
bool upd_launcher(void);
bool upd_check_off(void);              // the player set Check for updates to Off
bool upd_takes(const char *version);   // a release, or a candidate this game is offered (Offer test builds, or its own release's)

// The last list GitHub gave in this session no longer offers version (created: its release's created_at): the release is
// gone from a list that reaches back past it, or is marked a pre-release now. False when in doubt: no good answer yet in
// this session (a list from the state file does not count), an entry that could not be read, or a release whose place may
// be past the page's end.
bool upd_withdrawn(const char *version, const char *created);

// What Setup's update helper last did, from the result.json it writes (installer/update.py): the action
// ("apply-update"), whether it succeeded, the release it was taking the install to ("" when it stopped before it knew),
// the message id of its error (installer/text/en.json, "update.*"; "" on success) and its exit code (-1 when missing).
typedef struct {
    char action[24], to[40], error[64];
    bool ok;
    int exit;
} UpdHelperResult;
// False when path holds no readable result.
bool upd_helper_result(const char *path, UpdHelperResult *out);

// ---- What's new: the notes of the installed version, which Setup writes into the game folder as
// whats-new.json (installer/whats_new.py; only the packages of releases and candidates carry them). Shown once, at the
// title screen, on the first start of a version. Works offline, with the check off and under RecompLauncher (no
// network involved).
#define UPD_WN_CARDS 3           // large cards at most (changelog/highlights.md; tools/gather_changelog.py BLOCKS has the same number)
#define UPD_WN_PEOPLE 64         // a release's contributors (a release so far names under 20); more are logged
typedef struct UpdHighlight {
    char title[96];
    char text[640];          // as in the changelog, inline Markdown and all (links count): ui/update_ui.cpp draws it plain
    char opens[80];          // a window it opens, "catalog" or "mod:<id>" (a mod's page), or "split-screen", the row in F1
                             // that adds a player (Try it); "" none. One this build doesn't have gives it no button
    char setting[64];        // XCX_KEY of the setting it adds ("" none; any key of the right shape): ui/update_ui.cpp
                             // gives it Try it when this build has that setting
} UpdHighlight;
// A mod that came with the release. The texts are the mod's own at the time (sizes: tools/gather_changelog.py MOD_BYTES).
typedef struct UpdModText { char lang[16], name[97], tagline[161]; } UpdModText;   // in another language, "" where it has none
typedef struct UpdMod {
    char id[65], name[97], tagline[161], author[65];
    char cover[129];         // its picture, a path in the mod's folder; "" none
    char category[2][24];    // the catalog's categories it is in (cat_category_of), "" none
    int text_count;
    UpdModText *text;        // heap
} UpdMod;
typedef struct UpdWhatsNew {
    char version[32];
    UpdHighlight notice;     // something to know before anything else; title "" none. It has no setting
    int highlight_count;     // the large cards
    UpdHighlight highlight[UPD_WN_CARDS];
    int also_count;          // the small items, any number (heap)
    UpdHighlight *also;
    int mod_count;           // the new mods, any number (heap)
    UpdMod *mod;
    int people_count;        // the release's contributors, in the notes' order (the most contributed first)
    char people[UPD_WN_PEOPLE][40];
    char github[UPD_WN_PEOPLE][40];   // the GitHub name of one who goes by another; "" for the rest
    char done[UPD_WN_PEOPLE][640];   // what each did for the release, Markdown as the lines; "" where the notes don't say
    char *notes;             // the sections as Markdown ("## New\n- ..."), heap; NULL when there are none
} UpdWhatsNew;
// Once at start (main thread, after upd_init): reads whats-new.json and update/whats-new-seen.txt (the version last
// started on). Setting XCX_WHATS_NEW ("1" default, "0" off). Tests: XCX_WHATS_NEW_TEST (environment only) names a notes
// file read instead, whatever version it names, and the record goes to update/whats-new-seen-test.txt.
void upd_whats_new_init(bool driven);   // driven: a scripted or timed start, which neither shows nor records it
const UpdWhatsNew *upd_whats_new(void);   // this version's notes, NULL none; never changes after upd_whats_new_init
#define UPD_WN_EARLIER 8                  // earlier releases' notes carried at most (tools/gather_changelog.py MAX_EARLIER)
// The releases whose notes can be read, newest first: this version's when it has any, then the earlier releases'. NULL past
// the last. A release with nothing for players (upd_whats_new NULL, never due) still leaves the earlier ones to open by hand.
const UpdWhatsNew *upd_whats_new_at(int i);
int upd_whats_new_skipped(void);          // how many of the earlier releases came after the version last started on: the
                                          // player never had them. 0 when that is not known (nothing recorded)
bool upd_whats_new_due(void);             // the first start of this version, notes exist and What's new is on
void upd_whats_new_seen(void);            // the window showed: this version is recorded (a thread writes the file)
