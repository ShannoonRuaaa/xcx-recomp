# Contributing

## The one hard rule

Nothing that came out of the game goes into the repository: no game files, keys, extracted data, recompiled C, compiled binaries, shaders, shader caches, fonts, audio or movies. Not in commits, not in issues, not in pull requests. Only information about the game goes in: addresses, hashes, patch code we wrote, shader and bind-state identifiers.

Two checks enforce this:

- CI runs `tools/check_content.py` on every pull request, on master and on `ci/` tags.
- The same check runs before each local commit once you enable the hooks, which also refuse a push to `master` or
  `main` (changes go through a branch and a pull request):

  ```sh
  git config core.hooksPath .githooks
  ```

A failing check is never bypassed with `--no-verify`. If it flags a file by mistake, change the check in a separate pull request and say why.

Links to game files, keys or firmware in issues or pull requests get the issue closed and the content removed.

## Code from other projects

Code may be copied only from projects under MIT, BSD, ISC, zlib or Apache-2.0. Each copy keeps its original header and gets a row in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) with the source commit.

GPL projects (yuzu, suyu, OpenSmash-Ultimate, Unicorn inside the game binary) can be read to understand behaviour, but their code is not copied. Unicorn is fine as a separate test tool.

## Reporting bugs

Use the issue form. Include the port version and game update from the title line of the settings menu (F1), your GPU and driver (Copy system info in the menu's Advanced tab copies them), the log (`logs\xcx.log` next to `xcx.exe`; after a crash, copy it before you start the game again), and the steps to reproduce. Screenshots are fine; recordings of long gameplay are not needed.

Anyone can comment on an issue, so be careful with a fix offered in one. In a comment we may ask you for a log, a bug
report zip, a changed setting or a run of `xcx.exe` with an option, but never to run a command that downloads something.
A build with a fix comes only from the [Releases](https://github.com/jmars125/xcx-recomp/releases) page or from a link
posted by someone with the Owner or Collaborator label next to their name. The Actions page also has builds of pull
requests by anyone, so a link to it is not proof by itself. When you help someone, point them to Releases.

## Suggesting features

Ideas and feature requests go to [Discussions > Ideas](https://github.com/jmars125/xcx-recomp/discussions/categories/ideas),
not to issues. Search there first and add a 👍 to an idea you want; votes help decide what gets built. Start with the
why: what's missing today, and what it would be like to have it.

When someone builds a big idea, the discussion stays open for everyone's thoughts, and the plan and its progress go in a
design issue. [docs/ideas-and-designs.md](docs/ideas-and-designs.md) explains how the two work together.

## Hidden comments

Fake fixes with malware behind them are posted on bug reports, often within a minute. So some comments are hidden
automatically, on issues, in discussions and in a pull request's conversation, unless GitHub lists the author as a
collaborator or contributor here ([tools/hide_malware_comments.py](tools/hide_malware_comments.py)):

- a comment with a command that downloads and runs code
- a comment by an account under 30 days old in a thread somebody else opened, when it comes within the thread's first
  hour or has a file or a link in it (links to this project's issues, pull requests, discussions,
  releases and files on master are fine, and so are uploaded pictures)

Nothing is deleted and nobody is banned; a note tells the author. Editing the comment doesn't bring it back, but anyone
with write access can (its `...` menu > Unhide). After that it stays, unless it is edited and has such a command. Leave
the note in place when you do: it is how the check knows that the comment was looked at.

## Pull requests

- One topic per pull request: it does one thing you can say in a sentence, and it can be tried or tested without the
  pieces that come after it (a test is enough for a piece with nothing to see).
- A new feature is optional: for players who don't turn it on, the game stays as it was.
- A fix and a new setting go in separate pull requests, so the fix can be copied into a patch of the last release
  while the setting waits for the next minor ([docs/releasing.md](docs/releasing.md)).
- Agree on the shape of a big feature before you build it. If it changes how the game plays (not just how one thing is
  set), takes several people, has other features building on it, or could cost you weeks if the shape is wrong, open a
  design issue first ([docs/ideas-and-designs.md](docs/ideas-and-designs.md)). Whoever opens it keeps it current.
- Split larger work. Open the first piece before you build the later ones; draft pull requests are welcome.
- Describe the problem, then what changed.
- Say how you tested it: which version, which scene, how long.
- Show what changed when it can be seen in the game. Put screenshots in the description: for a graphics change, a
  before and after from the same spot and time of day; for a UI change, the new screen, menu row or notice. For
  something that moves (pop-in, animation, camera, timing), use a short clip, under 30 seconds, instead. Attach them to
  the pull request only; they never go in the repository. Pictures of the running port are fine; game files and
  extracted assets still are not (the hard rule above). Crop out anything personal, such as your character's name, file
  paths or overlays. A change with nothing to see needs no pictures.
- Add `changelog/<pull request number>.md` with an area and one or two lines for the release notes. Each line
  ends with the pull request's own number, then who built it: `(#722, by ulvvi)`. A report, request or discussion it
  answers may come between the two, a design issue never. [changelog/README.md](changelog/README.md) has the format,
  and how a change players should notice proposes itself as a highlight of the release.
- A new setting has a credit line under its row, and a new contributor a line in `runtime/credits.inc`
  ([runtime/cfg_rows/README.md](runtime/cfg_rows/README.md), "Credits").
- A change to the lifter (`recomp/`) or the CPU headers passes the differential tests in [docs/building.md](docs/building.md), "Checks".
- Commit messages are plain sentences, without `feat:` or other prefixes.
- AI-assisted code is welcome. You are responsible for having read and run it.

## Running the tests

CI runs the tests below on pull requests (the shader census test only when its own files change). None of them needs
game files, so run the ones near your change before you push:

- `python tools/ci_tests.py` runs the PR checks workflow's tests for your system (`.github/workflows/pr-checks.yml` has
  the packages they need). `--list` shows them, and the tests it leaves out with the reason: most need game files or are
  run by another workflow.
- The tests another workflow runs are started one at a time, for example `python tests/mods_manager_test.py -v`. The
  workflows in `.github/workflows/` (`mod-tests.yml`, `bdat-merge-tests.yml`, `content-guard.yml`,
  `shader-census.yml`) show the commands and the packages they install.

Many tests build C or C++ and need clang: on Windows MSYS2 UCRT64's, with `C:\msys64\ucrt64\bin` on PATH; on Linux the
one on PATH (for `tools/ci_tests.py` a newer one than Ubuntu 24.04's clang 18; CI uses LLVM 23). Of the tests the
other workflows run, those that need clang skip their clang cases without it instead of failing, so run them with `-v`
and look for a skip that names clang. All of them but `mod_state_test.py` also take the one `XCX_CLANG` names.

Some tests link one runtime file against small stand-ins for the rest of the game. When a runtime file starts calling
a function it didn't call before, search `tests/` for that file's name (`git grep -n ui_text.c tests`): a test that
links it needs a stand-in for the new function too, or it fails with "undefined reference" or "undefined symbol".

## Code and docs

- Code, comments, commit messages and documentation are in English.
- Generated code is never edited by hand: change the generator.
- Build and try a change with `tools/dev_build.py`: one command, and only what changed is rebuilt
  ([docs/building.md](docs/building.md#dev-builds-in-one-command), "Dev builds in one command").
