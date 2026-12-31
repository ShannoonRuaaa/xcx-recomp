# The co-op invite

An invite is the text a player sends a friend so that the friend's game finds the room and gets in. It is the passcode
of a room between computers ([addon.md](addon.md)); a room on one computer keeps its port as the passcode. The code is
`runtime/coop_invite.c` (`coop_invite.h`), which only turns text into addresses and a secret and back.

```text
D7Q2M-9XKDS-C0722-B150Y-W      the room with the secret 7Q2M9XKD at 203.0.113.9, port 24872
```

| Part | Characters | Holds |
|---|---|---|
| kind | 1 | `D`, `E`, `F`: a room in the creator's game, at one, two or three addresses |
| secret | 8 | 40 random bits, what the pair links prove ([link.md](link.md)) |
| addresses | 10, 20 or 29 | IPv4 address and port of each, 48 bits |
| check | 2 | notices any one wrong character, and any two neighbours swapped |

With a hyphen after every fifth character that is 25, 37 or 47 characters; the cards take 64. The letters `I`, `L`, `O`
and `U` are not used. Reading takes either case, hyphens and spaces anywhere, `O` for `0` and `I` or `L` for `1`. The
first character is a letter, so an invite is never taken for a port. The other letters are free for kinds to come: a
room at a relay has a room id in place of the addresses (issue #396, step 13).

**The addresses.** Those of the setting `coop_address`, then this computer's own on its network: the one the system would
send from to reach the internet, so with a VPN that carries all traffic it is the VPN's. An invite holds three, and three
in `coop_address` leave no room for the computer's own. All are IPv4. The joining game says
`HELLO` at all of them and stays with the first that answers ([transport.md](transport.md)), so one invite serves a
friend in the same house and one across the internet.

**Who has the invite can join, and can read the addresses in it.** It is for friends, not for a public page. The log
never holds it, and "Copy system info" and the `xcx.ini` in a bug report show the settings it is made from only as `(set)`.
Without `coop_secret` every room has a new secret, so an old invite is worth nothing. A room that starts again
([addon.md](addon.md), "The room starts again") keeps its secret, so an old invite still holds a valid one.

**A member's addresses can reach the other members.** When the creator of a room leaves, another member makes the room
again ([addon.md](addon.md), "The room starts again"). So that the others can find it, the member next in line sends
them its own addresses, the ones an invite of its room would hold, over the room's links. They are kept until the
session ends and never logged.

**The internet.** The creator's port has to be reachable: the router passes the UDP port `coop_port` (24872 for a room
open to other computers when the setting is unset) on to the computer, and `coop_address` is the router's public
address. On a private network (a VPN), `coop_address` is the computer's address there. Nothing here asks a router or
another server for anything. The F1 menu has rows for all of it ([playing co-op with friends](../coop-with-friends.md)).

Whoever is next in line to make the room again needs the same, a reachable port and a `coop_address` of their
own, or an internet room does not start again: the others give up after 30 seconds and the squad ends. It doesn't need
`coop_network`: the room stays one between computers.

## Test

`tests/coop_invite_test.py` builds `tests/coop_invite_check.c` at `-O0` and `-O2`: 3,000 invites there and back, also as
a player may type them; every wrong, missing and doubled character and every swap up to 29 places apart in 60 invites;
two million random texts; what is refused when writing; the settings' addresses and secret.
