# From an idea to a feature

Big features here have two homes, each for different people:

| | Idea discussion | Design issue |
|---|---|---|
| **For** | Everyone: players, modders, anyone with an opinion | The people building and reviewing it |
| **It answers** | What is this solving, and why would I want it? | What shape does it take, and how does it get built? |
| **Comments are** | Thoughts, reactions, "what if it also..." | Critique, clashes, who takes what |
| **Where** | [Discussions > Ideas](https://github.com/jmars125/xcx-recomp/discussions/categories/ideas) | [Issues with the `design` label](https://github.com/jmars125/xcx-recomp/issues?q=is%3Aissue+label%3Adesign) |
| **It ends** | It doesn't have to. People can keep talking after the feature ships | When the feature ships, or is parked |

They link to each other, and both stay open while the feature is being built. Neither copies the other: the pitch lives
in the discussion, the plan and its status live in the issue.

Simulated online shows the pair at work: [the idea](https://github.com/jmars125/xcx-recomp/discussions/603) and
[the design (#248)](https://github.com/jmars125/xcx-recomp/issues/248). The
[co-op plan (#396)](https://github.com/jmars125/xcx-recomp/issues/396) shows contributors settling a design in the
comments.

## Where do I go?

| You want to | Go to |
|---|---|
| suggest something, even half an idea | a new post in Ideas |
| say what you think of a feature, or add to it | its idea discussion |
| see which big features are being designed or built | [open issues with the `design` label](https://github.com/jmars125/xcx-recomp/issues?q=is%3Aissue+is%3Aopen+label%3Adesign) |
| see how far along one is, or help build it | its design issue |
| report something broken | [Issues](https://github.com/jmars125/xcx-recomp/issues/new/choose), with the bug form |
| learn to use something that's in the game already | [the docs](README.md) |

## The idea discussion

It leads with **why**. Before anyone reads how a feature works, they should know what's missing today and what it would
feel like to have it. Then the pitch, with a picture if there is one. No pull requests, no file names, no status.

Anyone can open one, and anyone can join in. You don't need to know how to build it.

**A comment here is a thought, not a change to the design.** Say what you like without worrying that it commits
somebody. The people building the feature read along, and when a thought changes the design they bring it to the design
issue, credit it there, and say so in the discussion.

Many ideas stay ideas, and that's fine.

## When an idea needs a design issue

Agree on the shape before the code when the idea is big. It's big when any of these is true:

- **It changes how the game plays or feels**, not just how one thing is set.
- **Several people will build it**, or need to fit their work around it.
- **Other features or mods will stand on it**, so its shape is hard to change later.
- **It would hurt to get wrong**: weeks of work that could turn out not to fit the project.

The number of pull requests isn't the test, but it's a good warning sign. If your plan runs past a handful, or you can't
explain the first one without explaining the ones after it, write the design down before you build.

This is for your sake first. It's cheap to hear "that clashes with co-op" in a design issue, and expensive to hear it
after a month of work.

A fix, a setting or a small addition needs none of this: open a pull request.

## Opening a design issue

The idea is ready when someone is committed to building it and can name the first pieces. Open a design issue with the
[Feature design form](https://github.com/jmars125/xcx-recomp/issues/new?template=design.yml), and link it and the
discussion to each other. If you're already building something big without either, open the design issue now and the
discussion after it.

Building somebody else's idea? Say so in their discussion and link your design issue there. If what you're building has
grown past what they asked for, open a discussion of its own with the full pitch, and credit theirs.

The form asks for the parts that help others most: the approach, what stays the same for players who leave it off, the
limits, the pieces and who has them, what it could clash with, what has been decided and what is still open. Leave an
optional part empty until there is something to say, and keep long engineering on a page in `docs/`.

**What happens next.** Contributors look at the shape: does it fit the project, does it clash with anything, is there a
simpler way? You don't need a formal yes: once concerns are answered, or nobody has raised one after a few days, go
ahead. Open the first piece as a pull request before building the later ones. Each pull request is still reviewed on its
own.

## You run the design you open

If you open a design issue, you're the project manager for it. Keeping it current is part of the work, like the code is,
and it isn't left for reviewers or maintainers to do for you.

- **The first post is always current.** When a piece opens, merges or changes, update the table and the status line the
  same day. Anyone should be able to trust it without reading the comments.
- **Settled questions move up** from the comments into **Decided**, with credit.
- **A question that grows gets its own issue**, linked from the first post, so it doesn't bury the rest.
- **Pull requests mention the issue** ("For #248") and say which piece they are. GitHub then lists them on the issue
  by itself. Don't write "Closes", which would close the whole design when one piece merges.
- **When players can see something new**, post it in the idea discussion: a picture, and how to try it.
- **If you have to step away**, say so in the issue. If someone takes over but can't edit your first post, they open a
  new design issue that links to yours, and a collaborator closes the old one. Otherwise it's parked, which is no
  disgrace.

The stages are **Designing**, **Building**, **Landing** (pieces are being merged), **Shipped** and **Parked**. A shipped
design closes as completed, with a link to its docs. A parked one closes as not planned, saying why and what would start
it again.

No game files or extracted assets in either place. Pictures of the running port are fine.
