// Mods that change places at the next start of the game: the new version of one that runs now, and one that goes back to the version it
// had before. Folders below the mods folder, none of them a mod's to anything that lists it:
//
//   mods/.queue/journal.txt       "xcx mod journal 1", then a line for each mod that waits:
//                                 <group> update|back <the copy in its place is the player's own: 0|1> <that copy's mod_mark, hex> <id>
//                                 A line is for that copy alone: with it gone or another one there at the start, the group's lines go,
//                                 the downloads too, and a kept version is the kept one again. A file that can't be read now is left as it
//                                 is, and so is all that waits
//   mods/.queue/journal.damaged.txt   one that was damaged, or a newer build's: put aside by a start, with all that waited dropped
//   mods/.queue/ready/<id>/       a new version, downloaded and checked, that waits
//   mods/.queue/back/<id>/        a kept version on its way back
//   mods/.queue/lock              held while one of these changes: another folder's game may share the mods
//   mods/.versions/<id>/          the version before, one for each mod (MOD_VERSIONS_MAX bytes in all)
//   mods/.versions/.out/<id>/     the version before that, until the change is done
//                                 One of these two that is not as its install left it is never deleted: it goes to mods/.previous
//   mods/.versions/kept.txt       ids, the one kept longest ago first
//
// A change is renames only, in this order: .versions/<id> to .versions/.out/<id>, mods/<id> to .versions/<id>, the waiting folder to
// mods/<id>, then the line goes. After each of them the folders alone say how far it came, so a start cut off anywhere is finished by
// the next one, and the old or the new version is always whole. Lines of one group change together or not at all.
// tests/mod_journal_test.py ends the process at every one of them.
#pragma once
#include <stdint.h>

#define MOD_VERSIONS_MAX ((uint64_t)2 << 30)   // a kept version past it goes, the oldest first; never the one that ran in the last good start
#define MOD_JOURNAL_MAX 512

typedef struct {
    int group, back;       // back: to the version before; else an update
    int own;               // the copy in its place is the player's own (put there by hand, changed): it goes to mods/.previous
    uint64_t mark;         // that copy's
    char id[65];
} ModJournalLine;

typedef struct {
    const char *id;
    const char *from;      // the new version's folder, on the disk the mods are on; NULL: back to .versions/<id>
    int own;
} ModJournalItem;

typedef void (*ModJournalPlaced)(const char *id, int back);   // mods/<id> is another version now; back: the one from before

// Whether parent/<id> is what ran in the last start that went well. Set before the others are called; NULL: nobody knows.
void mod_journal_good(int (*is)(const char *parent, const char *id));
// Early in a start, before anything reads the mods. Finishes what a start that was cut off left half done, and drops what waits for a copy
// that is not there any more; with swap, also begins the changes that wait. One that is refused (a file is held open) is undone and waits
// for another start.
void mod_journal_start(const char *mods, int swap, ModJournalPlaced placed);
// Whether the version in the folder path is as it was put there: 1 yes, 0 no (cut short, changed), -1 it can't be read now. Asked of each
// one that waits before it takes its mod's place; NULL: nobody looks. Set before the others are called.
void mod_journal_whole(int (*is)(const char *path));
// Why a version that waited was left out in this run, so that the one before it stayed; until another one waits, or _over.
enum {
    MOD_JOURNAL_DAMAGED = 1,   // it was damaged, or gone
    MOD_JOURNAL_TOUCHED,       // the copy it was for was changed or replaced outside the game
    MOD_JOURNAL_WITH,          // another mod of its group was left out
    MOD_JOURNAL_LOST,          // the journal was damaged
};
// Whether id's was damaged.
int mod_journal_damaged(const char *id);
// The nth mod with one into id, and why; 0 past the last. Any thread.
int mod_journal_damaged_at(int n, char id[65]);
void mod_journal_damaged_over(const char *id);
// The lists are as this start runs them (the safe start may still have changed them): what is on now runs.
void mod_journal_runs(const char *mods);
// Whether the mod was on then: its files may be in use, so its new version waits.
int mod_journal_ran(const char *id);
// Lets the n mods wait as one group; one that waited already waits for this instead. 0 when it could not be written: then nothing has
// changed, but that a change of these mods that waited before is off.
int mod_journal_put(const char *mods, const ModJournalItem *item, int n);
// The mods of one group with id change now. 1 when they did.
int mod_journal_swap(const char *mods, const char *id, ModJournalPlaced placed);
// The change id waits for is off, with its whole group. 0 when the journal could not be written, or it waits for nothing.
int mod_journal_drop(const char *mods, const char *id);
// id is removed: nothing of it is left here. The rest of its group still waits. 0 when something may be left: its line is for a copy
// that is gone then, so the next start drops it.
int mod_journal_forget(const char *mods, const char *id);
// mods/<id> was replaced at once, while a version waited for the copy before: that one is off, and the rest of its group still waits.
void mod_journal_placed(const char *mods, const char *id);
// Everything that waits; the count.
int mod_journal_lines(const char *mods, ModJournalLine *out, int cap);
// path, a folder an update took out of mods/<id>, becomes the version before.
void mod_journal_keep(const char *mods, const char *path, const char *id);
// path goes to mods/.previous, whole, where nothing deletes it. aside: not under the id alone, for one that may not be whole. What can't
// be moved now stays where it is. After a change, the lines of its group stay too, so that the next start tries again.
void mod_journal_keep_own(const char *mods, const char *path, const char *id, int aside);
