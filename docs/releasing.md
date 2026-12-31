# Releases and patches

How XCX Recomp numbers its releases, which changes go into which kind, and how a fix reaches the last release while
work on `master` goes on. The steps that build, check and publish a release are in
[installer.md](installer.md#making-a-release), "Making a release".

## Version numbers

| Kind | Example | What it holds |
|---|---|---|
| Patch | 0.3.1 | fixes only: nothing new to turn on, no new setting, no change to the mod format |
| Minor | 0.4.0 | new features, new settings and mod format changes, together with the fixes since the last minor; about every two weeks |
| 1.0.0 | | the story can be finished on Windows and on the Steam Deck with no known blocker, and mods made for 1.0 keep working in every 1.x |

`master` never stops for a release. A feature that isn't ready when a minor is cut waits for the next one.

## Release branches

Each minor has its own branch, `release-X.Y` (`release-0.3` for 0.3.0, 0.3.1, 0.3.2, ...). The branch is cut from
`master` for the minor's first test build and is kept until the next minor is out. Release candidates, the minor
itself and its patches are all tagged on it.

After each release, `release-X.Y` is merged back into `master` through a pull request (step 5 of "Making a release"),
so `master` has the version bump, `CHANGELOG.md` and anything that was fixed on the branch alone.

## What goes into a patch

Every fix goes to `master` first, through its pull request as usual. A fix is copied to the release branch when it
can't wait for the next minor:

- a crash or hang
- lost or damaged saves
- a quest or story step that can't be finished
- Setup failing to install or update
- something the last release broke that worked before

Other fixes ship with the next minor. A pull request whose fix should go into the next patch gets that patch's
milestone (`0.3.1`, made with the first fix for it), so the milestone lists what the patch holds.

### Shaping pull requests so fixes copy cleanly

- A fix gets its own pull request. When the fix also brings a new setting (an option to turn the old behavior back
  on, say), the setting goes in a second pull request: the fix can go into a patch, and the setting waits for the
  next minor.
- Keep a fix to the files it needs. A fix mixed with a rename or a cleanup of the code around it often won't copy to
  an older branch without hand work.

### Copying fixes to the release branch

One pull request per patch carries the fixes, copied from their merge commits on `master` with `-x`, so each commit
names where it came from:

```sh
git fetch origin
git switch -c patch-0.3.1 origin/release-0.3
git cherry-pick -x -m 1 <merge commit of the fix on master>   # once per fix, in the order they merged
```

Push `patch-0.3.1` to your fork and open its pull request into `release-0.3`, listing the pull requests it copies.
Each copied fix brings its `changelog/<PR>.md` along, and `tools/gather_changelog.py --release` on the release branch
puts them in the patch's notes and deletes them there. Merging the branch back does not delete them on `master`
(they were added and removed on the release side, so git sees no change there): the merge-back pull request also
removes them with `git rm changelog/<PR>.md`, so the next minor's notes don't list them again. The patch's own
`changelog/highlights.md` (what its What's new window shows as new features) is written on the release branch and never on `master`.
Its `changelog/releases/<version>.json` does come along with the merge: merge back before the next minor is gathered, or
the minor's What's new lacks the patch's notes. When the minor's own `release-X.Y` is cut already, copy the file there too
(`git checkout master -- changelog/releases/<version>.json`). `--release` prints the earlier releases it found.

A fix that doesn't copy cleanly is resolved in the patch branch; say what changed in the pull request. When the fix
depends on a feature the release doesn't have, a smaller fix written for the release branch goes in its own pull
request into `release-X.Y`.

## Testing

- **Minor:** a test build (tag `test-X.Y.0-rc1`, its packages published by hand as a pre-release) goes out about
  three days before the release, with a list of the changes to Setup, saves and start-up for the maintainer to look
  over. A real bug found in it is fixed on `master` and copied over as above, followed by the next candidate (`rc2`).
  `VERSION` names the candidate (`X.Y.0-rc1`), and is `X.Y.0` again for the release: the game compares these to offer
  a tester the next candidate and then the release, and to offer candidates to players with **Offer test builds** on
  ([in-game-updates.md](in-game-updates.md#what-is-sent)). For that the tag has to be `test-` and the version (the
  Release workflow refuses any other candidate tag), and the three packages attached to the pre-release page.
  Before each candidate's tag, run `python tools/gather_changelog.py --release X.Y.0-rcN` on the release branch and
  commit the result: its packages then carry its own What's new. It deletes no changelog files. Take the section of the
  candidate before out of `CHANGELOG.md` by hand, so only the newest one repeats these lines.
  Before the first candidate, bring the Credits tab up to date on `master`: each line of `runtime/credits.inc` against
  what its person built since the last minor, then `python tools/credits.py --sort`, which puts the contributors with
  the most commits first and updates the README. It also prints commits whose address belongs to no GitHub
  account: a contributor's need a line in the script's `NO_ACCOUNT`.
  What's new has its own list of who did what in this release, the `person:` blocks of `changelog/highlights.md`
  ([changelog/README.md](../changelog/README.md)). Before each candidate and the release, ahead of `--release`, give
  everyone credited a block and run `python tools/gather_changelog.py --sort-people` with the tag of the release before
  this one (`v0.2.1` for 0.3.0): the most commits since then come first, collaborators and
  contributors in one list. Run it with the release branch checked out once there is one: it counts that branch's
  commits then, and `master`'s from any other.
- **Patch:** tested and released as its fixes call for: an urgent fix goes out as soon as it is tested, others wait
  to ship together. A patch that changes Setup, saves or start-up is announced to the maintainer before it is
  released.

Every release makes players rebuild the game when they update (Setup's compile step is keyed on `VERSION`, `runtime/`
and the build tools Setup ships), so gather fixes that can wait into one patch rather than releasing each on its own.
