# Simulated online: builds and looks

How each BLADE of the pool ([squad-and-pool.md](squad-and-pool.md)) comes to look and play the way they do. All of it
comes from the game's own tables, read at run time through the game's own table reader, so a BLADE only ever has
something a player could have had at that level. Code: `runtime/sim_looks.c` (looks) and `runtime/sim_build.c`
(everything else).

![A close-up of the Player List showing faces, levels, classes and weapons.](../images/sim-online-builds.webp)
*Player List close up: faces, levels, classes, weapons*

## Looks

Made the way a player makes an avatar in the creator, from the creator's own lists: the player faces and their
limits, the hairstyles each face offers, the voices, and the creator's presets with their natural colors.

- About 40% a preset with one or two changes, 45% mixed from parts, 15% bold (unusual hair or eye colors, face
  paint, the ends of the height range).
- Beards and mustaches only where the face offers them.
- A story character's look or hair never appears.
- **Head gear:** most armor covers the face, so most BLADEs wear a fashion head piece that barely shows (a headset,
  glasses, a small bandage, a flower). About one player in eight shows their helmet. The game's own Show
  Headgear option still applies.

## Class and rank

A level earns a number of class ranks (about three quarters of the level, a little either way). A BLADE walks the
game's promotions: the starting class, then a first class of one of the three lines, then one of its two next
classes, then that one's last class, ten ranks each. Not everyone sits at the top of their class: someone who just
mastered one is usually already a rank into the next. Past the last class, some veterans are partway through another
class, some settled back into one they mastered.

## Weapons and armor

- Weapons of the class's two weapon types, close to the level.
- Armor as a whole matching set or as single pieces, and fashion gear for 10-40% of players depending on level. Only
  pieces with a model for the BLADE's body.
- Augment slots are empty for now: no BLADE has augments yet.

## Arts, skills and soul voices

Each BLADE builds around one style, the way players do, and how tight the build is follows their habit (dedicated
players most of all).

- **Arts:** only arts they know for their current weapons: what each class they ranked taught, plus the arts the game
  teaches through the followers, each known with a chance that grows with level and with how seriously they play.
  The palette starts with a damage art per weapon and a favorite of their own, then fills toward the style. A palette
  with eight known arts is always full.
- **Skills:** the classes they ranked teach a pool of skills; the current class's slots (its own count from the class
  table) are filled from it, weighted to the class's own skills and to the style.
- **Levels of arts and skills:** a budget that grows with level and time on Mira goes first to what they value most,
  maxing it, and the rest get what is left. Not everything is maxed.
- **Soul voices:** a style per BLADE (balanced for beginners and some others, otherwise one of the two styles their
  class leans to), extra triggers by level, Skell lines only from level 30. About half of the casual players never
  open the menu and keep the game's default set. The chosen lines are then adjusted until the Status screen's chart
  shows the style.
- Only rows the game's tables confirm are ever written.

## Profile

A profile line from the game's own comment table.

## Cost and limits

- A BLADE's build is made from their seed whenever their record is filled, so it is the same every time until their
  level grows; nothing of it is stored.
- Augments are not generated, so level 99 BLADEs are weaker than real endgame players.
- Which follower teaches which art, and from when in the story, is not mapped: a chance by level stands in for it.
