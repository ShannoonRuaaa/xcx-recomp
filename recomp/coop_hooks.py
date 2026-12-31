"""Verified XCX DE 2.0.0 sites of the co-op provider: where the built-in co-op add-on runs the game's own play session
(runtime/coop_game.c, docs/sim-online/provider.md).

The online controller's update (main+0x45fd50) is the step the session belongs to: the adapter runs right after the
call at main+0x45fd80.

A start goes through the game's own functions, and four places in them ask for something only the online service has:
the two inner functions that build a session around the network library's backend (main+0x3bb5f0 as host, main+0x3bbe90
joining), the service's configuration (main+0x4df2a0) and "is the network there" (main+0x3b5fbc). The session's
messages go through the messaging service's three functions on a topic: its allocator (main+0x1017e50), subscribe
(main+0x1017ce0) and publish (main+0xbef940).

Seven more are for the players (runtime/coop_players.c, docs/sim-online/players.md): the step after a player's object was
read (main+0x43ebbc), where another game's player is given its party entry here, and the same step of a Skell's object
(main+0x438580), where another game's player's Skell is given that entry; the
queue of records for the other games (main+0x4568d0), which an online mission's own state does not enter; the action pool's discard (main+0x4579b0),
which hands the batches to the pool's publisher instead, as a mission does; a behaviour task's movement input for an
actor (main+0x1ee8ec), which a companion's copy on a joined game does without; the function that builds a party
member again after a change of gear (main+0x12bae0), which only takes note that this game's player looks different; and
the one that writes a save (main+0xffa4), before which the save's party list gets back the members that are away. And
one for the owner's Active Members screen: "is this party member free" (main+0x1f8254), which the main menu asks of each entry's
character before it lets the player open the screen, and which a character another game drives cannot answer here. And
one for the owner's fast travel (main+0x128bc0), which notes the skip travel id when the map asks for it (the call at
main+0x562bcc), so the other games can make the same travel. And one for lifts: a lift platform's update (main+0x38fdc8), where the
platform follows the other games' platforms of its lift (runtime/coop_lift.c, docs/sim-online/world.md). And six for
the owner's enemies (runtime/coop_enemies.c, docs/sim-online/enemies.md): a placement's update of one spawner
(main+0x382a10), where a joined game at the enemy limit runs a boss's spawner whose owner's copy stands there; a
placement's spawning update (main+0x383e40), which does not run on another game while the session is up, so its waiting
spawns stay queued; an enemy's spawn (main+0x384c60), where a placement's spawn on the owner's game makes a network
enemy; an enemy body's factory (main+0xfcc90) and the placement's set-up of the body it spawned (main+0x384f70), which
note where the bodies that are spawned locally come from; and an enemy object's step after a read (main+0x43b77c), where
another game notes the
owner's enemies to build copies of. And one for bosses (runtime/coop_bosses.c): a spawner's condition method
(main+0x383cd0), which answers "passes" on the owner's game for a spawner it asked for another game, and a spawner's
request (main+0x3835a4), where the owner's own quest takes a boss up that was placed for another game. And the owner's
Active Members press handler (main+0x89d2bc), where an entry another game's player holds is refused as the avatar's is.
And the command that places a party member (main+0x123890), left out for a member that was asked back after another
player left when a change of scene has already built it.
And two for battles: the append to an enemy's list of who fights it
(main+0x52050), where the owner's player joins a fight another game's player takes up (the call at main+0x4cd0c); and an
actor's battle counter (main+0x1f0a30), where a joined game leaves out a record's release of a row that counted on a
character of its player's that was built again, and any release that would take another character of its party below 0
(the call at main+0x441550). And two for the owner's companions' Skells
(step 11f): an actor's local event queue (main+0x1fdbfc), where an event the AI posts there alone for one of them is also
published, and the set-target call of a behaviour request's receiver (main+0x1ef3fc from main+0x441c20), left out on a
joined game for a companion's Skell whose copy already has that target.
Each hook is at the function's entry, answers only for a session of the add-on's, and otherwise leaves the function as
it is.

When a station leaves, the game takes the number of its player for a party entry and removes the character and the
Skell that stand there (main+0x44661c), which is right in a mission only. The two calls that look them up
(main+0x44663c, main+0x446664) get a number without an entry instead. When a session is over, the game
tells a part of the world (the call at main+0x446e78), which is gone once the player is back at the title: the call is
left out then. When the event receiver has looked up an event record's actor (the call at main+0x4413fc), the
records of a received Skell that does not stand yet are kept for it. A battle's end stops the enemies until the Battle
Spoils window is closed: in a session it lets them go once it has asked for the window (after the call at main+0x6984c),
not in its last step (the call at main+0x698a8). The window's own pause (the call at main+0x79c8b4, undone at main+0x79f26c)
is left out. The spoils that came while the window was open are kept before its closing clears the list (the call at
main+0x79f238), and go back into it when a battle's end is about to ask for the window (main+0x40a58c). The game sends a record about
another game's character (a hit, a heal, a reaction, a buff) to the station whose player has the number of that
character's party entry (main+0x45eb50, the call at main+0x820ec); it gets the station that character comes from. The same
lookup for a soul voice's cue (main+0x6a240) is left alone: the cue names a party entry, which is another one there.
Another build gets no hook.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

UPDATE_CALL, UPDATE_TARGET = 0x45fd80, 0x4dd480
LEFT_CALLS = {0x44663c: 0x174eec, 0x446664: 0x1751f8}   # a left station's character and Skell, by party entry
OVER_CALL, OVER_TARGET = 0x446e78, 0x166ec8             # the end of a session, told to a part of the world
DEFEAT_CALL, DEFEAT_TARGET = 0x1a426c, 0x48088          # a death handler's actor, right after the defeat call or its skip
EVENT_CALL, EVENT_TARGET = 0x4413fc, 0x1f57d0           # an event record's actor, looked up by the record's id
SPOILS_HOLD, SPOILS_RELEASE, SPOILS_TARGET = 0x79c8b4, 0x79f26c, 0x41e638   # the spoils window's pause of the enemies
ASKED_CALL, ASKED_TARGET = 0x6984c, 0x203884         # a battle's end, right after it asked for the spoils window
CLEAR_CALL, CLEAR_TARGET = 0x79f238, 0x83ea0         # the window's closing clears the list of spoils
END_CALL, END_TARGET = 0x698a8, 0xf30e0              # and is over: its pause given back
TO_CALL, TO_TARGET = 0x820ec, 0x45eb50   # the station a record about a character goes to
CALLS = {UPDATE_CALL: UPDATE_TARGET, **LEFT_CALLS, OVER_CALL: OVER_TARGET, DEFEAT_CALL: DEFEAT_TARGET,
         EVENT_CALL: EVENT_TARGET, SPOILS_HOLD: SPOILS_TARGET, SPOILS_RELEASE: SPOILS_TARGET,
         ASKED_CALL: ASKED_TARGET, END_CALL: END_TARGET, CLEAR_CALL: CLEAR_TARGET,
         TO_CALL: TO_TARGET}
HOOKS = {
    0x3bb5f0: 'if (rt_coop_start_host(c)) return;',
    0x3bbe90: 'if (rt_coop_start_join(c)) return;',
    0x4df2a0: 'if (rt_coop_start_config(c)) return;',
    0x3b5fbc: 'if (rt_coop_start_connection(c)) return;',
    0x1017e50: 'if (rt_coop_topic_allocator(c)) return;',
    0x1017ce0: 'if (rt_coop_topic_subscribe(c)) return;',
    0xbef940: 'if (rt_coop_topic_publish(c)) return;',
    0x43ebbc: 'if (rt_coop_player_read(c)) return;',
    0x438580: 'rt_coop_skell_read(c);',
    0x4384ac: 'if (rt_coop_skell_set(c, 0x1b5c, 3)) return;',
    0x4384fc: 'if (rt_coop_skell_set(c, 0x1b68, 4)) return;',
    0x4568d0: 'if (rt_coop_record_queue(c)) return;',
    0x4579b0: 'if (rt_coop_record_publish(c)) return;',
    0x1ee8ec: 'if (rt_coop_behaviour_move(c)) return;',
    0x12bae0: 'rt_coop_player_dressed(c);',
    0xffa4: 'rt_coop_save(c);',
    0x1f8254: 'if (rt_coop_member_free(c)) return;',
    0x128bc0: 'rt_coop_map_travel(c);',
    0x38fdc8: 'rt_coop_lift(c);',
    0x382a10: 'rt_coop_enemy_spawners(c);',
    0x383e40: 'if (rt_coop_enemy_placement(c)) return;',
    0x383cd0: 'if (rt_coop_boss_condition(c)) return;',
    0x3835a4: 'rt_coop_boss_requested(c);',
    0x384c60: 'if (rt_coop_enemy_spawn(c)) return;',
    0xfcc90: 'rt_coop_enemy_body(c);',
    0x384f70: 'rt_coop_enemy_placed(c);',
    0x43b77c: 'rt_coop_enemy_read(c);',
    0x89d2bc: 'if (rt_coop_member_pick(c)) return;',
    0x123890: 'if (rt_coop_member_place(c)) return;',
    0x52050: 'if (rt_coop_enemy_engage(c)) return;',
    0x1f0a30: 'rt_coop_enemy_counted(c);',
    0x40a58c: 'rt_coop_spoils_due(c);',
    0x1fdbfc: 'rt_coop_skell_ai_event(c);',
    0x1ef3fc: 'if (rt_coop_skell_copy_target(c)) return;',
}
WORDS = {
    0x45fd50: 0xa9ba7bfd,     # stp x29, x30, [sp, #-0x60]!
    UPDATE_CALL: 0x9401f5c0,  # bl main+0x4dd480
    0x45fd84: 0xf9487a60,     # ldr x0, [x19, #0x10f0]
    0x44663c: 0x97f4ba2c,     # bl main+0x174eec
    0x446664: 0x97f4bae5,     # bl main+0x1751f8
    OVER_CALL: 0x97f48014,    # bl main+0x166ec8
    0x1a424c: 0x373000e8,     # tbnz w8, #6, main+0x1a4268: a copy's death skips the defeat call
    0x1a4264: 0x97fd2d0b,     # bl main+0xef690: the defeat call
    DEFEAT_CALL: 0x97fa8f87,  # bl main+0x48088
    EVENT_CALL: 0x97f6d0f5,   # bl main+0x1f57d0: the actor of an event record, into [x29, #-4]
    0x441408: 0x540045a0,     # b.eq main+0x441cbc: no actor, and the record is dropped
    ASKED_CALL: 0x9406680e,   # bl main+0x203884
    TO_CALL: 0x940f7299,      # bl main+0x45eb50: a hit, heal, reaction or buff for another game's character
    END_CALL: 0x9402260e,     # bl main+0xf30e0 (groups 0x38000, 0)
    0x40a58c: 0xa9bf7bfd,     # stp x29, x30, [sp, #-0x10]!
    CLEAR_CALL: 0x97e3931a,   # bl main+0x83ea0 (the list of spoils, 0: all of it)
    SPOILS_HOLD: 0x97f20761,  # bl main+0x41e638 (groups 0x30000, 1)
    SPOILS_RELEASE: 0x97f1fcf3,   # bl main+0x41e638 (groups 0x30000, 0)
    0x3bb5f0: 0xd10343ff,     # sub sp, sp, #0xd0
    0x3bbe90: 0xd10343ff,     # sub sp, sp, #0xd0
    0x4df2a0: 0xa9bf7bfd,     # stp x29, x30, [sp, #-0x10]!
    0x3b5fbc: 0xf9404000,     # ldr x0, [x0, #0x80]
    0x1017e50: 0xf9400008,    # ldr x8, [x0]
    0x1017ce0: 0xd10143ff,    # sub sp, sp, #0x50
    0xbef940: 0xd10403ff,     # sub sp, sp, #0x100
    0x43ebbc: 0xd100c3ff,     # sub sp, sp, #0x30
    0x438580: 0xd100c3ff,     # sub sp, sp, #0x30
    0x4384ac: 0x52836b08,     # mov w8, #0x1b58
    0x4384fc: 0x52836b08,     # mov w8, #0x1b58
    0x4568d0: 0xa9bc7bfd,     # stp x29, x30, [sp, #-0x40]!
    0x4579b0: 0xa9bd7bfd,     # stp x29, x30, [sp, #-0x30]!
    0x1ee8ec: 0xd10183ff,     # sub sp, sp, #0x60
    0x12bae0: 0xd10303ff,     # sub sp, sp, #0xc0
    0xffa4: 0xd10583ff,       # sub sp, sp, #0x160
    0x1f8254: 0xa9bf7bfd,     # stp x29, x30, [sp, #-0x10]!
    0x128bc0: 0xd10283ff,     # sub sp, sp, #0xa0
    0x562bcc: 0x97ef17fd,     # bl main+0x128bc0: the map's fast travel, which returns to main+0x562bd0
    0x38fdc8: 0xfc1e0fe8,     # str d8, [sp, #-0x20]!
    0x382a10: 0x79455008,     # ldrh w8, [x0, #0x2a8]
    0x382a6c: 0xf0011ae8,     # adrp x8 and add x8, #0xdb0: the limit word main+0x26e1db0
    0x382a70: 0x9136c108,     # (the add)
    0x383e40: 0xd10543ff,     # sub sp, sp, #0x150
    0x383cd0: 0xa9be7bfd,     # stp x29, x30, [sp, #-0x20]!
    0x3835a4: 0x394ab008,     # ldrb w8, [x0, #0x2ac]
    0x384c60: 0xd10283ff,     # sub sp, sp, #0xa0
    0xfcc90: 0xa9ba7bfd,      # stp x29, x30, [sp, #-0x60]!
    0x384f70: 0xb40014a0,     # cbz x0, ...
    0x43b77c: 0x3944a008,     # ldrb w8, [x0, #0x128]
    0x89d2bc: 0xa9bd7bfd,     # stp x29, x30, [sp, #-0x30]!
    0x123890: 0xd10143ff,     # sub sp, sp, #0x50
    0x52050: 0xf9405808,      # ldr x8, [x0, #0xb0]
    0x4cd0c: 0x940014d1,      # bl main+0x52050: an enemy's AI takes up a fight, and returns to main+0x4cd10
    0x1f0a30: 0xd10183ff,     # sub sp, sp, #0x60
    0x441550: 0x97f6bd38,     # bl main+0x1f0a30: a record's change of a battle counter, which returns to main+0x441554
    0x1fdbfc: 0xd10103ff,     # sub sp, sp, #0x40
    0x4805c: 0x9406d6e8,      # bl main+0x1fdbfc: the behaviour task's flight phase 0x29
    0x482fc: 0x9406d640,      # bl main+0x1fdbfc: the same
    0x3c7c40: 0x97f8d7ef,     # bl main+0x1fdbfc: the behaviour script's attack 2 or Art start 0x2c
    0x3c78a0: 0x97f8d8d7,     # bl main+0x1fdbfc: its Art start 0x2c
    0x3c7ca4: 0x97f8d7d6,     # bl main+0x1fdbfc: its stop 1
    0x1ef3fc: 0xd10103ff,     # sub sp, sp, #0x40
    0x441c20: 0x97f6b5f7,     # bl main+0x1ef3fc: a behaviour request's set-target call, which returns to main+0x441c24
}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Co-op session: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Co-op session: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def call(mod, address, target):
    """C for the BL at address (to target), or None to emit the plain call."""
    site = address - mod.base
    if site not in CALLS:
        return None
    assert target == mod.base + CALLS[site]
    if site in LEFT_CALLS:
        return f'rt_coop_start_left(c); f_{target:x}(c);'
    if site == OVER_CALL:
        return f'if (!rt_coop_start_over(c)) f_{target:x}(c);'
    if site == DEFEAT_CALL:
        return f'f_{target:x}(c); rt_coop_enemy_defeated(c);'
    if site == TO_CALL:
        return f'f_{target:x}(c); rt_coop_record_station(c);'
    if site == EVENT_CALL:
        return f'f_{target:x}(c); rt_coop_skell_event(c);'
    if site == ASKED_CALL:
        return f'f_{target:x}(c); rt_coop_spoils_asked(c);'
    if site == CLEAR_CALL:
        return f'rt_coop_spoils_closing(c); f_{target:x}(c);'
    if site == END_CALL:
        return f'if (!rt_coop_battle_over(c)) f_{target:x}(c);'
    if site in (SPOILS_HOLD, SPOILS_RELEASE):
        return f'if (!rt_coop_spoils_hold(c)) f_{target:x}(c);'
    return f'f_{target:x}(c); rt_coop_controller_update(c, c->x[19]);'   # x19: the controller, kept by the callee


def validate_patches(table):
    """A patch at a hooked function's first instruction, or on the hooked call, would replace what the hook counts on."""
    for off in table.sites.get('main', {}):
        if off in HOOKS or off in CALLS:
            raise ValueError(f'Co-op session: patch at the hooked site main+{off:#x}')
