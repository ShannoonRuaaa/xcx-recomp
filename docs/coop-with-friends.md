# Playing co-op with friends

**Co-op is in alpha.** You and up to three friends share one world: you explore, fight and fly Skells together. Try it, and
when something looks wrong or the game crashes, send us a report: **F1 > Advanced > Make a bug report**. In the story, stay
near each other, so everyone is there when a scene or a fight begins.

This page is about playing on two or more computers. For two players on one PC, see [split screen](split-screen.md).

## What you need

One player creates the room: the host. The others join with an invite. There is no server in between, so the friends' games
have to be able to reach the host's computer. How much setup that takes depends on where everyone is:

| Where your friends are | What the host needs | What a friend needs |
|---|---|---|
| In the same home, on the same network | **Open to other computers** on | the invite |
| Somewhere else, with a private network app (a VPN) | the app, **Open to other computers** on and **Address** set | the app and the invite |
| Somewhere else, with a forwarded port | a port forwarded on the router, **Open to other computers** on and **Address** set | the invite |

**You don't need a VPN at home, and over the internet it's one of two ways.** If you have never set up a router, take the
app: it needs no change to the router and works with nearly every internet provider. If you know your way around your
router, forward a port, and your friends have nothing to install.

Only the host has to be reachable. If it's hard to set up at your place, let a friend host.

## Everyone, once

1. Use the same release of XCX Recomp on every computer, with game version 2.0.0.
2. Playing with mods? Agree on them before you play: the game doesn't compare your mods, and nobody is told when one of you
   lacks one that everyone needs. A mod's page in **F1 > Mods** says whether everyone else needs it on too, at the same
   version. If it says "Not for co-op", turn that mod off first; some need a restart too.
3. Press F1 and, on the **Game** tab, set **Online mode** to **Co-op (alpha)** (friends only) or **Hybrid** (friends and
   simulated players). If the row says "Applies at the title screen", go back to the title first.

## Set up the host

1. Press F1. On the **Game** tab, turn on **Open to other computers**. It is off by default, and only the host needs it.
2. For more than one friend, set **Co-op players** to 3 or 4. The default is 2, you included.
3. Friends in the same home? You're done: go to [Start playing](#start-playing). For friends somewhere else, follow one of
   the next two sections first.

The first time you create or join a room, Windows may ask whether the game may use the network. Choose **Allow**. The
question can be behind the game's window. If a host chooses Cancel, Windows blocks their friends, and [the game doesn't
notice](#a-friend-cant-find-the-squad).

### Over the internet with a private network app

An app such as [Tailscale](https://tailscale.com) or [ZeroTier](https://www.zerotier.com) puts computers in different homes
on one private network. This is not the kind of VPN that hides your address or changes your country: that kind doesn't
connect you to your friends.

1. The host and every friend install the same app.
2. Connect the friends to the host's computer:
   - **Tailscale:** the host [shares their computer](https://tailscale.com/docs/features/sharing) with each friend from
     Tailscale's admin page. A friend who accepts sees that one computer and none of the host's others.
   - **ZeroTier:** the host creates a network and sends its network ID to the friends. They join it, and the host authorizes
     each of them on ZeroTier's page.
3. The host copies their own computer's address from the app: four numbers with dots, in Tailscale starting with `100.`. In
   **F1 > Game > Address**, enter it.
4. Keep the app connected on every computer while you play.

### Over the internet with a forwarded port

1. On the host's router, forward **UDP** port **24872** to the host's computer. The router's manual calls it port forwarding
   or a virtual server. To use another port, change **Port** in F1 > Game and forward that one.
2. Find the router's public address: a "what is my IP" page shows it. Take the one with four numbers and dots (IPv4), and
   have any VPN off while you look.
3. In **F1 > Game > Address**, enter that address. Many providers change it now and then, so check it before you play.

This can't work when the internet provider shares one public address between several homes. You can tell when the public
(WAN) address on the router's own status page is not the one the "what is my IP" page shows. Use an app, or let a friend
host.

## Start playing

When you load a save, the game may ask how to play. Choose **Co-op (Play with Friends)**, or Hybrid if you use it: the squad
screen then opens by itself. Offline would turn co-op off again. Without the question, open **Online** in the game's main
menu and choose Connect to Server.

1. **The host** chooses **Create Private Squad** on the squad screen. The passcode field says "Copied": the invite is on the
   clipboard. If the field shows a number instead, **Open to other computers** was off: leave the squad, turn it on and
   create the squad again.
2. The host pastes the invite into a private message to each friend, and can start playing. Friends can join later.
3. **Each friend** chooses **Play in Private Squad** on their own squad screen and pastes or types the invite. Joining needs
   none of the network settings.

**The invite is private.** Whoever has it can join, and can read the addresses in it. Never post it in public or show it on
a stream.

- **Need the invite again?** While you're in the squad, open **Online > Change Squad** and choose Play in Private Squad:
  that copies it once more.
- **Dropped out?** Join again with the same invite. If the squad is full, wait about 15 seconds: your old place is still
  held. With three or four players, your game may first try to restart the squad. Wait until it says that the squad has
  ended, up to 30 seconds, then join again.
- **Far from the host?** The enemies are where the host is. **Online > Return to Squad Leader** in the main menu takes you
  back.
- **A new squad has a new invite.** Old ones don't work.

## When the host leaves

With two players, the squad ends, and everyone goes on in their own world. With three or four, the game makes the room again
at the friend who is next in line, usually the one who joined first.

That works only if the others can reach that friend's computer too. So a friend who may take over needs, before joining:

- in the same home: nothing but the game allowed in the firewall;
- with an app: their own address from the app in **Address**, and the other friends connected to their computer too. A
  ZeroTier network does that for everyone in it. In Tailscale, this friend shares their computer with the others;
- with a forwarded port: the room's port (or their own **Port**, if they set one) forwarded on their own router, and their
  own public address in **Address**.

They don't have to turn on Open to other computers for this. While you play, the next in line's game gives its address to
the others in the squad, so that their games can join by themselves. From then on, the invite to send is the new host's. If
the others can't get in within 30 seconds, the squad ends: someone creates a new one and sends a new invite.

## If it doesn't work

### A friend can't find the squad

The friend's game says the squad was not found. The host's game can't tell that something blocks it, so check these in
order:

1. The host's squad is still open, and the friend has its newest invite, all of it.
2. **Open to other computers** was on *before* the squad was created. The same goes for **Address** and **Port**: a change
   counts from the next squad on.
3. **Address** holds the host's address, not the friend's, and it's still the right one. If a friend's Tailscale shows
   another address for the host's computer, add that one too, with a comma between them.
4. The firewall on the host's computer lets the game in. On Windows, open **Windows Security > Firewall & network protection
   > Allow an app through firewall**, press **Change settings**, find `xcx.exe` and tick it, with **Private** and
   **Public**. If it isn't in the list, add it with **Allow another app**. With another firewall, or on Linux, allow
   incoming UDP on port 24872.
5. With an app: it is connected on both computers, and the friend was let in.
6. With a forwarded port: it is **UDP**, goes to the right computer, and has the number that **Port** shows.
7. In the same home: both computers are on the same network, not one on a guest Wi-Fi. If the host has a VPN on, turn it off
   and create the squad again, or enter the computer's home address in **Address**.

### Other problems

- **"Port 24872 is in use or blocked."** Close the other copy of the game or whatever else uses the port, or choose another
  **Port**. With a forwarded port, change it on the router too.
- **"The squad is full."** The host sets **Co-op players** higher and creates a new squad.
- **Co-op is gray.** A mod that isn't for co-op is on. Turn it off in F1 > Mods; some need a restart too. If all of Online
  mode is gray, the game isn't version 2.0.0.
- **The invite isn't on the clipboard.** Click the game's window, then open Online > Change Squad and choose Play in Private
  Squad: it is copied again.
- **Two hosts behind one router** can't use the same forwarded port. Give the second computer another **Port**.
