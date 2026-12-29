# Target Lines

In a busy fight it is hard to tell who is attacking whom. Target Lines draw an arc from each fighter to the one it is
attacking, colored by side, so a crowded fight reads at a glance. The game has nothing like it. The arcs are drawn into
the game's picture under its interface: speech bubbles, damage numbers and names cover them.

**Target Lines** is a mod that comes with XCX Recomp, off by default: turn it on in the [Mod Catalog](mod-catalog.md) (F1,
**Mods**). Its page has one setting, **Arcs shown**:

| Value | What it shows |
|---|---|
| `on_you` (*Enemies on you*) | only the enemies attacking the character you control (or the Skell you are piloting) |
| `enemies` (*Only enemies*) | every enemy's arc, none of your party's |
| `all` (*All*, the default) | every fighter's arc, your party's included |

Your party's arcs are light blue (the HUD's TP blue) and enemies' arcs red. Each arc has a soft wide stroke under a
2-pixel core (at 720 lines, scaled with the game's picture) and tapers to a point at both ends. A party arc comes out of the
fighter at half opacity and stays a little see-through (85%), and enemies' arcs are drawn over the party's, so an attack
on the party stands out. The arc of an enemy attacking you is thicker, so it reads without its color too.

![Colored arcs between suids and the party fighting them.](images/target-lines-crowd.webp)
*Target Lines All: suids and the party, party arcs blue, an enemy arc salmon*

![Arcs from the party members up to a giant they are fighting.](images/target-lines-giant.webp)
*Target Lines All: the party on a giant*

The switch and the choice apply at once. With the mod off, the game is as it is. It needs game version 2.0.0: on another
version it draws nothing.

Everything but the code is in the mod's folder, `mods/target-lines/` ([mod-folders.md](mod-folders.md)). A choice an older
`xcx.ini` holds (`target_lines`) is taken over once, at the first start with that folder; afterward the mod's own is the only one.
For a test, `XCX_TARGET_LINES` in the environment (`off` or one of the values) overrides both for that run.

## When arcs show

- Only while the character you control is in a fight, and only between fighters in that fight: an enemy that has not
  noticed you has no arc.
- With *All*, your own arc shows as soon as you press attack, also while the enemy is out of reach and has not noticed
  you. Before a fight, targeting an enemy without attacking draws nothing.
- Not in cutscenes or movies. In a fight the game's main menu cannot be opened (Plus opens the battle commands), so
  the arcs never sit over it.
- A new arc draws itself from the attacker to its target over 1.2 s, slowly at first. When a fighter turns to another
  target, the end of its arc moves over to it in 0.3 s, and so it does when a fighter goes for another body part of the
  same enemy. An arc that ends (a fighter down, the fight over) fades out over 0.15 s where it last was.

The arc rises over the two fighters instead of crossing them, so it does not hide the characters it joins: a curve from
one fighter to the other through a point above the middle, a little higher the farther apart they are (at most 4 m above
the middle of the two ends). Every arc also leans a little to its own right and enemies' arcs rise a bit higher, so two
fighters attacking each other have two arcs side by side instead of one over the other. Each end sits at the chest and
follows the body itself, so it fits a small animal, a person, a Skell and a giant alike. An arc to an enemy ends at the
body part its fighter is going for (a head, a leg): yours where the HUD's reticle is, a party member's at the part their AI
aims at. It ends at the chest when they go for the body, and always on a party member or a Skell, which have no parts. Up close,
where a giant's chest is at the top of the picture or over it, that end slides down its body, just far enough to stay in
view under the enemy's HP bar (an end at a body part stays with the reticle up to the bar).

## Limits

- A fighter that joins a fight gets its arc within a quarter second (see "How it works").
- The arcs are not hidden by what stands in front of the fighters: a tree or a hill is behind them.
- A frame in which the game draws no interface at all has no arcs either.
- With a mod that replaces the shader the game brings the scene to the window with, that draw is not recognized and no
  arcs are drawn.
- The fighters' positions are read while the frame is drawn, and the game may be working on the next one by then: an end
  can be a frame ahead of a fighter that moves fast.

## How it works

`runtime/battle_actors.c` reads the game's actor registry with plain memory reads; no game code is called and nothing is
written. Each actor keeps its current target as a handle at +0x138, an in-fight flag in its flags at +0xb6 and, through
its model, world points at the middle and the top of its body. The body part it goes for is a number at +0x2a8, and the
enemy's own list of parts says where that one is. Pressing attack sets the in-fight flag on your character at once,
before the enemy's. The party's slots say who the player controls, and for a member with a Skell whether they are in it:
the game leaves the other of the two, the pilot inside or the parked Skell, marked as fighting with a target, and it
gets no arc. `runtime/target_lines.c` picks the arcs the choice asks for and `runtime/target_arcs.c` gives them their
shape and motion.

`runtime/vk_lines.c` draws them. The game draws its whole interface into the window image, after the one draw that
brings the finished scene there (the draw the test hooks' hide-UI option keeps, known by its program). The arcs go in
right after that draw, so everything the game draws later covers them. At that point the frame's scene is drawn, so
the arcs use this frame's own camera (`runtime/scene_camera.c`). The camera is captured only while arcs can show: the
capture starts when the leader's fight starts and stops a second after it ends.

Cost: the arcs are made on the thread that prepares the draws. Each frame reads only the fighters already found; a full
walk of every loaded actor (about 45 near a fight) runs every quarter second to find new ones. Outside fights the
leader's fight flag is checked once a frame while the mod is on (a few memory reads). With the mod off nothing
is read and the camera is not captured. While the camera is captured, every draw costs a call, and each draw that binds
a 0x300-byte block is compared with the frame's few candidate blocks and up to 64 blocks already turned down.
