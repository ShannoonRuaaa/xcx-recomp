# Save generator

`tools/savegen/savegen.py` makes a test save for the end of any chapter, a point inside one, or with a mission in
progress at any of its steps: who has joined, their level and gear, money, Skells, flight. You need no save from that
point. It works for the 2.0.0 game and refuses any other version.

It reads the game's data tables from your own install at run time and writes text files of ids and values. The game then
puts them into a save it has loaded, and its own Save writes the result. No save file is edited.

It needs Python 3.14 (the game's files are zstd-packed), or Python 3.11 to 3.13 with the `zstandard` package. `--game`
is the game folder that holds `romfs/romfs.bin`.

## Quick start

    python tools/savegen/savegen.py --game <game folder> chapters
    python tools/savegen/savegen.py --game <game folder> state --after 8 --out ch08.txt --report ch08.json
    python tools/savegen/savegen.py --game <game folder> state --recipe tools/savegen/recipes/after-ch05.json \
        --out ch05.txt

`chapters` lists the chapters with the story value each ends at. `state` writes the state for one. A recipe holds the
options of one state in a file.

## From a state to a save

`state` writes up to three files:

| file | what it holds | read by |
|---|---|---|
| `<out>` | story, flags, mission states, accepted missions, data fields | `XCX_DEV_STATE` |
| `<out>.grant.txt` | items, gear, Skells, fuel, and the settings the story's scenes make | `XCX_DEV_GRANT` |
| `<out>.rewind.txt` | with `--at` only: that chapter and the later ones not taken | `XCX_DEV_STATE`, in a boot before |

The grant file is written only when there is something to grant, which past the prologue there always is unless
`--learned off` or `--bdat` is given. `savegen.py` names the files it wrote. A rerun without grants removes the grant
file of the run before; any other file there stops it, unless it is empty. A state without a rewind file removes only
one this tool wrote. `--grant-out` puts it elsewhere. Without `--out`, the state is printed, with any grants as
comments. The two variables and their line formats are described in [testing.md](testing.md#game-state).

To make a save:

1. Start the game with `XCX_DEV_STATE` set to the state file, and `XCX_DEV_GRANT` to the grant file if there is one, for
   that run only. `XCX_DEV_GRANT` turns the test hooks on; `XCX_DEV_STATE` doesn't need them.
2. Load a base save, such as a new game at its first field.
3. Wait for `dev_state: applied` in the log, and with a grant file for `dev_grant: <n> grants of <file> done`.
4. Save in the game's main menu (Data, then Save).

The state is put in at each load, so start the game without the variables before you play the made save.

## Checking a made save

`tools/savegen/compare.py` reads the made save back and says whether it holds what the state asked for:

1. Load the made save from the title without `XCX_DEV_STATE` and `XCX_DEV_GRANT`, but with `XCX_SAVE_META=1`
   and `XCX_SAVE_META_DIR` set to a folder ([testing.md](testing.md#game-state)). Ten seconds after the party is in the
   field, the game writes `gamedata-world-<time>-<n>.bin` there.
2. Compare it with the state file:

       python tools/savegen/compare.py --asked ch08.txt --dump <folder>/gamedata-world-<time>-<n>.bin

The grant file is taken from beside the state file. If `--grant-out` put it elsewhere, name it with `--grants`; without
one, items, gear and Skells are not checked, and the output says so. Each value that did not hold gets a line that
starts with `mismatch`, and the last line counts them:

    mismatch item 26 516 10: want at least 10, got 7
    compare: 396 of 397 held, 1 mismatches, 0 unchecked

The exit code is 0 when everything held, 1 with a mismatch, and 2 when a file can't be used or has nothing to check.
`-v` also lists what a dump can't show, such as `fuel full`; for that, look for the grant's line in the log of the run
that made the save.

Items and Skells count as held when there are at least as many as asked. If the base save already had them, that says
nothing about the grant. A site that has a probe only for [the story](#what-the-story-asks-of-the-map) counts as held
with any probe, as the base save's own stays. A character's EXP may be up to 100 higher than asked, because finding a
place gives some, and `fuel` too, because a Skell that nobody rides fills up slowly.

## Options

`savegen.py` takes `--game <game folder>`, or `--bdat <common.bdat>` for the 2.0.0 table file on its own, before the
command. The commands are `state`, `chapters`, `points`, `skells`, `mission` and `enemies`. What can't be used, such as
an unknown id or a number out of range, is an error on stderr and exit code 2, and no file is written.

These are the options of `state`. An option given on the command line wins over the recipe, and `--at` there replaces
its `after` and `mission`, as they replace its `at`; `--no-flight` and `--no-all-tips` turn off what the recipe turns on
(once mission 1564 is done, Skells fly either way).

| option | recipe key | what |
|---|---|---|
| `--after` | `after` | chapter finished: 1-12, 13.1-13.3 (0: none); after 13.3 the game is [cleared](#a-cleared-game) |
| `--at` | `at` | a point inside a chapter instead of `--after` ([below](#points-inside-a-chapter)) |
| `--members` | `members` | `natural` (default: who the story has recruited by then), `all`, ids or names |
| `--missions` | `missions` | further missions done, by id; `1415:b` sets the choices at its branches. Not a later chapter's |
| `--mission` | `mission` | one mission in progress, by id or name ([below](#missions-in-progress)) |
| `--step`, `--choices`, `--objectives` | `step`, `choices`, `objectives` | where that mission stands |
| `--lang` | | the language of mission names (default: `lang` in `xcx.ini`, else English) |
| `--flight` | `flight` | Skells can fly, with the missions that lead to it done |
| `--level` | `level` | `rec` (default: the recommended level of the next chapter, or of the mission in progress), 1 to 99, `keep` (the base save's) |
| `--next` | `next` | `ready` (default: the missions the next chapter asks for are done too) or `off` |
| `--learned` | `learned` | `on` (default) or `off`: what the story ([below](#what-the-story-leaves)) and the missions' talks ([below](#talks-people-met-and-the-affinity-chart)) leave, and where the missions led ([below](#where-the-missions-led)) |
| `--gates` | `gates` | `on` (default: the probes and survey shares the story asks for, [below](#what-the-story-asks-of-the-map)) or `off` |
| `--all-tips` | `all_tips` | every tutorial tip seen, so none opens over a test |
| `--funds`, `--miranium`, `--tickets` | `funds`, `miranium`, `tickets` | amounts |
| `--division` | `division` | 1-8, in the game's menu order |
| `--affinity` | `affinity` | hearts per member, 0 to 5 in tenths, `Elma=3,Lin=2.5` |
| `--party` | `party` | up to three after Cross, or `solo` |
| `--class` | `class` | `cross=<1-16>`, `cross_rank=<n>`, `Lin=20`; what the class teaches by that rank is learned |
| `--links` | `links` | Affinity Chart link rows to show besides those the state has ([below](#talks-people-met-and-the-affinity-chart)), or `all`; `off`: only those the story's scenes set |
| `--skell`, `--skells` | `skell`, `skells` | `license`, `formula` or preset ids; the last is Cross's |
| `--items` | `items` | `<kind or type>:<id>[x<count>]` |
| `--key-items` | `key_items` | Important Items ids |
| `--probes` | `probes` | data probe ids |
| `--gear` | `gear` | `<who>:<kind>:<id>`; `keep` leaves the recruits' gear as the base save has it; `shop` gives the party shop gear |
| `--fuel` | `fuel` | `full` or a number; no more than the smallest maximum of the Skells granted |
| `--landmarks` | `landmarks` | places found ([The map](#the-map)) |
| `--fn-sites` | `fn_sites` | FrontierNav probes |
| `--tyrants` | `tyrants` | tyrants beaten, for the survey |
| `--survey` | `survey` | survey rate per zone in percent |
| `--collectopedia` | `collectopedia` | collectibles registered |
| `--recipe` | | a recipe file |
| `--out`, `--grant-out`, `--report` | | the state file, the grant file, a JSON report |

Item kinds are `material`, `collectible`, `probe`, `key` (or `important`), `precious` and `battle`, or a type number
from 25 to 29 or 31. Gear kinds are `armor`, `weapon`, `skell-armor` and `skell-weapon`; `who` is `cross`, a member's
name or pc id (granted and equipped) or `bag` (granted only). Skell gear is equipped through a Skell preset; `savegen.py
skells` lists the presets with frame, level and fuel maximum. A Skell also brings the Skell License item.

    python tools/savegen/savegen.py --game <game folder> state --after 10 --flight --skells license --fuel full \
        --items material:516x10 --probes 2x5 --gear cross:armor:40,Elma:armor:45 --funds 500000 --miranium 30000 \
        --tickets 1000 --division 4 --affinity Elma=3,Lin=2.5 --party Elma,Lin,Irina --class cross=7,cross_rank=5 \
        --out ch10.txt

## Points inside a chapter

`--at` puts a chapter in progress. The points come from the game's own scripts, and `points` lists them with their story
value, step row and region, for one chapter or for all.

    python tools/savegen/savegen.py --game <game folder> points 5
    python tools/savegen/savegen.py --game <game folder> state --at ch5-before-boss --out ch05-boss.txt

| point | where the story stands |
|---|---|
| `ch5-step03` | at the start of the chapter's third step |
| `ch5-before-fight-<step row>` | before a step's first scripted fight: at the scene that leads to it, or right at the fight |
| `ch5-before-boss` | the last of those |
| `ch5-before-xs<scene>` | before that cutscene: walk into its place, or win the fight in front of it |

A point stands where a player's save can: something in the game waits there. Some fights only start again after a lost
try, and their points carry the script flags of one (`point.flags` in the report). A cutscene that only follows another
one has no point: use the first one's.

The chapters before are done as with `--after`, and the steps before the point are left the way the game leaves them.
`point.place` in the report is the step's marker on the map. The party stands where the base save has it. `--next` does
nothing with `--at`.

The chapter shows once the game has saved and loaded the state. A new game needs nothing else. A base save that has
taken the chapter needs a boot before: steps 1 to 4 above with `<out>.rewind.txt` as the state and no grants, then
again with `<out>` on the save that made. Without it the game finishes the chapter a second time, with its rewards.

## What the story leaves

The scenes of the story do more than move it on. They mark people as met, set links on the Affinity Chart, open and
close parts of New LA, finish small missions and hand out items. `savegen.py` reads the scripts of your own game and
writes what the scenes up to that point do:

- **Seen marks** of the scenes, and the flags they write.
- **Flags of the chapter's field script**, from its functions that play one of those scenes. Flags that an event waits
  for are left out: they are the script's own switches.
- **Named settings**, such as achievements. The game's own setter makes them, through `status` lines in the grant file.
  People met and links of the Affinity Chart that the next section covers are in the state itself; with `--links off`
  the links are `status` lines too. The achievements show their messages in the boot that makes the save.
- **Small missions** the scenes start: done when a scene also ends them, else under way.
- **Items** the field script hands out.
- **City scenes**: between chapters a player picks one of six. A state has them picked in order.

A scene counts when it moves the chapter: it sets a story value, ends a step or takes the chapter. So does one that
leads into such a scene, or that such a scene leads into. When only one of several can play, it is the first. Scenes a
player can miss are left out, and so is what a scene writes only if something else holds, such as a mission being
done. With `--at`, the scenes before the point count.

The mission given with `--mission` stands where its own options say, whatever a scene does with it.

The values are the ones the scenes write; only people met and the links of the chart follow the side missions. In a
player's save others have moved on since too, through side missions or by looking at things. `--learned off` writes none
of this. It is also what `--bdat` does, which has no scripts to read.
Reading the scripts takes a few seconds, about ten for the last chapters.

Some values do not come from those scenes, yet nearly every save we have holds them by a given chapter. `held.py`
lists 43 of them, learned from our own play runs and from public saves, and a state has those of its finished chapters:

- 11 places found, two regions and three opened treasure boxes. What was in the boxes is not granted; the report gives
  their number under `bypassed`.
- Eight flags the prologue sets, and two that chapter 7's script sets. Event points of that chapter wait for those two,
  so they come only once it is finished.
- Three people the player has met by then, with 14 flags between them.
- Three flags we can't explain. That the saves have them is all we know about them.

At least 9 in 10 of the saves past the chapter hold each value. The late ones rest on few players: four from chapter 9
on, two from chapter 12 on.

Three rules come with them. From story value 3002 on, New LA's hexes show on the map. From 3010 on, everyone who has
joined the party has the mark the game gives a recruit. And a region counts as discovered when a place in it is found.
`--learned off` leaves all of this out too, though what
[the story asks of the map](#what-the-story-asks-of-the-map) can still show New LA's hexes (`--gates off`).

### Where the missions led

Whoever finished a mission has been where it sends the player. A state has what follows from that for each of its
finished missions and steps, read from the game's tables and placement files:

- **Places**: the spots a step marks lie in places, and those are found. So are the places an opened treasure box stands
  in. Steps that gather items don't count, since their items can be had elsewhere, and of a step with two exits only the
  one taken does.
- **Treasure boxes**: a step that gathers items right at a box gets them out of it, so the box is open once that step is
  finished. What was in it is not granted, and the report says so under `bypassed`. Seven boxes in the game are like
  that.
- **Map segments**: the segments a mission clears are cleared, and the regions of the places are discovered.

FrontierNav sites are not among the places: a site is found with its probe. What the player found or opened on their own
way is not in the game's files, so the rest stays the base save's. The [map options](#the-map) can add to it. The
report's `notes` say how much this added. `--learned off` and `--bdat` leave it out. Segments of missions are then
cleared only in the zones that the map options or the story's survey rates write.

Compared with 77 real saves, given only the steps each had finished, 4,485 of 4,491 places were right, and so were all
the boxes and segments.

## Talks, people met and the Affinity Chart

The talks of a mission leave more than its steps: the game marks each one as played, they make people known (name, face,
job), and they move on the links of the Affinity Chart, which join two people and show one of the pair's texts.
`savegen.py` reads the scripts of the missions a state has done or under way, and writes what these leave:

- the talk that starts a mission, and the ones that end its steps, by the exit the choices take;
- a script a mission plays by itself, such as at a spot on the map or when a step ends;
- a mission's talk that the game's tables list for a step, or for a mission still on offer;
- the scenes of the story.

They are replayed in the order a player can first do them: a mission when the story reaches what its offer asks for, or
after the mission whose talk hands it out. A few that neither way gives a date come first, so a link that one of them
and another mission both set can show the other's text. What a script checks is judged at that moment, so a talk that
goes another way once some other mission is done does so here. The last one to set something wins: when a person turns
out to be somebody else, the first one is unknown again. The names of the people a link joins are known too.

Two things no script tells are chosen by what real saves have more often. When the answers of a talk set different
texts, it is the highest. And neither a mission nor a scene sets a link that has moved on back to its first text.

When several talks can end the same objective, or a step needs only one of its objectives, the first one that can
counts. For a mission in progress, an event on the map that waits for its active step hasn't happened yet.

What people say when nothing asks for it is left out: a mission done doesn't tell whether the player heard it. In a
player's save more people are therefore known, and on its chart some links are further on, or show where these don't.
Missions done in another order can give another text as well.

`--links` adds links: the rows it names, or `all`, show their first text unless a mission or scene set another.
`--links off` leaves the missions' links out. `--learned off` and `--bdat` leave out all of this section and the one
before, and don't read the missions' scripts, which takes about five seconds and stops at a damaged one.

## Missions in progress

`--mission` puts one mission in progress. Its name is looked up in your own game's text, and a close match is enough
when only one is close. The report names missions by id.

    python tools/savegen/savegen.py --game <game folder> mission find <words of the name>
    python tools/savegen/savegen.py --game <game folder> mission show 250
    python tools/savegen/savegen.py --game <game folder> state --mission 250 --step r258 --out m.txt

`mission show` lists when the mission is offered, its steps with their objectives, and the steps where a choice picks
the way on.

- **Story**: `--after`, or else the earliest chapter end the mission is offered from; an earlier `--after` is an error.
  The missions the offer asks for are done, and the report lists under `bypassed` what of the offer isn't met or isn't
  checked ([Limits](#limits)). Some missions, such as the small ones another mission's step hands out, have
  no offer condition: `mission show` says so, and `--after` picks their story.
- **Conflicts**: a mission that something else in the state needs done, such as the License for `--skells`, is an error.
- **`--step`**: a number on the route, `r<row>`, `first` (default), `last`, `first talk` or `last talk`.
- **`--choices`**: `a` or `b` for each step with a choice, in the order they come up (`a,b`). A choice left out is `a`,
  and the notes say so.
- **`--objectives`**: `done` (default) meets the earlier steps' and leaves the active step's to the player. `full` meets
  the active step's too. Numbers set the kill counts of its fights, one per objective; `,3` skips the first, and
  `full` works for a single one too. `none` also
  leaves out the small missions earlier steps asked for.
- **Talks**: when a talk of the active step looks for an item, that item is granted (not with `none`).
- **Place**: `mission.place` in the report is the active step's marker on the map.

The mission shows in the game once the game has saved and loaded the state. `--next` does nothing with `--mission`.

## The map

Without these options the map is the base save's, apart from what [real saves hold by then](#what-the-story-leaves),
[where the missions led](#where-the-missions-led) and [what the story asks for](#what-the-story-asks-of-the-map). Each
takes a comma list.

    python tools/savegen/savegen.py --game <game folder> state --after 8 --landmarks primordia,noctilum \
        --fn-sites primordia=12,203=2 --survey primordia=60,noctilum=30 --tyrants primordia --collectopedia primordia \
        --out map.txt --report map.json

| option | what the list holds |
|---|---|
| `--landmarks` | `all`, zones, or kinds: `landmark`, `unexplored`, `viewpoint`, `area`. With both, those kinds in those zones |
| `--fn-sites` | `all`, `<zone>` (every site), `<zone>=<count>` (its first sites), a site number, `<site>=<probe id>`, `<site>=0` (stays empty), `only`, or a whole layout: `balanced`, `mining`, `revenue` |
| `--tyrants` | `all`, continents, or enemy rows (`CHR_EnList`, counted from 0) of tyrants with a segment on the map |
| `--survey` | `<zone>=<percent>` |
| `--collectopedia` | `all`, continents, or collectible ids |

A zone is `primordia`, `noctilum`, `oblivia`, `sylvalum`, `cauldros`, `nla` (all six New LA districts) or a zone number.
Sites have the numbers the FrontierNav screen shows (101 to 516), and a site without a probe id gets the basic one.

- **Hexes follow the probes**: a site's probe shows its own hex and the ones around it, as in the game. New LA's
  districts have no sites and show from the end of chapter 2 on; `--survey` refuses them before that.
- **A zone named by `--fn-sites`, `--tyrants` or `--survey` is written whole**: probes, hexes, tyrants and boxes the
  base save has there and the state doesn't are gone. Segments of missions the state doesn't have, segments of
  events and survey rewards already claimed stay as they are, so on a played base save the game can show a higher rate
  than the report.
- **`--tyrants`** places a basic probe beside a tyrant's segment where none shows it, since the game never has a hidden
  one beaten. [`enemies --tyrants <name>`](#enemies) finds a tyrant's row.
- **Further probes** from `--survey` and `--tyrants` never replace one you asked for, and never go to a site with `=0`.
  With `only` in the `--fn-sites` list there are none: exactly the sites of the list have a probe, and all five
  continents are written. The rate may then stop short, and tyrants no probe shows aren't beaten; the notes say so. The
  report lists added sites as `probes_added`.
- **Layouts** fill all 104 sites. `mining` brings the most Miranium its own storage can hold over two collections,
  `revenue` the most credits, and `balanced` aims for Miranium, revenue and storage in the proportion 1 : 1.5 : 3. Name
  single sites beside one to change them: `balanced,203=0,101=2`. In a recipe, use a list or a string for that.
  A layout names all five continents, so the generator beats no tyrants there for a survey rate
  [the story asks for](#what-the-story-asks-of-the-map). After chapters 9 to 12 that leaves all of Mira just short of
  the 15% mission 1326 wants, and the notes say so. `--tyrants primordia` beside the layout is enough.
- **Where the layouts come from**: they were solved with [fnsolver](https://github.com/beta382/fnsolver) by beta382. It
  is a genetic search, so they are the best it found, not proven best. It counts on every probe a player can own in the
  Definitive Edition except combat probes, and on every unexplored territory found (`--landmarks all`). A player has
  nowhere near all that early in the story. `fnlayouts.py` has the exact options.
- **`--survey`** raises the rate until it is reached. It opens the treasure boxes on shown hexes, beats the tyrants up
  to the party's level (`--level`; the recommended one with `keep`), places further basic probes, then beats the harder
  tyrants. The report's `map` lists the rate and the counts.
- **A zone has a highest rate**, and a note says where it stopped. Segments of missions and events are cleared only by
  finishing them (`--missions`). Boxes that need a field skill at level 5 and segments with a further condition stay as
  they are. With `--after 12`, without further missions, that leaves about 72% to 82% on the continents and up to 12% in
  New LA's districts. After the last chapter it is up to 24% there.
- **Rewards** of the survey and the Collectopedia are marked claimed but not granted, and neither are the contents of
  the boxes. The report lists them under `bypassed`.

### What the story asks of the map

Some chapters start only with a probe at a certain FrontierNav site or with a survey rate, and so do some missions. A
state has what its finished chapters and missions asked for, and with `--next ready` what the next chapter asks for. A
mission or chapter in progress counts with what it takes to start it.

- **From the game's tables**: chapter 5 needs a probe at site 301 and chapter 9 one at 403. Chapters 4, 6, 7, 10 and 11
  need 15% of Primordia, 20% of Noctilum, 25% of Oblivia, 15% of Sylvalum and 10% of Cauldros, and chapter 8 needs 10%
  of all of Mira, the average of its eleven zones. Mission 1326, which chapter 10 needs, asks for 15% of all of Mira.
- **Our choice**: the game doesn't say which hexes make up a rate. The generator beats the tyrants on shown hexes up to
  the party's level (the recommended one with `--level keep`), then puts a basic probe at the next free site by number,
  and repeats that until the rate is there. For all of Mira it works on the continent with the lowest rate. It opens no
  treasure boxes, so what is in them can still be found. A rate out of reach that way changes nothing (`--survey` opens
  boxes too, and can get further). The averages for chapters 8 and 10 raise continents that later chapters ask about,
  often past what those need.
- **Seen in saves**: every save we compared has a probe at site 116 from the end of chapter 2 on, though nothing we
  know of asks for it. A state has one too.
- **The base save loses nothing**: probes go only to sites without one, and what the save has beyond that stays. Its
  rate can be higher than the report's. Survey rewards stay there to collect. The state lines for the probes
  (`data:<offset>:u8?=`) need a game that knows them. An older one logs them as not understood and writes the rest:
  hexes shown and tyrants beaten, but no probes. Use `--gates off` there.
- **The options win**: a zone that `--fn-sites`, `--tyrants` or `--survey` names is exactly as they say.
- **The report** has the sites and rates under `map.gates`, each with who asked for it. What can't be reached is under
  `bypassed`, and so are conditions about FrontierNav totals. One finished mission is missing there: 148, whose survey
  rate only its giver's condition asks for (`--mission 148` lists it).
- **`--gates off`** leaves all of it out.

## Enemies

`enemies` finds an enemy by words of its name, or by its row, and says where it stands. The names and places are read
from your own game.

    python tools/savegen/savegen.py --game <game folder> enemies <words of the name>
    python tools/savegen/savegen.py --game <game folder> enemies --tyrants <words of the name>
    python tools/savegen/savegen.py --game <game folder> enemies <row>

Each kind has a line with its row, name, level, the hours it is out, and whether it needs a certain weather. Its spawn
points follow as `x,y,z`, ready for the plan line `warp` ([testing.md](testing.md)), with the zone in front where `warp`
needs it: three points when several kinds match, all of them for a single one. `(or another enemy)` marks a point it
shares, and `not by warp` one on a map `warp` can't go to. Squad missions are played on their own copy of a continent,
and their enemies are only there.

- `--tyrants` leaves out everything else when you search by name. `(tyrant, on the survey map)` marks the ones with a
  segment on the map: only for those does a save keep that they are beaten, and `state --tyrants <row>`
  ([above](#the-map)) sets it.
- `--lang` is the language of the names. The default is `lang` in the game folder's `xcx.ini`, else English.
- At most 12 kinds are listed, and the last line says how many more there are. `--all` lists every one.

## Recipe files

A recipe is a JSON object in `tools/savegen/recipes` or anywhere else. Its keys are those of the options table, plus
`name` and `about` for people. An unknown key is an error that names the closest known ones.
`flight` and `all_tips` are `true` or `false`. A list can also be one string with commas.

```json
{"name": "flight-ch10", "after": "10", "skells": ["license"], "flight": true, "party": ["Elma", "Lin", "Irina"]}
```

## What a state holds

- **Story**: the story value at the chapter's end or the point, and every chapter up to it done with the steps on each
  main chain.
- **Prerequisites**: the missions each chapter's map hex requires, and the ones needed to offer those.
- **Mission log**: every done mission is in the accepted list, in the order a player takes them.
- **Members**: recruit flags and recruit missions. A member `--members` leaves out isn't recruited, also when a scene
  of the finished story does it. Lin and Lao aside: they follow the story. Each recruit wears the gear they join with,
  and it is in the item box.
- **Room in the item box**: the game holds back 10 places in each of the lists for ranged weapons, melee weapons and
  armor for every member who has not joined. A state frees them for the members it recruits, for those whose joining
  mission is finished, and by the story for Lin (from the end of chapter 3) and Lao (from chapter 4's second step).
  Gwin, Doug and Irina join in one scene, so theirs are freed once all three have joined.
- **Finished missions**: their steps, objectives, kill counters and check flags, by the route the choices give.
- **Skells**: the License Skell once its mission is done; flight once mission 1564 is done.
- **What the story's scenes leave**: seen marks, flags, named settings, small missions and items
  ([above](#what-the-story-leaves)).
- **What real saves hold by then**: places found and their regions, New LA's hexes, a few boxes, people and flags, and
  the mark of each party member (same section).
- **Talks**: the ones the story and those missions have played, the people met in them, and the links of the Affinity
  Chart they set ([above](#talks-people-met-and-the-affinity-chart)).
- **Where the missions led**: places found, treasure boxes opened and map segments cleared
  ([above](#where-the-missions-led)).
- **Map**: the probes and survey rates its chapters and missions asked for, and what the [map options](#the-map) ask
  for. The rest is the base save's, apart from what the two entries above it and real saves give.
- **Outside the flag store**: the game clock running, and past chapter 3 the online tip seen and Offline chosen.

## A cleared game

`--after 13.3` gives the save the game itself makes once chapter 13 is over. It never leaves one at that chapter's own
end: after the last scene it puts the story back to 12023, the end of chapter 12, and sets chapter 13's missions, steps
and scene switches back, so that it can be played again. Flag 41200 tells such a save from one that has only finished
chapter 12. The generator does the same from the game's own list, `SYS_ClearRewriteFlags`.

What the chapter gave stays: Al, the scenes seen, the marks of its three acts, the places its missions led to. The five
holofigures and three tips of the clear are there too. Five cleared saves of two players have every flag of the game's
list at the value it has here, except 41202, which none of them has set and the generator leaves out. The money the last
scene gives, records and achievements are not written. A mission the clear sets back can't be asked for with `--mission`
or `--missions` there.

## Limits

- A state is for testing at that point of the story, not for playing on: the next chapter can ask for more than its
  missions (next item).
- What a condition asks for besides missions, the story, probes and survey shares is not written: the party's level and
  members, affinity, FrontierNav totals. The report lists those under `bypassed`, also when an option sets them, and the
  choices the generator made under `notes`.
- After chapter 2 the story value is 3002, because a save made at that chapter's own end never finishes loading. The
  game starts chapter 3 by itself, so it is taken there, at its first step. Use a base save that hasn't taken it.
- The map apart from what [the missions led to](#where-the-missions-led) and real saves hold, the [map options](#the-map) and what the story asks for, side missions the state
  doesn't name, and people met only by talking to them (three aside, [above](#what-the-story-leaves)) are the base
  save's.
- Miranium and the inner wear that the story's scripts hand out are not granted. The report says so in `notes`. The
  money a scene gives isn't either: `--funds` sets it.
- Cross and Elma wear the base save's gear unless `--gear` says otherwise. Gear comes as new pieces, without augments or
  upgrades, and Skells with their preset's parts and name.
- `--gear shop` dresses Cross and the state's members in the strongest pieces that shops sell for the state's level: of
  the two arms makers open in a new game, and without suits that cover several places. That is what class and level
  allow, not what a player could pay for. Cross gets weapons only when `--class` names a class. Named pieces win in
  their place: `shop,Lin:armor:45`. A named suit also empties the places it covers, with or without `shop`,
  and a recruit's joining suit comes off for a piece named under it. A suit worn in the base save stays on: name a
  piece for the body too.
- On a base save past the new game, the state also changes what is worn: a recruit who had joined there is back in the
  gear they joined with, and what they wore stays in the item box. `--gear keep` leaves it on. It can stand beside
  named pieces: with `keep,Lin:armor:45` only that piece changes. The report's `notes` name the recruits.
  Members the state doesn't recruit keep what they wear, also Lin when `--members` leaves them out.
- Each recruit's pieces have fixed places in the item box, the highest that every state can use (up to 788, counted
  from 0; armor from 733, weapons from 768). A base save with pieces in those places loses them, also when Cross or
  another member wears them. Lists have gaps, so a save can reach that far with 450 pieces. `--gear keep` leaves the
  box alone.

## Modules

All are in `tools/savegen/`.

- `savegen.py`: the command line, recipes, and putting a state together.
- `gamefiles.py`: reads the game's archive and data tables.
- `gameconst.py`: chapters, offsets, columns and flag indexes.
- `conditions.py`: the game's condition rows and mission chains.
- `rules.py`: what finished missions store.
- `points.py`: the points inside a chapter.
- `learn.py`: what the story's scenes leave.
- `held.py`: the values real saves hold that the scenes do not give.
- `cleared.py`: what the game rewrites once chapter 13 is over.
- `places.py`: the places on the map, their regions and New LA's hexes.
- `relations.py`: talks played, people met and the links of the Affinity Chart.
- `missions.py`: mission names, offers and routes, and a mission in progress.
- `sbv2dis.py`: lists the game's event scripts.
- `fields.py`: money, division, affinity, party, class and links asked for.
- `classes.py`: what a class teaches by rank.
- `shopgear.py`: the shop gear of `--gear shop`.
- `fnlayouts.py`: the FrontierNav layouts of `--fn-sites`.
- `boxitems.py`: the gear recruits join with, in the item box.
- `visited.py`: the places, treasure boxes and segments the finished missions led to.
- `world.py`: places found, probes, tyrants, the survey rate and the Collectopedia.
- `enemies.py`: enemies by name, with their levels, hours and spawn points.
- `grants.py`: the grant lines for items, gear, Skells and fuel.
- `didyoumean.py`: errors that suggest the closest name.
- `compare.py`: checks a made save against what was asked.
- `readback.py`: reads the flags, missions, items, gear and Skells out of a game data dump.
