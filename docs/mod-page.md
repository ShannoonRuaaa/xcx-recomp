# A mod's page in the catalog

Opening a card in the [Mod Catalog](mod-catalog.md) shows the mod's page. On the left are the name, the tagline, the
on/off switch with what the mod's state means, the chips (category, author, version, where it came from, saves) and three
tabs: **Overview**, **Versions** and **Credits**. On the right are the gallery, **Compatibility** (problems, what it needs
and what needs it, co-op, when a change takes effect) and, for the mods of ours whose frame cost we measured,
**Performance**.

Three things in your mod's folder fill the tabs:

| Tab | Filled by |
|---|---|
| Overview | [`README.md`](#readmemd-the-overview-tab) |
| Versions | [`CHANGELOG.md`](#changelogmd-the-versions-tab) |
| Credits | [`"credits"`](#credits-the-credits-tab) in `mod.json` |

The card itself is in [Mod catalog cards](mod-catalog-cards.md). The mods in this page's pictures are made up, for
illustration.

## README.md: the Overview tab

The Overview tab shows your mod's `README.md`. A `README.fr.md` or `README.zh-Hans.md` beside it is shown instead
when the menu is in that language. Without a README, the tab shows the card's `points`; a README with no `#` or `##`
sections of its own (only a Why I made it card, say) shows them under it.

The page reads a safe part of Markdown and draws it in the game's look:

| You write | The page shows |
|---|---|
| `#`, `##`, `###` | headings; `##` as a section header (below) |
| paragraphs, `**bold**`, `*italic*`, `` `code` `` | text in those styles |
| `- item`, `1. item` | lists, two levels deep |
| `\| a \| b \|` with a `\|---\|` line under the first row | a table with a head row, up to 6 columns |
| `> text` | a quote box, its text as one paragraph |
| fenced code (three backticks) | a code box |
| `---` | a rule |
| `![caption](pictures/fight.jpg)` on a line of its own | the picture, 16:9, with the caption under it |
| `[text](https://...)`, `<https://...>` | the text, or the address |

Pictures in a README follow the [card's path rules](mod-catalog-cards.md#pictures): files in your mod's folder, `.png` or `.jpg`, at most 500 KB
each, 8 per file, and all pictures of a mod at most 4 MB. Nothing is fetched from the web, links are not
followed, and HTML tags are dropped. Save the file as UTF-8: bytes that are none are left out, and so are characters that
turn the writing direction around. The page reads the first 256 KB of the file and says so when there is more.

Up and down on the D-pad jump between the `#` and `##` sections; the left stick scrolls. The footer names the jumps for a
README with three or more sections that is longer than the page.

The game's font holds the Chinese characters its own menus use, so a README in Chinese can show gaps where a character
is outside that set. English shows in full.

## The Overview's own blocks

A README can use a few more blocks. Each is plain Markdown that GitHub shows as an ordinary table, quote or heading;
the marks the page reads are HTML comments, which GitHub hides. Only the comments below are read (any case, extra spaces
are fine); a comment with nothing to apply to is ignored, and any other comment is dropped.

**Section headers.** On the Overview every `##` heading draws as a section header: the title in spaced capitals,
centered between two lines that fade in toward it and end in a small diamond in your card's hue. A title too long for
that is drawn on the left instead, with a short cyan tab before it and a rule fading out after it. Chinese titles are
drawn as written, without spacing. GitHub: an ordinary heading.

**Stats.** `<!-- stats -->` on the line before a table of two rows: the head row gives the labels, the row under it the
values, three cells at most. The page draws each value large and white over its label (small, cyan, upper case), with
slanted lines between them. A table with more cells or more rows stays a table. Use it near the top for the numbers
that sum the mod up; `<!-- glance -->` (below) is the quieter block for plain facts.

```markdown
<!-- stats -->
| Arc modes | A frame (Steam Deck) |
|---|---|
| 3 | 0.11 ms |
```

A speed or a frame time only means something with the system it was measured on, so name the system in the label, as
"Steam Deck" does here. "PC" names none: a fast desktop's number says nothing about the reader's, so leave it out.

GitHub: a table with those two columns.

**Why I made it.** `<!-- why -->` on the line before a quote whose last line is your name after an em dash (`— Name`;
`-- Name` and `- Name` work too). The page draws a card: your monogram, a small "Why I made it" (in the menu language)
over your name, then the quote's paragraphs in ordinary text, with a bar in your card's hue on the left. A quote
without that last line stays a quote.

```markdown
<!-- why -->
> Big fights get messy fast, and I kept losing track of who was hitting whom.
>
> So I wanted a line from every fighter to its target.
>
> — Your Name
```

GitHub: a quote with your name on its last line.

The stats and the card, as the page draws them:

![Two large numbers over their labels, and under them a card headed Why I made it with the author's monogram](images/mod-page-stats-why.webp)

**Works with.** `<!-- works-with: <id> -->` on the line before a paragraph: another mod yours does more with when it
is on too, by the `id` of that mod's card. The paragraph says what yours adds there. The page draws a card with the
other mod's name and its state (On, Off or Not installed), your sentence, and a line saying it is optional. Pressing the
card opens the other mod's page, when the catalog has it. Use it only for something yours
really does with the other mod, never for one it needs (that is the card's `depends`). The other mod's page can list
yours back when its author wants that, as the pages of Feats and Kill Chain do; its paragraph then says what your mod
adds to it. Your page may show a picture of what your mod adds there, under the card. Put the cards under a heading of
your own, such as `## Works with`, low on the page.

```markdown
## Works with

<!-- works-with: squad-camera -->
Squad Camera pulls back far enough to keep every arc in view.
```

GitHub: an ordinary paragraph under the heading.

![A Works With section header over a card: Squad Camera, On, the sentence, and Optional: this mod works the same without it](images/mod-page-works-with.webp)

**If you turn it off.** `<!-- turn-off -->` on the line before a paragraph: one sentence on what turning the mod off
means for the player's saves. A `columns` table right after it says what stops and what stays. The page draws the
sentence with a green bar, then the two columns, and adds a line of its own: when turning the mod off takes effect
(the card's `applies`). Write only what you have tried on a real save, and name anything a player would lose. Put it
low on the page, before the questions.

```markdown
## If you turn it off

<!-- turn-off -->
Your saves keep working.

<!-- columns: bad good -->
| Stops | Stays |
|---|---|
| The arcs between fighters | Your settings |
```

GitHub: a sentence and an ordinary table.

![The sentence with a green bar, a Stops and a Stays column, and a line saying when turning it off takes effect](images/mod-page-turn-off.webp)

**At a glance.** `<!-- glance -->` on the line before a table: the head row gives the labels (small, upper case), the
row under it the values, three cells to a line.

```markdown
<!-- glance -->
| Shows | When | Setting |
|---|---|---|
| Arcs between fighters | Only in a fight | Arcs shown |
```

GitHub: a table with those three columns.

**Picture beside text.** `<!-- side -->` on the line after a picture: the `####` heading after it and that heading's
paragraphs sit to the right of the picture (40 % of the pane, 16:9), up to the next block of another kind. In a narrow
pane, and with nothing after it to put beside it, the picture is drawn above the text as usual.

```markdown
![The arcs in a crowded fight.](pictures/crowd.jpg)
<!-- side -->

#### Who attacks whom

Every fighter in the fight gets an arc to its target.
```

GitHub: the picture, then the heading and text under it.

![A picture on the left with its caption, a heading and a sentence to its right](images/mod-page-side.webp)

**Picture focus.** The page cuts every picture to 16:9 around its middle. `<!-- focus: right -->` on a line after the
picture keeps another part: `left`, `right`, `top`, `bottom` or `center`. A percentage places the point exactly:
`<!-- focus: right 80% -->` (or `<!-- focus: 80% -->`) puts it 80 % of the way from the left edge; with `top` or
`bottom` it is measured from the top edge. `<!-- side -->` and `<!-- focus: ... -->` may both follow one picture, in
either order. GitHub: the whole picture.

**Callouts.** GitHub's alerts: a quote whose first line is `[!TIP]`, `[!NOTE]` or `[!WARNING]` (`[!IMPORTANT]` draws
as a note, `[!CAUTION]` as a warning). The page labels it Tip, Note or Warning in the menu language, in cyan, amber or
red. GitHub draws its own alert box.

```markdown
> [!TIP]
> In a boss fight, *Only those on you* leaves one arc.
```

The at a glance block with this tip under it:

![An At a Glance section header, three boxes with a label and a value each, and a Tip box](images/mod-page-glance-tip.webp)

**Questions.** A `###` heading that ends in a question mark, followed by one paragraph: the question in bold and the
answer under it, with a thin rule on the left. GitHub: a heading and a paragraph.

```markdown
### Does it change the fight?

No. It only reads who targets whom.
```

![The question in bold with the answer under it, a thin rule on their left](images/mod-page-question.webp)

**Two columns.** `<!-- columns -->` on the line before a two-column table: the head row gives the column titles, each
row one item in each column (leave a cell empty for none). `<!-- columns: bad good -->` colors the titles, one word per
column in order: `good` green, `bad` red, any other word the default. A table that does not have two columns stays a
table. In a narrow pane the columns stack.

```markdown
<!-- columns: bad good -->
| Ends it | Keeps it |
|---|---|
| Fast travel | Leaving New LA |
| Loading a save |  |
```

GitHub: a table with those two columns.

![Two boxes side by side, Ends it in red and Keeps it in green, with their items](images/mod-page-columns.webp)

Anything the page does not know, such as `> [!FOO]` or `<!-- sides -->`, stays as plain Markdown: a quote, or nothing.

## CHANGELOG.md: the Versions tab

The Versions tab shows `CHANGELOG.md` (`CHANGELOG.fr.md` and so on first, as for the README), in the same Markdown.
Give each version a heading that names it, such as `## 1.4.0 - 2026-12-10`: the heading of the version in use gets
an Active mark (Installed while the mod is off), and the lines under a heading are indented. The tab writes versions one way: `## 1.4.0`, `## v1.4.0` and
`## [1.4.0]` all show as "v1.4.0". Put the newest version on top. When the file changes, as it does with an update, the tab
shows a dot until the player opens it.

A mod whose changelog doesn't name its version, or that has none, shows its version above that.

![The Versions tab with two versions, the newer one marked Installed](images/mod-page-changelog.webp)

## "credits": the Credits tab

The Credits tab starts with the card's `author`. A mod that names nobody at all gets a line saying so. Thank others with `credits` in `mod.json`, a list of groups:

```json
"credits": [
  { "group": "testers", "names": ["Ann", "Bo"], "line": "Played every boss fight with it on",
    "text": { "fr": "Ont fait tous les combats de boss avec" } },
  { "group": "inspiration", "names": ["The photo mode of an older game"] },
  { "group": "Voice work", "names": ["Cy"] }
]
```

| Key | What it is |
|---|---|
| `group` | `testers`, `inspiration`, `thanks`, `translation`, `art` or `code`, shown in the menu's language; any other words are shown as you wrote them |
| `names` | up to 16 names |
| `line` | optional, one line (160 bytes) about the group; `text` gives it in other menu languages |

These groups on the tab, under the author:

![The Credits tab: Made by, Testers with their line, and Inspiration](images/mod-page-credits.webp)

Up to 8 groups. The tab ends with the card's links.
