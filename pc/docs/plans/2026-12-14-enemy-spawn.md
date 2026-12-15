# Training spawns: any bestiary enemy in any room (design note, 2026-12-14)

Groundwork for a training room (reached from the Workshops, enemies picked from the bestiary, passive or aggressive).
This note covers the spawn only; there is no training-room UI yet.

## What the disc says (checked against the files)

- A bestiary entry (MENU9's `SMALL/MON.BIN`, 78 entries of 44 bytes) starts with `zudId`, an index into MENU9's ZUD list
  (`_zudAssets`, 592C.c; `vs_menu9_zudAsset` reads it). Then the kill-flag range that unlocks the entry and the name.
- A ZUD `MAP/ZxxxUyy.ZUD` is zone `ZONExxx.ZND`'s ZUD `yy`. The ZND's enemy part (header +0x08) is a count N, N CD
  files and N records of 0x464 bytes (`vs_battle_charInitData`). In every ZND on the disc (455 ZUDs), CD file `yy` is
  the sector of `ZxxxUyy.ZUD`, record `yy` has `mpdIdentifer == yy`, and no ZUD is listed by two zones. So the record
  of a ZUD is simply record `yy` of zone `xxx`.
- All 78 bestiary entries resolve this way, and every one has at least one room spawn in its own zone (MPD enemy
  sections, 0x28 bytes each, `id == yy`), which gives the spawn settings the AI reads (flags30 / spawnAiSettings, the
  facing rule, the combat pose).
- A ZUD's parts are the body SHP, the weapon and shield WEP, an empty "common" SEQ and the battle SEQ. Animations by
  weapon category are read later from `OBJ/*_BT*.SEQ` by the absolute sectors the SHP names, so they do not depend on
  the zone either.

The table (`pc/src/enemy_spawn.c`) is built from the disc on first use: nothing of the disc is in the repository.

## The spawn

`vs_actors_spawnRoomEnemy.zig` now takes the ZUD file and the record as parameters inside (`allocate`, `queueModels`,
`install`); the room's spawner passes the zone's ZUD cache and records as before. Two exports use the same steps with
the host's copies: `pc_enemy_spawn_queue` (the actor block and its models queued) and `pc_enemy_spawn_install` (the
actor installed, its AI made). `enemy_spawn.c` loads the ZUD and keeps the record in host memory (the zone's one-ZUD
cache is never touched), runs the object-data queue from the free field (`battle_exec.zig` calls `pc_enemy_spawn_poll`
beside the RPC action driver) and frees the ZUD once the queue is empty (the loaders copy what they keep).

A training spawn's `roomSpawnIndex` is `0x60 + slot` (`0x70 + slot` when passive), so the mark lives in game memory:
`enemy_defeated.zig` counts no kill, sets no kill flag and drops nothing for it, `vs_actors_rememberEnemy.zig` never
remembers it, and `killCounted` is preset so its killing blow counts no weapon kill. (0x80, the game's "not a room
spawn", is no use: it also turns off damage numbers and the defeat.)

The room's load enables every actor's model after its spawns (`vs_field_finishRoomLoad`: `vs_actors_enableAllActorModels`).
A spawn made later needs the same (`vs_actors_enableActorModel`), or it is drawn but neither animates nor leaves its
first command: it decides forever and never moves, and an attack it starts waits forever on its animation.

The facing rule of the home spawn chooses the spawner's flags as the room's spawner does (0/3 -> 6, 1 -> 0, 2 -> 1);
flags 1, the rule of most spawns on the disc (666 of 694), loads the ZUD's battle SEQ.

Passive: the actor's `commandState` held at 0x40, the game's own "held after a cutscene" state, which the AI's frame
skips; each free-field frame the poll puts it back from whatever the AI or a hit's settling left (only 0x20, down, and
0x10 stay).

RPC: `spawn_enemy {entry, cell: [x, z] | position: [x, z], facing, passive, slot}`, `{action: "status"}`,
`{action: "table"}`.

## Proof (enemy_spawn_smoke)

In the Wine Cellar (zone 9 room 18, its enemies benched by `room_goto enemies:false`) a Goblin (zone 50), a Bat
(zone 28, a flier), a Minotaur (zone 12), a Ghost (zone 13) and a Wraith (zone 53, the last two two-part bodies) each
spawn with their model, weapon and shield, the record's limbs and kind exactly and the other stats within the game's
own -10..10 spawn variation (`vs_actors_applyActorInitialStats`). The aggressive ones attack Ashley with their own
sounds heard; the passive ones stand for 10 seconds. Close and passive, each is the only entry of Circle's target screen
and dies to Ashley's attack with no kill count, kill flag, weapon kill, streak score or loot changed.

The test card's bestiary has only the Silver Wolf, the Bat and the Minotaur unlocked; the spawn does not ask it.

## Compared with the same enemy at home

Each spawn was set beside the same enemy in a room of its own zone (`room_goto` with its enemies, the enemy held 250
units in front of Ashley): the Goblin (50/1), the Bat (9/0, a Bat of the Wine Cellar's own zone), the Ghost (13/4) and
the Wraith (53/6) look the same, with the same palettes. Two things that looked like faults are the game's own:

- An enemy turns red and see-through for about a second as it engages, before its first attack: its `fadeRed` ramps
  0 -> 15 -> 0. A native enemy does the same (the Wine Cellar's zombie: 4 -> 14 -> 10 -> 0 before its attack). A room's
  own enemies are seldom seen doing it because they engage from farther off.
- The Ghost's body cycles white, cyan-striped and grey-striped (its palette animation), at home as spawned.

The Minotaur has no home to compare with on the test card: its only room (12/0) spawns it as a boss the card has
beaten.

The two-part bodies' actions carry 16 in `commandTarget` at home too: it is not their target. The Ghost's first spell
does nothing to Ashley and its second takes about 50 HP; the Wraith's first lowers his STR, INT and AGL by 10 and its
second fails (exec mode 12), at home and spawned alike. The spawn takes the second body as the room spawner does (its
companion record, slot + 4).

## Sounds

An actor's sounds are the sound ids of its own model's AKAO block (`vs_audio_playActorModelSound`), played on the
samples loaded at the time; RPC `sfx` now lists them (`actors`: slot, id, heard). The Wine Cellar and every home room
tried (13/4, 50/1, 53/6, 9/0, 12/0) load the same sample banks (WAVE0000, WAVE0005 and WAVE0200 in the effect slot), and
each spawn plays the ids it plays at home, all heard: Goblin 1, 4, 13; Bat 1, 4; Ghost 1; Wraith 1 (Minotaur 4). No
home sound set is needed for these; a zone with its own effect bank would need one.

## Benched enemies

`room_goto enemies:false` benches the room's enemies (detached, hidden), and now also marks them untargetable
(allegiance 0x8000, the game's own mark for a defeated actor): before, Circle's target screen still listed them.

## Open

- Script-driven bosses: their room scripts (phases, arena events) do not come with the record; they spawn and fight as
  plain enemies.
- Heap and VRAM: each spawn takes an actor block on the game heap and its textures in VRAM like a room spawn; a room's
  own enemies plus several large spawns can run out. The training room should bench the room's enemies.
