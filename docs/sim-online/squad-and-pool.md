# Simulated online: connecting, the pool and the squad

## Connecting

Online in the main menu runs the game's own Connect to Server sequence: its online tutorials (with our wording), then
the squad screen with its four choices. **Quick Assignment** puts you in a squad drawn from the pool. Play with Friends
and the two private squad cards give the game's offline answers; in Online mode Co-op or Hybrid the private squads are
[co-op rooms](../coop-with-friends.md).

Joining unlocks what the game keeps for a squad: Change Squad, the Player List and the rest. The squad never disbands
while you play. You leave it the way the game does, by returning to the title. Online needs the story point the game
itself requires.

![The game's Player List showing the squad members.](../images/sim-online-player-list.webp)
*The Player List*

## The pool

512 BLADEs, 64 per division, made once per profile from a seed (`<profile>\sim-online\roster.txt`). The same seed
gives the same people, so your squad mates are people you will see again.

- **Names** come from our own lists, in the mix real players' names have: about 40% a first name alone, 14% a first
  name and surname, 4% an initial and surname, 5% a first name with a tag, 37% handles in typing styles (one word,
  CamelCase, lowercase, underscores, dots, a trailing number). Each first name is used once in any form, surnames at
  most twice, at most 15 characters, never a story character's or famous name. Body type follows a clearly male or
  female first name.
- **How they play.** Each BLADE is casual, steady or dedicated. That decides how far they level, how fast, and how
  carefully they build their character ([builds-and-looks.md](builds-and-looks.md)). A second trait of their own decides
  how often they are online.

## Levels over real time

- When the pool is made, about 8% are level 5-12, 72% level 13-60 and 20% level 61-99, thinning toward 99.
- From then on each BLADE climbs over real calendar days toward a ceiling of their own (casual about 30-50, steady
  50-75, dedicated 75-99), at their own pace. Over weeks you see them climb, some to the top.
- About 15% arrive later, over two years, as beginners at level 1-6, and most beginners barely play, so a few percent
  of the pool always sits at 12 or under. The world never settles into a fixed list of veterans.
- Class, rank, gear and arts follow the level as it grows.

## The squad over the day

The squad is the part of the pool online now. Its size follows the local clock and the Squad activity setting
([settings.md](settings.md)): an overnight floor, an evening peak, busier weekends, Friday evening at 90% of the weekend
peak, weekdays at 80%. Who is in it is drawn again every quarter hour, so people come and go. Divisions are mixed, as
in the DE.

## The records

The Player List reads the same player block the game's server used to send. One function builds it for a pool BLADE
(`runtime/sim_online.c` `fill_record`): name, look, level, class, gear, arts, skills, soul voices, profile line and
division icon. The Status screen shows the same BLADE from it.

## Cost and limits

- The pool (names, divisions, habits) is made once per run, the first time it is needed, and kept in memory. The game's
  tables the builds and looks come from are read once, on the first frame in the world with Online mode Simulated or
  Hybrid. While you are in a squad its records are rebuilt every five seconds, and a record the Player List shows is
  rewritten only when it changed.
- The squad's players are never seen in the field: the game's field avatars need data the online service sent, and
  that is not filled.
- No real players: the pool's ids sit in a range of their own (`10.77.x.x`), so a co-op add-on's real players can
  join the same lists later ([coop.md](coop.md)).
