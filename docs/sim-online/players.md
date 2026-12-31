# The players of a co-op room in each other's world

The second piece of step 4b of jmars125/xcx-recomp#396, on top of the play session of [provider.md](provider.md). Each
member's character stands and walks in the other members' worlds. The game replicates, builds, moves and animates it
with the code it has for online missions; `runtime/coop_players.c` does what a mission's setup would have done.

## This game's player

Once the session is up and the player stands in the open world, the game's own function makes the player's network
object (main+0x446720). The object is tied to the character in party entry 0: the character gets the network part that
characters have in a mission (main+0x1fe93c, 0x1ed56c, 0x1feadc) and a weak reference to the object. From then on the
character's update tells the object what it does.

In a mission the online controller updates the objects. In the open world that pass is off, so the object's update
(main+0x43e140) is called here, once per controller update. One word is written after it: the last state that the
object posted an event for. Only a mission posts those events, and while the word differs from the state, the game
sends the whole object each time.

The other players' characters are stepped on the same condition. In a mission the controller's own pass updates every
object and the characters tied to them (the controller's byte +0x10e9, the interface's +0x21); stepping them here as
well would drive each one twice. Outside a mission the two bytes stay 0, so in a co-op session the step runs every
update.

After a change of scene the player has another character. The same object is tied to the new one, and the others get
the whole object once more.

A change of gear, fashion gear too, also makes the game build the character again (main+0x12bae0, where a hook takes
note of it). In a mission the game then gives the object the player's data from the save (main+0x462c80); outside of one
it leaves that out, so the same is done here, with the game's functions (main+0xd5dc, 0x34a700, 0x449710), once the new
character is there. Nothing is sent after a mere change of scene, when the looks are the same.

## Another player

| Step | What happens |
|---|---|
| its station enters the session | a party entry is chosen: the highest one that is empty, else the highest one with a story member; never entry 0 |
| a story member stands there | its record is kept, and the game's own removal takes the character out (main+0x1ef7e0) |
| the entry is empty | the game is asked for the character with its own command (main+0x445f80) |
| its station leaves, or the room ends | the character is removed, the record is written back through the game's setters, and the game places the story member as it does after a fall (main+0x12be18). When a change of scene has built that member before the queued command (main+0x123890) runs, the command is left out: it would build a second one |

Each player is in entry 0 of its own game, and its object says so. The object is told the entry it has here
(main+0x43e4c0) before the game builds anything from it, and again after each read (hook at main+0x43ebbc). While the
entry is not ready, the game's step after a read is left out; that step compares two counters in the object, so the
next read does it.

The game also asks for the character by itself when the looks that came with a read are new. One request is enough: two
would build the character twice at once, and the second build can find the first one's files being released. So ours is
left out when the game has asked.

When a player who is already there changes gear, the game takes the character out and builds it again from the new data
by itself; the party entry stays as it is meanwhile. If this game is in a change of scene just then, its step after the
read is left out, because the character the game has put into the entry for its own party would stay behind. The
player is then built from the object as it is afterwards.

When a station leaves, the game itself removes the character and the Skell in the party entry with the number of that
station's player (main+0x44661c). In a mission that entry is the player's; here it is usually a story member's, so that
lookup finds nobody while our session runs (calls at main+0x44663c and 0x446664), and the rest of the step stays.

The mustache and beard styles of the facial hair head mod are not in the game's data of a player. The games tell each
other in a message of their own, `DOMAIN_LOOKS` (domain 3): [character-creator-beards.md](../character-creator-beards.md),
"A co-op partner".

**Levels.** The game sends a player's data when the object is made and after a change of gear, so a level gained in between
would stay unknown to the others: the old level, and HP over the old maximum. Giving the object new data would make
the others build the character again, in the fight that paid the level. So each game tells the levels in a message of its
own (`DOMAIN_LOOKS`, type 2): four bytes, the player's own level and, from the owner's game, those of the companions in
party entries 1 to 3 (0: none). It goes out when one changes, when a member arrives and once a second, and is not
answered; a build that does not know the type drops it. The game that shows the character puts the level in the party
record, gives it to the numbers object (main+0x1ef060) and has the fighter part's numbers made again, as the game's own
walk over the party does (main+0x1791b0). HP keep their share of the maximum until the player's own next arrive: the
level-up (main+0x6b050, then its event 0x73) fills them on the player's own game. The save is not touched
(`level_follow` in `runtime/coop_players.c`).

The entries in use are held through `party_slot_hold` ([coop.md](coop.md)).

## The owner's companions

Step 7 of jmars125/xcx-recomp#396: the AI companions belong to the owner, the creator's game, and the others show them.
The owner sends a companion as the game sends a player, with a network object of the same type, which names the
companion's party entry in the owner's game (1 to 3) where a player's names 0. On a game that is not the owner's, an
object from the owner that names entry 1 to 3 is that companion's; one that names 0 is the owner's player. An object
from another station that names an entry is no one's: only the owner has companions.

A companion goes through the same steps as another player, in the entry it has in the owner's game, so that what names a
companion by its entry means the same one on every game. When another player holds that entry here, it takes the
highest free one. With two players this game shows `this game's player, companion, companion, the owner`; with three,
where the owner holds an entry for the second joiner and shows one companion, `this game's player, companion, the other
joiner, the owner`. This game's own story members leave for the session and come back after it, as for a player, and
stay in its save.

When the owner's station leaves, its player and its companions go together.

**On the owner's game.** A party entry shows its companion while an AI member stands in it (its record's mode says a
follower, not this game's player or another game's) and no other player holds it. Once this game's player has its
object, the game's own function makes the companion's object (main+0x446720) with the descriptor a mission gives for a
member of its party, whose party entry is the companion's. The object is given the member's data with the game's setter
(main+0x449710), as the owner's refresh (main+0x462c80) gives the player's. That setter raises the data's version, which
makes the receivers build the character again, unless the object's byte "no data yet" (+0x56a) is set; making the object
used that byte up for the player's data, which it copies, so it is set again for this first call and the companion is
built once. The object is then tied to the companion's character as the player's is, and updated with it.

When another member comes into the entry (Active Members), its data differ from the ones the object was given, and the
setter is called again: the receivers build the new member once. A change of scene leaves the entry empty for a while
and keeps the object; the new character is tied to it. When the member leaves the party, or a player takes the entry,
the object goes (main+0x43e380, main+0xbae8b0). On the other games the session then lets go of it; the companion that
held it leaves, and the game's own member comes back into the entry.

**Active Members.** The main menu greys the row while one of the party's members is not free: before it lets the player
open the screen, a function (main+0xf17b8) asks it of each entry's character (main+0x1f8254, from four calls, one for
each entry). A character that another game drives is never free here, because its state is that game's; in a mission,
where such characters stand, the main menu is not there. So the owner, who decides the party, could not change it while
anyone was connected. On the owner's game the question about an entry that another game's player holds is answered
"free" (hook at main+0x1f8254, by the caller's return address); every other entry and caller gets the game's own answer,
and on the other games the row stays grey, as their party is the owner's.
On the owner the screen shows the other player in its entry as a player character (in the run "Cross", Drifter, with the
other player's face). A reserve member put there would not stay: at the next update the entry is held again and the
member who is away goes back into the list (an in-game run, `am9`, with the party list read at each change). So the
screen refuses that entry as it refuses the avatar's. Its press handler (main+0x89d2bc), while an entry is being chosen
(state 0 at +0x58), reads the chosen entry's kind from the screen's own copy of the party records (+0x60, eight bytes
apart, from the record's +0x564; 1 is the avatar) and for kind 1 plays the game's refusal sound and shows its notice
(message 546, "cannot leave the party") instead of the reserve list. On the owner, for an entry another game's player
holds, the hook at that handler marks the copy as the avatar's for one call of the game's own handler and puts it back;
every other state, entry, caller and game is the handler's own.

**In a fight (10b).** Once a fight's records leave the owner's game (the action pool,
[enemies.md](enemies.md)), its companions' records reach the copies too: their attacks and Arts, and their behaviour
requests (record 0x13). The receiving game's reader hands such a request to the copy's own agent, as a mission does for
a monster's, and the agent runs the behaviour with its animations and actions. Its move tasks also give the actor a
movement input of their own (main+0x1ee8ec(actor, target, speed); every caller is a behaviour task). A copy is already
moved by its object, as a player's character is, and an online mission has no AI companion whose copy would get both.
With both inputs the copy ran in place where it stood. On a game that is not the owner's, that call is left out for the
character of a companion's copy (hook at the function's entry, `rt_coop_behaviour_move`); the agent still plays the
behaviour. The earlier split-screen mod found the same (its V430).

In the game (`scirpos-accepted`, the owner fights with one companion, the joiner stands by; a temporary readout of each
party entry's animation every 500 ms by the game's reader main+0x1f81a0(actor part +0x1f8), the number the game puts
into an actor record, 173 for a standing human):

| Run | Build | The companion's copy on the joiner after the fight | The owner's companion |
|---|---|---|---|
| `r10b1` | 10a | runs in place, 212, in 151 of 282 samples while it stands | 173 to 179, never 212 |
| `r10b7` | 10a and this | 173 to 176 while it stands; 210 to 198 once, walking to its place; its attacks and Arts | the same |
| `r10b3` | the same, the owner changes a member (Active Members) | the new member's copy stands; 212 for about 4 s, walking | the same walk |

The mod also kept a companion's event 0x7a out of the queue (its V348). A run with that rule and this one (`r10b6`)
looked like `r10b7`, and that rule alone (`r10b2`) changed nothing, so it is not here.

## The players' Skells

Each game makes its player's Skell object (type 5) right after its player's, with the interface's own function for that
type (main+0x446770, in place of the player's main+0x446720), from the description the game itself fills for a mission
member: party entry 0, this game's own, and at +0x35 whether the Skell may fly (main+0x173ac4(0), which the object keeps
at +0x619). It is tied to the Skell as the player's object is to the player, and its update (main+0x437af0) runs each
frame with the state it last posted (+0x1bb0) kept current, because the mission's event step that writes it does not run
in the open world; otherwise the update would publish the whole record every frame. A destroyed Skell stays gone until
it is repaired in the Barracks: while the party entry has no Skell, the object's state is set to 2 (gone) with the
class's own setter (main+0x447610, type 5), once, and back to the state it had when a Skell stands there again. The
posted state follows to 2 as well, so a destroyed Skell sends nothing until it is repaired. The game sets the
"destroyed" byte of the object's record (+0x218 + 0x3f9) when the Skell is destroyed, and the repair clears it in the
save's record only; the byte is cleared in the object when the Skell is back, because the other games' builder
(main+0xf44a0) stops at it (main+0x33e598) and would not build the repaired Skell.

Two of the object's setters store a field group and mark the whole record for publishing on every call, without
comparing: +0x1b5c (three floats, main+0x4384ac) and +0x1b68 (four, main+0x4384fc), once per update each. A Skell that
stands still so sent its whole record about 30 times a second, 33 to 42 KB/s per other player. The player's own setters
(main+0x43e4e0, main+0x43e534) mark only a value that moved by more than 1e-6. For this game's own Skell, a call whose
values are all within 1e-6 of the stored ones is left out (hook at the entry of both setters), store and mark both, so
the comparison is always with the last value marked and a slow drift is sent once it adds up. The first call of a new
object always goes through: both setters set +0x1b58 to 1 (main+0x438538 reads it) and nothing else writes it, so it
is 1 as the game makes it. Movement, turns, flight and fights are published by the record's other fields and are not
touched. A standing Skell now sends about 0.2 to 0.5 KB/s; hovering stays at about 5 KB/s (another path).

Another game's Skell object names the entry its Skell has in that game, 0 for its player. After each read of such an
object (hook at main+0x438580) it is given the entry its player has here, with the class's own setter (main+0x438378),
before the game builds anything from it; a Skell that stands still sends its record once, and that read may come before
its player has an entry, so the update gives it the entry too. The object is held with an owner's reference from its
first read and let go when its station leaves or the room ends.

Its own update builds the Skell: for an object of another game it publishes nothing, and it asks for the Skell
(event 0x4a) when its state differs from the one it last posted. It posts only while the interface's events byte (+0x21)
is set, which outside a mission is clear, so it is set for that one call. The update runs after the Skell's player
stands here and once the entry's record is a network member's (the game names the Skell's model from it). Two Skells
built in the same frames get the same heap group, so one is built at a time, the next once the first has loaded its
files (main+0x1fb248). A Skell of this game's own that still stands in an entry the other player now holds is asked to
go first (main+0x1ef7e0), and the build waits for it, 5 s at most: the game would give the new Skell that Skell's heap
group while it still stands. After a world reset that removed a built Skell, the object asks for it again (bit 3 of
+0x66).

In the game over a link that loses 10% of datagrams each way (60 ms): the owner boards, fast travels riding, fights from
its Skell, flies and stands; a joiner leaves and joins again riding. Each copy ends at the owning game's place and
facing to the tenth of a metre, and the flag at +0x1b58 is 1 throughout (runs `send1`, `send2`; `sbase2` is the same
route without the rule).

In the game, the owner on foot on a save with two Skells and the joiner on another save, riding its own Skell: on the
joiner the owner's Skell stands where the owner parked it (`s11d`); without this
piece nothing stands there (`s11n`). With the same save on both games (`s11c`) every game built the other's Skell, also
when the joiner left and joined again.

The Skell's looks (its parts, gear and colours, chosen in the Barracks hangar) are a record the object keeps from +0x218
and gets from the creation. The game builds the Skell actor again when they change; in a mission the owner's refresh
(main+0x462d80) then makes the record anew from the save (main+0xd75c, main+0x34a830) and gives it to the object with
its setter (main+0x4380b8), which raises the object's appearance revision (+0x618), and the other games build their copy
again. That refresh finds the object by the session member's index as party entry, which outside a mission is not entry
0, so each time this game's Skell is tied to a new actor after its object was made, the record is made the same way and
given to the object only when the comparison the receiving game makes before it builds a Skell again calls the two
different (parts main+0x461ad0, gear main+0x461bc0, colours main+0x461cac, and +0x3f4 and +0x3f6). A record compared
byte by byte also differs in values a fight changes, and a revision raised for those would build the other games' copy
again, on foot, before its riding is restored.

In the game, two copies on one PC, the joiner went to the Barracks hangar and back while the owner watched: a new colour
(Customize Colors, All Armor, red) and two weapons set there (a railgun on the left back, a missile pod on the left
shoulder) were drawn on both games. The joiner told the others once, and the owner's game built its copy again once. A
second visit without a change told nothing, nor did opening Customize Colors and backing out. A fast travel and a join
tell nothing either (`s11cr`). The hangar writes the six colours at +0x364 of the record as hue, saturation, value and
alpha.

## Riding

The game carries "rides or not" between games only in the boarding and getting-out records of a Skell's object, which
come once. A player who already rides when the session starts, or whose Skell is built again after a fast travel, never
sends one, and a record that comes before the Skell stands here is dropped. Each game therefore tells the others whether
its player rides, as a bit of the status it sends four times a second ([provider.md](provider.md)): its party entry 0
with the on-foot byte (+0xa) 0, read only while the entry is settled (its byte +9 is 1 and the on-foot byte 0 or 1); a
travel builds the entry again, and the answer from before holds meanwhile.

On the other games the entry of that player is compared with the report. Ridden here means the on-foot byte 0, the
Skell the active body (actor flag bit 3) and its pilot aboard (bit 0 clear); on foot, the byte 1 and the character the
active body. When they differ, the game's own steps make it so: the on-foot setter (main+0x1753ec) and the entry's
function that applies it (main+0x111d68(entry, 1, 0)), as the game's world setup does. For a Skell just built here (one
that has not yet been as reported), while both actors have no request of their own pending, this happens at once;
otherwise the record the game sends for a boarding or a getting-out has its
turn first, and the steps come after two seconds, for a boarding with the boarding's own routine for the pilot
(main+0x1ab580) and the Skell's boarding event (0x3d to its handler) before them. A character left without the
active-body bit gets it from the actor's own switch (main+0xf94f8), a Skell from its own (main+0xfc040). It tries again
every half second, 40 times at most; new actors (a world reset, a fast travel) begin the count again. A Skell that was
already as reported gets no "at once": a getting-out record that comes before the status saying "walks" would otherwise
be undone for a moment. A ridden Skell that stays in its parked animation (0x2c) for 120 updates gets the
boarding event again, three times at most.

The game's receiver drops an event record whose actor it does not find (main+0x441404). After it looked up the actor
(the call at main+0x4413fc), the records of a received Skell that does not stand yet are kept, 48 at most, and posted to
the Skell in their order (main+0x1f07dc) once its motion part is ready; a take-off right after a fast travel is such a
record. A record that comes while kept ones still wait is kept behind them, and the game is given no actor for it, so
that it does not reach the copy ahead of them. Past 48 the oldest goes, since the newest (a take-off, a landing) tells
most about the Skell now. Nothing is kept for a Skell its owner reports gone (object state 2: destroyed, or another
world without it), and what was kept then is dropped, so a repaired Skell gets only what comes after it. An entry that
goes back empty when its player leaves is set on foot with the setter.

In the game (owner on the Skell save, joiner on another save riding its own Skell, no cheats): the joiner's ridden
Skell is ridden on the owner from the join (`r11b`); the owner's boarding and getting out, and the joiner's, are seen
on the other game through the game's own records (`r11b`, `r11e`); both riding, the owner fast travels to FN Site 110
(skip travel 94): the joiner follows, each game builds the other's Skell again, it is ridden at once, and three event
records of the owner's Skell that came before it stood were posted to it (`r11i`). The owner gets out and boards again: the joiner shows it on foot, then riding, and the getting out is not undone;
on the owner the joiner's riding Skell is ridden at the first attempt (`r11bf`). The owner changes its Skell to vehicle
form (the left stick press), drives about 50 m, changes back and does it again: each change and drive reaches the joiner
as event records of the Skell's object (0x3, 0xe, 0xd, 0x1, each followed by 0x7b), the game takes every one at once,
and the joiner shows the owner's Skell in the form and place the owner shows (`sform4`). Nothing is added for this.

What a pair sends: a parked Skell nothing more than its player on foot (3 packets, about 160 bytes a second); a ridden
Skell driving about 5 KB a second; a ridden Skell standing still about 0.2 to 0.5 KB a second. As the game makes it,
a standing Skell sends 33 to 42 KB a second, one whole record of about 1.2 KB per update, because two setters mark the
record on every update and a publish with nothing changed sends the whole record (main+0xbb1d70, main+0xbb64a0); the
rule under "The players' Skells" leaves those calls out for this game's own Skell.

## The companions' Skells

Step 11e. The owner makes one Skell object for each companion that has a Skell, with the same function and description
as its player's, naming the companion's party entry (1 to 3). The object's making copies the owner's player's Skell
record (main+0x34a830), so the member's own record (the second part of its data, +0x348) is given to the object with
the class's setter (main+0x4380b8). The making used up the object's byte "no record yet" (+0x622); it is set again
before this first call, so the setter raises no appearance revision (+0x618). Without that the other games build the
Skell at once, before its character, and again (the split-screen mod's V311, V312, V322). When another member stands in
the entry, its record is given the same way, this time with a new revision, and the other games build its Skell again.
The object is tied to the Skell and updated as the player's is, set to state 2 while the member has no Skell (destroyed,
or none) and back when it has one again, and goes with the companion's object.

On the other games, a Skell object from the owner that names entry 1 to 3 is that companion's. It is held from its first
read, given the entry the companion has here, and built as a player's Skell is: after the companion stands there, one
Skell at a time, after a Skell of this game's own left in that entry has gone. It is let go when the owner's session lets
go of it, when the owner leaves, and at the end.

In the game (the owner and the joiner on the two-member Skell save, one companion; the owner travels to FN Site 110 and
boards, the joiner follows; no cheats): the owner made the companion's Skell object; the joiner built that Skell after
the companion stood in its entry, and again after the travel (`s11e1`, `s11e2`). From the same place after the travel,
the joiner shows the companion's parked Skell where the owner shows it; with master (`s11en`) nothing stands there.

## The AI's Skells

Step 11f. A Skell a person drives posts its events with main+0x1f0650, which puts each one into the Skell's own queue
(main+0x1fdbfc) and publishes it as an event record (main+0x1f0700), so the Skell's copy on the other games handles the
same event. For a Skell its AI drives, the game posts four events to the local queue alone: the flight phases 0x29 (the
behaviour task, from main+0x4805c and main+0x482fc), the attack 2 and the Art start 0x2c (the behaviour script's
commands, main+0x3c7c40 and main+0x3c78a0) and the stop 1 (main+0x3c7ca4). A person's Skell posts the same events with
the same payload through main+0x1f0650. An online mission has no AI companion, so nothing in the game publishes them.
On the owner's game, an event from those five calls to the Skell of one of its companions is also published, with the
second half of main+0x1f0650: the animation from main+0x1f81a0 and main+0x1f0700 (hook at main+0x1fdbfc). The local
queue call runs as before; other events and other callers are left alone.

On a joined game, the owner's records carry its companions' behaviour requests (record 0x13). Their receiver
(main+0x441bc0) sets the copy's target with main+0x1ef3fc for every request (the call at main+0x441c20), and that
function posts event 0x5d whether the target changed or not. An AI asks for a behaviour right before each Art, so a 0x5d
waited in the copy's queue when the Art start came, and the Skell's component refuses an Art start while one of 17
events waits (main+0x195a28). For a companion's Skell here, that call is left out when the target it names is the one the
copy has (actor +0x138). Another target is set as before, and every request still reaches the copy's agent. The
split-screen mod measured this (its V454): before, 4 of 15 and 5 of 11 Art starts of the owner's companions' Skells
reached the copies; after, 29 of 29 and 20 of 20.

A companion's riding. The AI's boarding and getting out reach the other games as records, as a player's do, and pass
before the copy stands just the same (after a world reset, or while the Skell is built). The owner reports with its
status which of its companions ride (bits 3 to 5, one per party entry): the entry has its character and its Skell and
the on-foot byte is 0. A companion's entry never has the byte that says the player's entry is settled (+0x15 stays 0),
so the player's rule does not apply; a run that read it so (`s11f2`) reported the companion walking while it rode, and
the joiner then put its copy on foot. The joined game follows the report for a companion's Skell exactly as for a
player's (`riding()`, 11b).

In the game (both on the two-member Skell save, no cheats; the owner travels to FN Site 110, boards, is put 22 m from a
level 65 enemy and fights it from its Skell with its companion; the joiner follows):
- `s11f3`, `s11f4`: the owner reported its companion riding and on foot as it boarded and got out, and the joiner
  followed: after the travel its copy was built on foot and put on its Skell at once, as the owner's player's is.
- `s11f4`: in the fight the owner published its companion's Skell's attacks (2), Art starts (0x2c, payload 6 and 7)
  and stop (1), 14 in all; on the joiner, behaviour requests that named the target the copy had left out their
  set-target call.
- `s11f5` against `s11fb` (the same plan on 11e; the joiner is also put by the enemy): with this the joiner's party
  list shows the owner's companion as its Skell (its name, HP and GP) through the fight, as the owner's does; on 11e it
  shows the companion on foot (TP) beside its parked Skell. With this, 14 events were published again.

Not shown by a run: the flight phases 0x29 of a companion's Skell (the runs have no flight) and an Art start counted on
the joiner's copy; the counts above are the mod's.


- **The save.** A story member that is away stays in the save's party list. When the Active Members screen closes, the
  game writes that list from who stands in the party; an entry that another player holds gets its member back in the
  list at the next update. A save may be written before that update comes, in the same frame even, so the function that
  writes one (main+0xffa4, for a manual save and for the autosave) puts the list right first.
- **The story.** Records of category 1 are an online mission's shared state: flags, the clock, the weather, progress.
  They are not queued for the other games while a session runs (hook at main+0x4568d0).
- **The title.** When the player goes back to the title, the party that the entries were taken from is gone. Nothing is
  put back then, because the next party may come from another save.

If an entry cannot be given back within ten seconds, for example because the player is not in the open world, the
member's record is put back without its character. The game shows the member when it next builds its party.

## Not in this piece

The rest of a fight (the enemy's list of who fights it, quests) is in [enemies.md](enemies.md); traveling with the
owner, its fast travels and its game over are in [world.md](world.md). A Skell that is
destroyed and comes back after a repair is covered by the stand-in tests only. A player's
weapon files that the receiving game has never loaded are not loaded ahead: the game does that when it loads a mission.

## What is tested

`tests/coop_game_test.py`, with stand-ins for the game's functions: three other players beside two story members and an
empty entry, who stands in which entry, the save's party list when the game overwrites it and when it saves right after,
one player leaving while the others stay, the records and the heading of a member that returns, a character the game
asked for by itself, other gear on either side, a change of scene, the records that stay here, an end outside the world
and one at the title, and that nothing stays allocated. On a joiner: the owner's two companions in their own entries
beside the owner's player, a companion seen before its player, another joiner's object that names an entry, the save's
party list, this game's members back after the end; with three players, the companion beside the other joiner, and the
owner leaving with its companion, and one companion that the owner stops showing. On the owner: no companion in an
entry a player holds, Active Members free on the owner only and only for an entry another game holds, a member that
comes back when a player leaves shown as a companion, the first data without a new
version, the objects updated each frame, another member in an entry, a change of scene, a member that leaves the party,
and the end. For the Skells: this game's Skell object and its flight flag, the state it last posted, the two setters' calls left out only for this game's Skell, unchanged within 1e-6 and after its first call, two other players'
Skell objects given their entries here, a Skell of this game's own asked to go first, one Skell built at a time until
the first has loaded, a parked Skell read before its player had an entry, this game's Skell destroyed and back, and the
objects let go at the end. For the looks: a Skell built again with the same record, or one that differs only outside the
receiver's comparison, is not told; a change in the parts, the gear, the colours, +0x3f4 or +0x3f6 is told once, with
the record given and the revision raised. For the companions' Skells: on the owner, an object for the companion that has a Skell and
none for one without, its member's record without a new revision, the state it last posted, gone and back, another
member's record with a new revision, the object going with its member; on a joiner, the object held and the Skell built
in the companion's entry, a read after the entry was changed, another joiner's object that names an entry, and the
object let go when the owner lets go of it. For the AI's Skells: on the owner, a take-off, an Art start and a stop from the
AI's calls published with the animation and payload, and nothing from a person's call, another event, another Skell's
queue or a copy; the companion's riding reported without the player's settled byte, and on foot without a Skell; on a
joiner, a behaviour request naming the copy's target left out, another target and another caller made, and the
companion's copy put on its Skell and back on foot as the owner reports. For riding: a report that the other player rides, made at once while both actors are free,
event records kept for a Skell that does not stand yet and posted in order (one of another object left alone), a ridden
Skell left parked woken once after 120 updates and three times at most, the getting-out after two seconds, a boarding
with the boarding's own routines when the Skell's part is busy, and this game's own report, kept while its entry is
built again.

It does not show that the game builds and moves the characters. That needs two copies of the game.
