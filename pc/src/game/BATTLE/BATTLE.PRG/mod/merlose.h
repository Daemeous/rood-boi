/* The resident part of Callo's menus, other per-frame work and the HUD. Included at the end of
 * callo.c. The menu code itself is in the menu module (menu.c, see callo.h); the redirected
 * MENU3/MENU0 calls land here and call into it. */

u_char _menuMode; /* callo.h */
extern u_char vs_battle_hudHidden; /* the game hides Ashley's HUD: cutscenes, menus */
u_char _respawnPending; /* respawn her once the menu has closed (see below) */

vs_battle_actor* _calloActor(void)
{
    vs_battle_actor* actor;
    int i;

    if (_calloSlot == 0) {
        return NULL;
    }
    actor = vs_battle_actors[_calloSlot];
    if ((actor == NULL) || (psx_get(actor->stats) == NULL)) {
        return NULL;
    }
    for (i = 0; i < 8; ++i) {
        if (psx_get(actor->stats)->name[i] != _calloInitData.name[i]) {
            return NULL;
        }
    }
    return actor;
}

/* Gear grows in battle (classes, affinities, DP/PP) on her in-battle copy of it; Ashley's is
 * copied back to the inventory when the menu opens (vs_mainMenu_initInventory). Do the same
 * for her, but only where the inventory slot still holds that item per her loadout: her items
 * can be dropped or disassembled while she wears them, and the slot reused. */
/* A workshop repair changes the inventory copy's DP/PP while she wears the item. What this
 * function last wrote there is remembered: if the inventory value has changed since, it was
 * changed outside (a repair), so she takes it before the copy below would put her worn value
 * back over it. Otherwise her values win (wear and PP use in battle). */
enum { SAVED_BLADE_DP, SAVED_BLADE_PP, SAVED_SHIELD_DP, SAVED_SHIELD_PP, SAVED_ARMOR_DP };
static u_short _savedDurability[SAVED_ARMOR_DP + 6] = { 0 }; /* initialised: .data, aligned (see callo.c) */
static u_char _savedValid[SAVED_ARMOR_DP + 6];

static void _pullRepair(int which, u_short* live, u_short* liveTotal, u_short* inventory)
{
    if (_savedValid[which] && (*inventory != _savedDurability[which])) {
        *live = *inventory;
        if (liveTotal != NULL) {
            *liveTotal = *inventory;
        }
    }
}

/* After the copy: what the inventory now holds */
static void _noteSaved(int which, u_short value)
{
    _savedDurability[which] = value;
    _savedValid[which] = 1;
}

void _saveCalloGear(vs_battle_actor* callo)
{
    u_char* loadout = LOADOUT;
    vs_battle_actor2* stats = psx_get(callo->stats);
    vs_main_inventoryWeapon* weapon;
    int slot;
    int i;

    if (loadout[loadoutVersion] != LOADOUT_VERSION) {
        return;
    }
    slot = stats->weapon.index;
    if ((slot != 0) && (slot <= VS_INVENTORY_WEAPONS) && (loadout[loadoutWeapon] == slot)
        && (stats->weapon.blade.id == loadout[loadoutWeapon + 1])) {
        weapon = &vs_main_inventory.weapons[slot - 1];
        if ((weapon->blade != 0)
            && (vs_main_inventory.blades[weapon->blade - 1].id == stats->weapon.blade.id)) {
            _pullRepair(SAVED_BLADE_DP, &stats->weapon.blade.currentDp, &stats->weapon.currentDp,
                &vs_main_inventory.blades[weapon->blade - 1].currentDp);
            _pullRepair(SAVED_BLADE_PP, &stats->weapon.blade.currentPp, &stats->weapon.currentPp,
                &vs_main_inventory.blades[weapon->blade - 1].currentPp);
            vs_battle_copyUiWeaponStats(weapon, &stats->weapon);
            _noteSaved(SAVED_BLADE_DP, vs_main_inventory.blades[weapon->blade - 1].currentDp);
            _noteSaved(SAVED_BLADE_PP, vs_main_inventory.blades[weapon->blade - 1].currentPp);
        }
    }
    slot = stats->shield.index;
    if ((slot != 0) && (slot <= VS_INVENTORY_SHIELDS) && (loadout[loadoutShield] == slot)
        && (vs_main_inventory.shields[slot - 1].base.id == stats->shield.base.id)) {
        _pullRepair(SAVED_SHIELD_DP, &stats->shield.base.currentDp, &stats->shield.currentDp,
            &vs_main_inventory.shields[slot - 1].base.currentDp);
        _pullRepair(SAVED_SHIELD_PP, &stats->shield.base.currentPp, &stats->shield.currentPp,
            &vs_main_inventory.shields[slot - 1].base.currentPp);
        vs_battle_copyUiShieldStats(&vs_main_inventory.shields[slot - 1], &stats->shield);
        _noteSaved(SAVED_SHIELD_DP, vs_main_inventory.shields[slot - 1].base.currentDp);
        _noteSaved(SAVED_SHIELD_PP, vs_main_inventory.shields[slot - 1].base.currentPp);
    }
    for (i = 0; i < 6; ++i) {
        slot = stats->limbs[i].armor.index;
        if ((slot != 0) && (slot <= VS_INVENTORY_ARMOR) && (loadout[loadoutArmor + i * 2] == slot)
            && (vs_main_inventory.armor[slot - 1].id == stats->limbs[i].armor.armor.id)) {
            _pullRepair(SAVED_ARMOR_DP + i, &stats->limbs[i].armor.armor.currentDp,
                &stats->limbs[i].armor.currentDp, &vs_main_inventory.armor[slot - 1].currentDp);
            vs_battle_copyUiArmorStats(&vs_main_inventory.armor[slot - 1], &stats->limbs[i].armor);
            _noteSaved(SAVED_ARMOR_DP + i, vs_main_inventory.armor[slot - 1].currentDp);
        }
    }
    slot = stats->accessory.index;
    if ((slot != 0) && (slot <= VS_INVENTORY_ARMOR) && (loadout[loadoutAccessory] == slot)
        && (vs_main_inventory.armor[slot - 1].id == stats->accessory.accessory.id)) {
        vs_battle_copyUiAccessoryStats(&vs_main_inventory.armor[slot - 1], &stats->accessory);
    }
}

/* --- Menu module --------------------------------------------------------------------------------
 * Loaded on demand into the gap above the menu overlays (callo.h). */
int vs_main_diskLoadFile(int sector, int bytes, void* buf);
void FlushCache(void);

static int _menuModuleLoaded(void)
{
#ifdef ROOD_PC
    return 1; /* linked in (callo.h) */
#else
    u_int* module = MENU_MODULE;
    u_int sum = 0;
    int i;

    if ((module[0] != MENU_MODULE_MAGIC) || (module[1] > MENU_MODULE_LOAD_SIZE)) {
        return 0;
    }
    for (i = 8; i < module[1] / 4; ++i) {
        sum += module[i];
    }
    return sum == module[7];
#endif
}

/* Synchronous; refused if the drive is busy (then it's tried again next time) */
static int _loadMenuModule(void)
{
    if (_menuModuleLoaded()) {
        return 1;
    }
#ifndef ROOD_PC
    if (!vs_main_diskLoadFile(MENU_MODULE_LBA, MENU_MODULE_LOAD_SIZE, MENU_MODULE)) {
        return 0;
    }
    FlushCache();
#endif
    return _menuModuleLoaded();
}

/* --- MENU3.PRG call sites ---------------------------------------------------------------------
 * Hooks around MENU3's calls (decomp edition: src/BATTLE/BATTLE.PRG/mod/hooks.h call sites; patch
 * edition: tools/mod/build_mod.py menu3 redirects the calls to the wrappers at the end). */

/* vs_menu_frameworkMenuMemory.unk3A.currentItemCategory (5BF94.h clashes with callo.c's declarations) */
#ifdef ROOD_PC
/* (through menu_memory.c, which declares it as 5BF94.h does: the PC build moves it only when every unit agrees) */
u_char* vs_mod_frameworkMenuMemory(void);
#define CURRENT_ITEM_CATEGORY (vs_mod_frameworkMenuMemory()[0x3A])
#else
extern u_char vs_menu_frameworkMenuMemory[];
#define CURRENT_ITEM_CATEGORY vs_menu_frameworkMenuMemory[0x3A]
#endif

static int _inOptions(void)
{
    return ((CURRENT_ITEM_CATEGORY - 1) & 7) == 7;
}

/* _itemNavigation's ITEMS > OPTIONS rows, before vs_mainmenu_setMenuRows: add MERLOSE after
 * EQUIP and SETUP (greyed out, so it can't be chosen, when she isn't in the room or is down: a
 * defeated actor keeps its slot while its model fades, and EQUIP's preview of it froze the game).
 * Returns the new row count. */
int vs_mod_optionsRows(int rowCount, char** strings, int* rowTypes)
{
    vs_battle_actor* callo;

    if (_inOptions() && (rowCount == 2)) {
        _loadMenuModule(); /* ready for EQUIP / MERLOSE */
        strings[4] = _merloseRow;
        callo = _calloActor();
        if ((callo != NULL) && (psx_get(callo->stats)->currentHP != 0)) {
            strings[5] = _merloseRowDesc;
            rowTypes[2] = rowTypes[0];
        } else {
            strings[5] = _merloseRowAbsent;
            rowTypes[2] = 1;
        }
        rowCount = 3;
    }
    return rowCount;
}

/* vs_menu3_exec's `row = _itemNavigation(0)`: MERLOSE opens EQUIP for Callo */
int vs_mod_itemNavigationDone(int row)
{
    vs_battle_actor* callo;

    if (_inOptions()) {
        if (row == 1) {
            if (_loadMenuModule()) {
                ((void (*)(vs_battle_actor*))MENU_ENTRY(menuEquipEnter))(NULL);
            }
        } else if (row == 3) {
            callo = _calloActor();
            if ((callo == NULL) || !_loadMenuModule()) {
                return 0;
            }
            ((void (*)(vs_battle_actor*))MENU_ENTRY(menuEquipEnter))(callo);
            row = 1;
        }
    }
    return row;
}

/* vs_menu3_exec's `row = _equipMenu(0)`: non-zero means EQUIP was left */
int vs_mod_equipMenuDone(int row)
{
    if ((row != 0) && (_menuMode != 0) && _menuModuleLoaded()) {
        ((void (*)(void))MENU_ENTRY(menuEquipLeave))();
    }
    return row;
}

/* The weapon and shield screens' model loads in MERLOSE (_menuMode 2), each frame until they
 * return 0: her equip sequence (menu module) */
int vs_mod_loadCalloObjectData(int category, int wepId, int material)
{
    vs_battle_actor* callo = _calloActor();

    if ((callo == NULL) || !MENU_MODULE_PRESENT()) {
        return 0;
    }
    return ((int (*)(vs_battle_actor*, int, int, int))MENU_ENTRY(menuEquipCallo))(
        callo, category, wepId, material);
}

#ifndef VS_CALLO
#define MENU3_ITEM_NAVIGATION 0x801053EC  /* _itemNavigation */
#define MENU3_EQUIP_MENU 0x80108088       /* _equipMenu */
#define MENU3_LOAD_OBJECT_DATA 0x801090C4 /* _loadObjectData */
#define MAINMENU_SET_MENU_ROWS 0x801005E0 /* vs_mainmenu_setMenuRows */

void vs_mod_setMenuRows(int rowCount, int rowInfo, char** strings, int* rowTypes)
{
    ((void (*)(int, int, char**, int*))MAINMENU_SET_MENU_ROWS)(
        vs_mod_optionsRows(rowCount, strings, rowTypes), rowInfo, strings, rowTypes);
}

int vs_mod_itemNavigation(int initialize)
{
    return vs_mod_itemNavigationDone(((int (*)(int))MENU3_ITEM_NAVIGATION)(initialize));
}

int vs_mod_equipMenu(int initialize)
{
    return vs_mod_equipMenuDone(((int (*)(int))MENU3_EQUIP_MENU)(initialize));
}

int vs_mod_loadObjectData(int category, int wepId, int material)
{
    if (_menuMode != 2) {
        return ((int (*)(int, int, int))MENU3_LOAD_OBJECT_DATA)(category, wepId, material);
    }
    return vs_mod_loadCalloObjectData(category, wepId, material);
}
#endif

/* --- Respawn after MERLOSE ----------------------------------------------------------------------
 * Changing her gear in place loads the new models but doesn't attach them or switch her weapon
 * type's animations; spawning does all of that. So once the menu has closed she is respawned
 * next to Ashley (also a way to free her if she gets stuck), keeping her HP and MP.
 * vs_mod_frame replaces vs_battle_exec's per-frame call to vs_battle_updateRoomActorVitals (upkeep, normal
 * gameplay only), which just calls vs_battle_updateActorVitals. */

int vs_battle_updateActorVitals(void);
void vs_actors_removeActorAtSlot(int); /* _removeActorAtIndex(index, 0) */
void vs_actors_enableActorModel(int); /* clear an actor's skip flag (shown and updated) */

/* --- Cutscenes -----------------------------------------------------------------------------------
 * Cutscene scripts switch cutscene mode on and off with script op 88 (func_800B92D0 ->
 * func_8007BD8C(on)): Ashley's HUD hides and the player loses control. Callo leaves for the
 * scene (removed, so its characters can have her slot and palette rows) and comes back next
 * to Ashley once his HUD is back (vs_mod_hud), with the HP and MP she had. */
u_char _awayForScene;
static u_char _returnPending;
static int _sceneHP = 0; /* initialised: see _calloSlot in callo.c */
static int _sceneMP = 0;

void vs_mod_cutscene(int on)
{
    vs_battle_actor* callo = _calloActor();

    if (!on || (callo == NULL) || (psx_get(callo->stats)->currentHP == 0)) {
        return;
    }
    _sceneHP = psx_get(callo->stats)->currentHP;
    _sceneMP = psx_get(callo->stats)->currentMP;
    _saveCalloGear(callo);
    vs_actors_removeActorAtSlot(_calloSlot);
    _awayForScene = 1;
}

/* Spawns start skipped (hidden, not updated); a room load un-skips everyone once loaded
 * (vs_actors_enableAllActorModels). After a respawn mid-room, un-skip her once her model has loaded. */
static u_char _unskipPending;

static void _respawnCallo(void)
{
    vs_battle_actor* callo = _calloActor();
    vs_battle_actor2* stats;
    int hp;
    int mp;

    if (callo == NULL) {
        return;
    }
    hp = psx_get(callo->stats)->currentHP;
    mp = psx_get(callo->stats)->currentMP;
    if (hp == 0) {
        return; /* defeated: leave her be */
    }
    _saveCalloGear(callo);
    vs_actors_removeActorAtSlot(_calloSlot);
    vs_mod_spawnCallo();
    callo = _calloActor();
    if (callo != NULL) {
        _unskipPending = 1;
        stats = psx_get(callo->stats);
        stats->currentHP = (hp < stats->maxHP) ? hp : stats->maxHP;
        stats->currentMP = (mp < stats->maxMP) ? mp : stats->maxMP;
    }
}

#ifndef VS_CALLO
/* Patch edition: script op 88's call, redirected here by tools/mod/build_mod.py battle */
int func_8007BD8C(int);

int vs_mod_cutsceneMode(int on)
{
    int result = func_8007BD8C(on);

    vs_mod_cutscene(on);
    return result;
}
#endif

static void _returnFromScene(void)
{
    vs_battle_actor* callo;
    vs_battle_actor2* stats;

    if (_calloActor() != NULL) {
        return;
    }
    vs_mod_spawnCallo();
    callo = _calloActor();
    if (callo != NULL) {
        _unskipPending = 1;
        stats = psx_get(callo->stats);
        stats->currentHP = (_sceneHP < stats->maxHP) ? _sceneHP : stats->maxHP;
        stats->currentMP = (_sceneMP < stats->maxMP) ? _sceneMP : stats->maxMP;
    }
}

/* Enemies that appear mid-room (summoned, script spawns) get their attitude table after she
 * spawned: repeat _makeEnemiesHostile every so often so they treat her like Ashley too. */
#define HOSTILITY_INTERVAL 15 /* frames */

static u_char _hostilityTimer;

/* Leash: if she has been far from Ashley for a while (left behind by a cutscene, stuck on
 * scenery), respawn her beside him. Distance in tiles, the larger of the x and z gaps; or in
 * height: room scripts address characters by slot, and one that moves its slot out of the way
 * (the Minotaur's sealed door puts slot 7 high above the room) leaves her floating out of view,
 * on her tile but not in the way of anyone. */
#define LEASH_TILES 10
#define LEASH_HEIGHT 1536 /* model units (y); she was 2616 above Ashley there */
#define LEASH_FRAMES 90 /* about 3 seconds */

static u_char _leashFrames;

static int _farFromAshley(void)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    D_800F4538_t* callo = vs_actors_actorRecords[_calloSlot];
    int dx;
    int dz;
    int dy;

    if ((ashley == NULL) || (callo == NULL) || callo->instance.skip) {
        return 0;
    }
    dx = ashley->instance.currentTileX - callo->instance.currentTileX;
    dz = ashley->instance.currentTileZ - callo->instance.currentTileZ;
    dy = ashley->instance.position.vy - callo->instance.position.vy;
    if (dx < 0) {
        dx = -dx;
    }
    if (dz < 0) {
        dz = -dz;
    }
    if (dy < 0) {
        dy = -dy;
    }
    return (dx > LEASH_TILES) || (dz > LEASH_TILES) || (dy > LEASH_HEIGHT);
}

/* Stuck: a tile can count as floor and still be mostly wall (zone 48 room 3, beside the north door:
 * she was placed against the wall and ran on the spot, two tiles from Ashley, so the leash never
 * pulled). Counted are the frames she is told to walk or run without leaving a small box; an action
 * or leaving the box starts over, and so does Ashley next to her (then she has nowhere to go). */
#define STUCK_BOX 48 /* model units either way; a tile is 128 */
#define STUCK_FRAMES 60
#define MOVE_COMMANDS 0x12600 /* as vs_battle_aiUpdatePerceivingActor's movement history */
#define COMMAND_ACTION 15

static u_char _stuckFrames;
static int _stuckX = 0;
static int _stuckZ = 0;

static int _stuck(vs_battle_actor* callo)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    D_800F4538_t* record = vs_actors_actorRecords[_calloSlot];
    int x;
    int z;
    int dx;
    int dz;

    if ((ashley == NULL) || (record == NULL) || record->instance.skip) {
        _stuckFrames = 0;
        return 0;
    }
    x = record->instance.position.vx;
    z = record->instance.position.vz;
    dx = ashley->instance.currentTileX - record->instance.currentTileX;
    dz = ashley->instance.currentTileZ - record->instance.currentTileZ;
    if ((x - _stuckX > STUCK_BOX) || (_stuckX - x > STUCK_BOX) || (z - _stuckZ > STUCK_BOX)
        || (_stuckZ - z > STUCK_BOX) || (callo->commandOpcode == COMMAND_ACTION)
        || ((dx >= -1) && (dx <= 1) && (dz >= -1) && (dz <= 1))) {
        _stuckX = x;
        _stuckZ = z;
        _stuckFrames = 0;
        return 0;
    }
    if ((callo->commandOpcode < 32) && ((MOVE_COMMANDS >> callo->commandOpcode) & 1)) {
        ++_stuckFrames;
    }
    if (_stuckFrames < STUCK_FRAMES) {
        return 0;
    }
    _stuckFrames = 0;
    _stuckTile = record->instance.currentTileX | (record->instance.currentTileZ << 8);
    return 1;
}

/* Left on another level, where she finds no way to Ashley (a last resort). Counted are the frames Ashley stands on floor well above or below her
 * while her own height stays the same; an attack or action of hers starts over (a bow reaches down),
 * and so does a stair or slope that she is on her way along. */
#define LEVEL_HEIGHT 256 /* model units (y); that ledge is 384 */
#define LEVEL_SAME 32
#define LEVEL_FRAMES 240 /* 8 seconds: she normally jumps down or up by herself (vs_mod_aiCells) */
#define COMMAND_ATTACK 24

static u_char _levelFrames;
static int _levelY = 0;

static int _leftOnLevel(vs_battle_actor* callo)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    D_800F4538_t* record = vs_actors_actorRecords[_calloSlot];
    int y;
    int dy;

    if ((ashley == NULL) || (record == NULL) || record->instance.skip) {
        _levelFrames = 0;
        return 0;
    }
    y = record->instance.position.vy;
    dy = ashley->instance.position.vy - y;
    if (((dy <= LEVEL_HEIGHT) && (dy >= -LEVEL_HEIGHT)) || (y - _levelY > LEVEL_SAME)
        || (_levelY - y > LEVEL_SAME) || (callo->commandOpcode == COMMAND_ACTION)
        || (callo->commandOpcode == COMMAND_ATTACK)) {
        _levelY = y;
        _levelFrames = 0;
        return 0;
    }
    if (_levelFrames < LEVEL_FRAMES) {
        ++_levelFrames;
        return 0;
    }
    if (!_roomBesideAshley()) {
        return 0; /* he is in the air, on a crate or in a tight spot: as soon as he isn't */
    }
    _levelFrames = 0;
    return 1;
}

/* Her gear's growth is copied to the inventory every so often: a room change removes her
 * without notice. */
#define GEAR_SAVE_INTERVAL 60 /* frames */

static u_char _gearSaveTimer;

/* --- Walking through her ------------------------------------------------------------------------
 * Characters block each other (vs_field_canActorSeparateFromOverlaps: a step towards an overlapping character is refused),
 * so she could wall Ashley in: a doorway, a narrow ledge. When he keeps walking into her without
 * getting anywhere, she stops blocking him: the game skips characters whose model has bit 24 of
 * +0x5AC set, so with it he walks through her. She is solid again once he is two tiles away. */
#include <libetc.h>

#define PUSH_FRAMES 30   /* walking into her without moving, about a second */
#define PASS_FRAMES 120  /* passable for at most about four seconds */
#define PUSH_PAD (PADLup | PADLdown | PADLleft | PADLright)
/* unk5AC_24 (PS1 word +0x5AC, bit 24): others' movement ignores this character */

static u_char _pushFrames;
static u_char _passFrames; /* frames she has been passable, 0 when solid */
static int _pushFrom = -1; /* Ashley's tile when he started walking into her */

static void _setPassable(int on)
{
    D_800F4538_t* callo = vs_actors_actorRecords[_calloSlot];

    if (callo != NULL) {
        if (on) {
            callo->inactive = 1;
        } else {
            callo->inactive = 0;
        }
    }
    _passFrames = on;
}

static void _push(void)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    D_800F4538_t* callo = vs_actors_actorRecords[_calloSlot];
    int aheadX, aheadZ;
    int ashleyX, ashleyZ;
    int dx, dz;

    if ((ashley == NULL) || (callo == NULL)) {
        return;
    }
    ashleyX = ashley->instance.currentTileX;
    ashleyZ = ashley->instance.currentTileZ;
    dx = callo->instance.currentTileX - ashleyX;
    dz = callo->instance.currentTileZ - ashleyZ;
    if (_passFrames) {
        if ((++_passFrames >= PASS_FRAMES) || (dx < -1) || (dx > 1) || (dz < -1) || (dz > 1)) {
            _setPassable(0);
        }
        return;
    }
    if (callo->instance.skip || !(vs_main_buttonsState & PUSH_PAD)) {
        _pushFrames = 0;
        _pushFrom = -1;
        return;
    }
    if ((ashleyX | (ashleyZ << 8)) != _pushFrom) {
        _pushFrom = ashleyX | (ashleyZ << 8);
        _pushFrames = 0;
        return;
    }
    if (++_pushFrames < PUSH_FRAMES) {
        return;
    }
    _pushFrames = 0;
    /* She has to be in his way: on his tile, the tile ahead of him, or diagonally ahead */
    _aheadOfAshley(&aheadX, &aheadZ);
    if ((dx < -1) || (dx > 1) || (dz < -1) || (dz > 1) || (dx * aheadX + dz * aheadZ < 0)
        || ((dx != 0 || dz != 0) && (dx * aheadX + dz * aheadZ == 0))) {
        return;
    }
    _setPassable(1);
}

/* Her weapon follows the fight: drawn while a hostile enemy (team 4, alive) is in the room,
 * otherwise drawn or put away as Ashley's is. A drawn weapon loses PP every few seconds and slows
 * HP/MP regen (the per-actor upkeep in 146C.c), and she spawns with it drawn (enemy team), so a
 * new spawn is checked once her weapon has loaded. vs_actors_setActorWeaponDrawn(id, drawn, 1) draws or sheathes
 * with the animation and moves the weapon models (vs_battle_setActorBattleMode's mode 0 only changes the pose). */
#define WEAPON_CHECK_INTERVAL 15 /* frames */
/* After a spawn her weapon models are still loading (disc queue): a toggle before they arrive
 * changes her pose, but the weapon then attaches in her hand. Wait this long first. */
#define SPAWN_SETTLE 30 /* frames */
void vs_actors_setActorWeaponDrawn(int, int, int);

static u_char _weaponTimer;
static vs_battle_actor* _weaponActor; /* the spawn last checked */
PC_SNAPSHOT_POINTERS(_weaponActor, 1);
static u_char _ashleyDrawn;           /* his weapon at the last check: a change is checked at once */
static u_char _settleFrames;          /* frames since this spawn appeared, up to SPAWN_SETTLE */
/* Her draw animations show the weapon only for the crossbow (Ashley's have a cue as his hand
 * reaches it): show it that far in, or at the drawn idle pose, with vs_actors_setActorWeaponDrawn's mode 2 (as
 * the MERLOSE equip screen does at the end). */
#define DRAW_SHOW_FRAMES 10
#define ANIM_IDLE_DRAWN 101
static u_char _drawFrames; /* frames into a draw whose weapon isn't shown yet; 0: none */
/* First person and the menus hide the HUD and, coming back, put every weapon model back in its
 * default place (in hand, for her team), and running can skip a draw/sheathe animation's model
 * change: re-apply her weapon's look (mode 2, no animation) a little after either. */
#define HUD_RETURN_FRAMES 2
#define SETTLE_FRAMES 40
static u_char _refreshFrames; /* counts down to a re-apply; 0: none */
static u_char _hudWasHidden;

static int _hostileNearby(void)
{
    vs_battle_actor* actor;
    int i;

    for (i = 1; i < 16; ++i) {
        actor = vs_battle_actors[i];
        if ((i == _calloSlot) || (actor == NULL) || (actor->allegiance != 4) || (psx_get(actor->stats) == NULL)) {
            continue;
        }
        if (psx_get(actor->stats)->currentHP > 0) {
            return 1;
        }
    }
    return 0;
}

static void _updateWeaponDrawn(vs_battle_actor* callo)
{
    int want;

    if (psx_get(callo->stats)->currentHP == 0) {
        return;
    }
    _ashleyDrawn = vs_battle_actors[0]->weaponDrawn & 1;
    want = _hostileNearby() ? 1 : _ashleyDrawn;
    if (want != (callo->weaponDrawn & 1)) {
        callo->weaponDrawn = (callo->weaponDrawn & ~1) | want;
        vs_actors_setActorWeaponDrawn(_calloSlot, want, 1); /* with the animation and the weapon models */
        _drawFrames = want; /* a draw: show the weapon partway in (vs_mod_frame) */
        _refreshFrames = SETTLE_FRAMES;
    }
}

/* --- Her animations ---------------------------------------------------------------------------
 * A jump asks for Ashley's common-set slots (take-off 47, mid-air 48, apex 49, falling 50,
 * landing 51), single-frame poses all, but her set is laid out differently: she has nothing in
 * 47, 48 and 50 (she kept her idle pose in the air), her 49 is a 17-frame animation and her 51 an
 * exaggerated hit reaction (an upper-body flip on landing), and the jump code reads whatever it
 * gets as a one-frame pose (multi-frame ones fling her limbs about). Her own one-frame poses,
 * matched by eye in the viewer: take-off 23 (anim 8), mid-air 21 (6), apex 26 (10), falling 22
 * (7), landing 24 (9). 49 and 51 only right after the jump's own slots, as other code may use
 * her animations there. 52 to 56 are the same five poses for dropping off an edge (in Ashley's set and
 * in her weapon-drawn ones); in hers they are the hit reaction and a longer one, so she stumbled at
 * every step down.
 *
 * With her weapon put away she also has no turn (17, 18) and no run (19, 20): a missing animation
 * becomes 0, the model's own still pose, and she slid over the ground in it. Her weapon-drawn sets have
 * them: the turn is simply her idle there, the run (and the walk backwards, 15 and 16) is taken from
 * the set of the weapon she carries, or her walk while that isn't loaded. Her 25 and 26 are jump poses,
 * not the stop after a run: a still frame that never goes back to idle, so she would freeze in it. As
 * absent ones the game has her stop in 6 instead (as her weapon-drawn sets, which have none).
 *
 * A spell's cast asks for 85 (or 87) and then 88 (or 89), plus 100 with the weapon drawn: her common set
 * has none of them, so a spell cast with her weapon put away (Heal out of a fight) showed her still pose.
 * Her weapon-drawn set's cast is used instead (or the request stays as it was while that isn't loaded). */
#define ANIM_IDLE 1
#define ANIM_WALK 13 /* and 14 */
#define ANIM_DRAWN 100 /* the weapon-drawn set's numbers start here */
#define ANIM_NONE 99 /* past the end of her set */
static u_char _lastAnimSlot;

static int _drawnSetSlot(D_800F4538_t* callo, int id)
{
    if (psx_get(callo->battleSequence) != NULL) {
        return id + ANIM_DRAWN;
    }
    return ANIM_WALK + ((id - 15) & 1);
}

int vs_mod_animSlot(void* actor, int id)
{
    int last;

    if ((_calloSlot == 0) || (actor != vs_actors_actorRecords[_calloSlot]) || (id == 0)) {
        return id;
    }
    last = _lastAnimSlot;
    _lastAnimSlot = id;
    switch (id) {
    case 15:
    case 16:
    case 19:
    case 20:
        return _drawnSetSlot(actor, id);
    case 17:
    case 18:
        return ANIM_IDLE;
    case 85:
    case 87:
    case 88:
    case 89:
        if (psx_get(((D_800F4538_t*)actor)->battleSequence) != NULL) {
            return id + ANIM_DRAWN;
        }
        break;
    case 25:
    case 26:
        return ANIM_NONE;
    case 47:
    case 52:
        return 23; /* take-off */
    case 48:
    case 53:
        return 21; /* mid-air */
    case 54:
        return 26; /* apex */
    case 49:
        if ((last == 47) || (last == 48)) {
            return 26; /* apex */
        }
        break;
    case 50:
    case 55:
        return 22; /* fall */
    case 56:
        return 24; /* landing */
    case 51:
        if ((last >= 47) && (last <= 55)) {
            return 24; /* landing */
        }
        break;
    }
    return id;
}

#ifndef VS_CALLO
/* Patch edition: the animation lookup's calls come here (tools/mod/build_mod.py battle) */
int vs_actors_findActorAnimationHeader(void*, int, u_short**);

int vs_mod_animLookup(void* actor, int id, u_short** out)
{
    return vs_actors_findActorAnimationHeader(actor, vs_mod_animSlot(actor, id), out);
}
#endif

int vs_mod_frame(void)
{
    int result = vs_battle_updateActorVitals();
    vs_battle_actor* callo;

    if (++_gearSaveTimer >= GEAR_SAVE_INTERVAL) {
        _gearSaveTimer = 0;
        callo = _calloActor();
        if (callo != NULL) {
            _saveCalloGear(callo);
        }
    }

    if (++_hostilityTimer >= HOSTILITY_INTERVAL) {
        _hostilityTimer = 0;
        if (_calloActor() != NULL) {
            _makeEnemiesHostile(_calloSlot);
        }
    }
    if ((_calloActor() != NULL) && !vs_battle_hudHidden && _farFromAshley()) {
        if (++_leashFrames >= LEASH_FRAMES) {
            _leashFrames = 0;
            _respawnPending = 1;
        }
    } else {
        _leashFrames = 0;
    }
    callo = _calloActor();
    if ((callo != NULL) && !vs_battle_hudHidden && !_respawnPending && (_stuck(callo) || _leftOnLevel(callo))) {
        _respawnPending = 1;
    }

    if (_unskipPending && (vs_actors_actorRecords[_calloSlot] != NULL)) {
        _unskipPending = 0;
        vs_actors_enableActorModel(_calloSlot);
    }
    if (_returnPending && !vs_battle_hudHidden) {
        _returnPending = 0;
        _returnFromScene();
    }
    if (_respawnPending && !vs_battle_hudHidden) {
        _respawnPending = 0;
        _respawnCallo();
        _stuckTile = -1;
    }
    callo = _calloActor();
    if (vs_battle_hudHidden) {
        _hudWasHidden = 1;
    } else if (_hudWasHidden) {
        _hudWasHidden = 0;
        _refreshFrames = HUD_RETURN_FRAMES;
    }
    if ((_refreshFrames != 0) && !vs_battle_hudHidden && (--_refreshFrames == 0) && (callo != NULL)
        && (vs_actors_actorRecords[_calloSlot] != NULL) && (_settleFrames >= SPAWN_SETTLE)) {
        vs_actors_setActorWeaponDrawn(_calloSlot, callo->weaponDrawn & 1, 2);
    }
    if (_drawFrames != 0) {
        if ((callo == NULL) || !(callo->weaponDrawn & 1)) {
            _drawFrames = 0; /* gone, or put away again */
        } else if ((vs_actors_actorRecords[_calloSlot] != NULL)
                   && ((++_drawFrames > DRAW_SHOW_FRAMES)
                       || (vs_actors_actorRecords[_calloSlot]->animationId == ANIM_IDLE_DRAWN))) {
            _drawFrames = 0;
            vs_actors_setActorWeaponDrawn(_calloSlot, 1, 2);
        }
    }
    if ((callo != NULL) && (callo != _weaponActor)) {
        _weaponActor = callo; /* a new spawn: let her weapon load first */
        _settleFrames = 0;
    }
    if ((callo != NULL) && (_settleFrames < SPAWN_SETTLE)) {
        if ((vs_actors_actorRecords[_calloSlot] != NULL) && (++_settleFrames == SPAWN_SETTLE)) {
            _weaponTimer = WEAPON_CHECK_INTERVAL; /* check now */
        }
    } else if ((callo != NULL) && !vs_battle_hudHidden && !_unskipPending && (vs_actors_actorRecords[_calloSlot] != NULL)
        && (((vs_battle_actors[0]->weaponDrawn & 1) != _ashleyDrawn)
            || (++_weaponTimer >= WEAPON_CHECK_INTERVAL))) {
        _weaponTimer = 0;
        _updateWeaponDrawn(callo);
    }
    /* The prologue ended in this room (callo.c _lateJoin): join now, outside its scene */
    if (_lateJoin && !vs_battle_hudHidden && !_awayForScene && (_calloActor() == NULL)
        && (vs_battle_getStateFlag(PROGRESS_FLAG) >= PROLOGUE_OVER)) {
        vs_mod_spawnCallo();
        if (_calloActor() != NULL) {
            _unskipPending = 1;
        }
    }
    if (!vs_battle_hudHidden && (_calloActor() != NULL)) {
        _push();
    } else {
        if (_passFrames && (_calloActor() != NULL)) {
            _setPassable(0);
        }
        _passFrames = 0;
        _pushFrames = 0;
    }
    return result;
}

/* Room scripts count the enemy team (4) to tell whether a room is cleared (vs_actors_countActorsByDisposition, from
 * a script op and the event-condition check). She is on that team, so leave her out of it:
 * both calls come here (hooks.h; patch edition: tools/mod/build_mod.py battle). */
int vs_actors_countActorsByDisposition(int);

int vs_mod_countTeam(int team)
{
    int count = vs_actors_countActorsByDisposition(team);
    vs_battle_actor* callo = _calloActor();

    if ((callo != NULL) && (callo->allegiance == team) && (count > 0)) {
        --count;
    }
    return count;
}

/* Whether slot holds her (or she is being made there): what counts the enemies in a room from the actors
 * themselves leaves her out (pc/src/save_safe.c: saving anywhere and autosaves, never safe beside an enemy). */
int vs_mod_isCompanion(int slot)
{
    return (slot != 0) && ((slot == _calloSpawning) || ((slot == _calloSlot) && (_calloActor() != NULL)));
}

/* --- Ashley's targeting ---------------------------------------------------------------------------
 * The player's target lists (the attack sphere, area of effect, spells and items) take every
 * character whose status says "targetable" and whose team the action allows - and nearly all
 * actions allow every team, which is why he could hit her. Each list's status call is
 * redirected here (hooks.h / build_mod.py battle): for Ashley's actions she's only a target of support
 * ones (action target kind 1: Heal, Prostasia, Herakles, the elemental guards, items...) and of
 * area spells (kinds 6 and 12: Explosion, Thunderburst... Lv.1-4, and the grimoires' Tornado,
 * Fire Storm, Apocalypse...), which catch her like anyone else inside them. His weapon, Break
 * Arts, single-target attack spells and debuffs can't pick her or her body parts. */
extern u_char* vs_battle_actionState; /* the action being set up: action id (u16) at 8, actor at 12 */
#define SUPPORT_ACTION 1    /* ACTION_TARGET_KIND */
#define AREA_SPELL 6        /* levelled area spells */
#define AREA_GRIMOIRE 12    /* the grimoires' area spells */
#define TARGETABLE 1        /* vs_actors_actorStateFlags status bit */

/* Map objects the room registers (crates, kinds 2 and 4: init_actor_state) are tried with an AI's
 * fallback action when nothing else is chosen (vs_battle_aiTryExecutePlannedActions). Sydney's AI,
 * which she uses, carries one, so she broke the puzzle crates between fights: she leaves them alone. */
int vs_mod_aiObjectFallback(int actor, int object)
{
    if ((actor != _calloSlot) || (_calloActor() == NULL)) {
        return 1;
    }
    return 0;
}

/* Rooms mark tiles that AI characters keep off (bit 4 of the navigation cell): in the Minotaur's room
 * the entrance ledge and a border all around the arena. Merlose arrives on that ledge with Ashley, and
 * with every tile around her marked she could not take a step: she stood there until the leash pulled.
 * While she or Ashley is on such a tile, her movement reads a copy of the cells without the marks; tiles
 * that are solid as well (bit 6) keep theirs.
 * With nothing to do she also leaves Ashley room, so that she isn't in his way: the tiles around his are
 * marked in her copy, and her idle wandering goes around them. */
#define CELL_KEEP_OFF 0x10
#define CELL_SOLID 0x40
#define CELL_COUNT (32 * 32)

static u_short _openCells[CELL_COUNT] = { 0 };

static int _onKeepOffTile(u_short* cells, D_800F4538_t* record)
{
    int x;
    int z;

    if (record == NULL) {
        return 0;
    }
    x = record->instance.currentTileX;
    z = record->instance.currentTileZ;
    return (x < 32) && (z < 32) && ((cells[z * 32 + x] & CELL_KEEP_OFF) != 0);
}

static u_char _following; /* vs_mod_aiFollow */
static u_char _passing; /* she and Ashley pass through each other (_stepAside) */
static u_char _idleTurn; /* her last turn had nothing to do: no action, no follow, no stepping aside */

/* Whether tile (x, z) is Ashley's or touches it. */
static int _besideAshley(int x, int z)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    int dx = x - ashley->instance.currentTileX;
    int dz = z - ashley->instance.currentTileZ;

    return (dx >= -1) && (dx <= 1) && (dz >= -1) && (dz <= 1);
}

void vs_field_setActorCollisionBypass(int, int);

static void _setPassing(int passing)
{
    if (_passing != passing) {
        _passing = passing;
        vs_field_setActorCollisionBypass(_calloSlot, passing ? 3 : 0); /* the game's own switch, both ways */
    }
}

/* Whether actor `other` doesn't stand in the way of `actor` (vs_battle_aiDirectionalBlockingActor). */
int vs_mod_aiPassesActor(int actor, int other)
{
    return _passing && (other == 0) && (actor == _calloSlot) && (_calloActor() != NULL);
}

void* vs_mod_aiCells(int actor, void* cells)
{
    u_short* from = cells;
    D_800F4538_t* callo;
    int open;
    int space;
    int i;

    if ((actor != _calloSlot) || (from == NULL) || (_calloActor() == NULL)) {
        return cells;
    }
    callo = vs_actors_actorRecords[_calloSlot];
    open = _onKeepOffTile(from, callo) || _onKeepOffTile(from, vs_actors_actorRecords[0]);
    space = _idleTurn && (callo != NULL) && (vs_actors_actorRecords[0] != NULL)
         && !_besideAshley(callo->instance.currentTileX, callo->instance.currentTileZ);
    _idleTurn = 0;
    if ((callo != NULL) && (vs_actors_actorRecords[0] != NULL)
        && !_besideAshley(callo->instance.currentTileX, callo->instance.currentTileZ)) {
        _setPassing(0);
    }
    if (!open && !space) {
        return cells;
    }
    for (i = 0; i < CELL_COUNT; ++i) {
        _openCells[i] = (!open || (from[i] & CELL_SOLID)) ? from[i] : (from[i] & ~CELL_KEEP_OFF);
        if (space && _besideAshley(i & 31, i >> 5)) {
            _openCells[i] |= CELL_KEEP_OFF;
        }
    }
    return _openCells;
}

/* The tile she steps aside to when Ashley is right beside her: a free one that leaves a tile between
 * them, on about her level (no jumping off a ledge to make room), near her and rather not on his side of
 * her. -1: there is none. */
#define ASIDE_REACH 3
#define ASIDE_HEIGHT 64
#define ASIDE_PAST_ASHLEY 12 /* cost, in squared tiles */

int vs_battle_aiDestinationOccupancy(void*, unsigned int);
int vs_field_groundHeightAtTile(int, int);

static int _asideTile = -1;
static int _asideFailed = -1; /* she didn't get there last time: not that one again */

static int _pickAside(void* state, D_800F4538_t* callo, D_800F4538_t* ashley)
{
    int x = callo->instance.currentTileX;
    int z = callo->instance.currentTileZ;
    int toAshleyX = ashley->instance.position.vx - callo->instance.position.vx;
    int toAshleyZ = ashley->instance.position.vz - callo->instance.position.vz;
    int height = vs_field_groundHeightAtTile(x, z);
    int best = 0x7FFF;
    int tile = -1;
    int cost;
    int rise;
    int at;
    int dx;
    int dz;

    for (dz = -ASIDE_REACH; dz <= ASIDE_REACH; ++dz) {
        for (dx = -ASIDE_REACH; dx <= ASIDE_REACH; ++dx) {
            if ((x + dx < 0) || (x + dx > 31) || (z + dz < 0) || (z + dz > 31) || _besideAshley(x + dx, z + dz)) {
                continue;
            }
            at = (x + dx) | ((z + dz) << 16);
            cost = dx * dx + dz * dz;
            if ((dx * toAshleyX + dz * toAshleyZ) > 0) {
                cost += ASIDE_PAST_ASHLEY;
            }
            if ((cost >= best) || (at == _asideFailed) || (vs_battle_aiDestinationOccupancy(state, at) != 1)) {
                continue;
            }
            rise = vs_field_groundHeightAtTile(x + dx, z + dz) - height;
            if ((rise < -ASIDE_HEIGHT) || (rise > ASIDE_HEIGHT)) {
                continue;
            }
            best = cost;
            tile = at;
        }
    }
    return tile;
}

/* With nothing to fight her AI wanders about the room at random. Once Ashley is FOLLOW_START away she
 * runs to him instead (the game's own walk to a tile: around obstacles, up and down ledges) until she is
 * within FOLLOW_STOP; near him she idles as before, and steps aside when he comes right up to her. */
#define FOLLOW_START 512 /* model units; a tile is 128 */
#define FOLLOW_STOP 384
#define ASIDE_PINNED 20 /* still beside him after this long (in a corner): they pass through each other */
#define ASIDE_TURNS 60 /* time to get to the tile she steps aside to; then she tries another */

void vs_battle_aiMoveToTile(void*, unsigned int, int);

static u_char _asideTurns;
static u_char _besideTurns;

/* 1: she is stepping aside. */
static int _stepAside(vs_battle_aiState* ai, D_800F4538_t* callo, D_800F4538_t* ashley)
{
    int x = callo->instance.currentTileX;
    int z = callo->instance.currentTileZ;
    int beside = _besideAshley(x, z);
    int dx = (_asideTile & 31) - x;
    int dz = (_asideTile >> 16) - z;

    if (!beside) {
        _besideTurns = 0;
    } else if (_besideTurns < ASIDE_PINNED) {
        ++_besideTurns;
    } else {
        _setPassing(1);
    }
    if (_asideTile != -1) {
        if ((dx == 0) && (dz == 0)) {
            _asideTile = -1; /* there */
            _asideFailed = -1;
        } else if (_besideAshley(_asideTile & 31, _asideTile >> 16) || (dx * dx + dz * dz > 32)) {
            _asideTile = -1; /* he has come after her, or they have changed rooms */
        } else if (++_asideTurns > ASIDE_TURNS) {
            _asideFailed = _asideTile;
            _asideTile = -1;
        }
    }
    if (_asideTile == -1) {
        if (!beside) {
            return 0;
        }
        _asideTile = _pickAside(ai, callo, ashley);
        _asideTurns = 0;
        if (_asideTile == -1) {
            _asideFailed = -1;
            return 0;
        }
    }
    ai->flags0.b[1] = 1; /* run */
    vs_battle_aiMoveToTile(ai, _asideTile, 32);
    return 1;
}

int vs_mod_aiFollow(int actor, void* state)
{
    D_800F4538_t* ashley = vs_actors_actorRecords[0];
    D_800F4538_t* callo = vs_actors_actorRecords[_calloSlot];
    vs_battle_aiState* ai = state;
    int dx;
    int dz;
    int limit;

    if ((actor != _calloSlot) || (_calloActor() == NULL) || (ashley == NULL) || (callo == NULL)) {
        return 0;
    }
    dx = ashley->instance.position.vx - callo->instance.position.vx;
    dz = ashley->instance.position.vz - callo->instance.position.vz;
    limit = _following ? FOLLOW_STOP : FOLLOW_START;
    _following = (dx * dx + dz * dz) > (limit * limit);
    if (!_following) {
        if (_stepAside(ai, callo, ashley)) {
            return 1;
        }
        _idleTurn = 1;
        return 0;
    }
    _asideTile = -1;
    ai->flags0.b[1] = 1; /* run */
    vs_battle_aiMoveToTile(
        state, ashley->instance.currentTileX | (ashley->instance.currentTileZ << 16), FOLLOW_STOP);
    return 1;
}

u_int vs_mod_targetStatus(int actor)
{
    u_int status = vs_actors_actorStateFlags(actor);
    int kind;

    if ((actor == _calloSlot) && (vs_battle_actionState[12] == 0) && (_calloActor() != NULL)) {
        kind = ACTION_TARGET_KIND(*(u_short*)(vs_battle_actionState + 8));
        if ((kind != SUPPORT_ACTION) && (kind != AREA_SPELL) && (kind != AREA_GRIMOIRE)) {
            status &= ~TARGETABLE;
        }
    }
    return status;
}

/* --- Her HP/MP/RISK display --------------------------------------------------------------------
 * A smaller copy of Ashley's (vs_battle_drawBattleHud, top left): half-width bars under his, drawn the
 * same way (vs_battle_renderStatBar), sliding out with his (vs_battle_hudSlideOffset). vs_battle_exec's
 * call to his display comes here (hooks.h; patch edition: tools/mod/build_mod.py battle). */
#include "gpu.h"

void vs_battle_drawBattleHud(void);
extern int vs_battle_hudSlideOffset;
extern int vs_render_statGaugeColors[]; /* bar colours: HP, MP, RISK */

#define MINI_BAR_WIDTH 32
#define MINI_HUD_X 10
#define MINI_HUD_Y 44 /* below Ashley's RISK bar (shown once he has Risk) */
#define MINI_HUD_ROW 6

#ifdef ROOD_PC
/* rood-boi draws the HUD as draw items, not packets (vs_battle_renderStatBar, game/battle/stat_bar_gauge.zig):
 * the same tile and quad through its item functions. */
extern void vs_battle_tileFlatItem(unsigned* ot, int semi, int rgb, int xy, int wh);
extern void vs_battle_g4AfterItem(unsigned* ot, int e1, int after, const int* rgb, const int* xy);
#endif

static void _renderMiniBar(int colorIndex, int current, int max, int xy)
{
#ifdef ROOD_PC
    unsigned* before = (unsigned*)((u_char*)psx_get(vs_scratch.depthOt) - 0xC);
#else
    u_long* before = (u_long*)((u_char*)psx_get(vs_scratch.unk4) - 0xC);
    u_long* prim = psx_get(vs_scratch.unk0);
#endif
    u_int rgb1 = vs_render_statGaugeColors[colorIndex];
    int w;
    int s;
    int rgb0;

    if (max <= 0) {
        return;
    }
    if (current < 0) {
        current = 0;
    }
    if (current > max) {
        current = max;
    }
    w = (current * MINI_BAR_WIDTH + max - 1) / max;
    s = w * (0x40 / MINI_BAR_WIDTH); /* colour blend on the full bar's 0-64 scale */
    rgb0 = (((s * 0xFF) + ((rgb1 & 0xFF) * (0x40 - s))) >> 6)
         | ((((s * 0xF0) + (((rgb1 >> 8) & 0xFF) * (0x40 - s))) >> 6) << 8)
         | ((((s * 0x9E) + ((rgb1 >> 16) * (0x40 - s))) >> 6) << 16);

#ifdef ROOD_PC
    {
        /* each item links at `before`, the later first: the quad, then the tile under it */
        int xy1 = xy + vs_getXY(1, 1);
        int xy3 = xy1 + vs_getXY(0, 2);
        if (w != 0) {
            int rgb[4] = { rgb0, (int)rgb1, rgb0, (int)rgb1 };
            int corners[4] = { xy1, xy1 + w, xy3, xy3 + w };
            vs_battle_g4AfterItem(before, (int)0xE1000200, (int)0xE1000000, rgb, corners);
        }
        vs_battle_tileFlatItem(before, 0, 0x402800, xy, vs_getXY(MINI_BAR_WIDTH + 2, 4));
    }
#else
    prim[0] = (*before & 0xFFFFFF) | (w == 0 ? 0x03000000 : 0x0D000000);
    prim[1] = vs_getRGB0(primTile, 0x00, 0x28, 0x40);
    prim[2] = xy;
    prim[3] = vs_getXY(MINI_BAR_WIDTH + 2, 4);
    prim[4] = vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOn);
    prim[5] = rgb0 | (primPolyG4 << 24);
    xy += vs_getXY(1, 1);
    prim[6] = xy;
    prim[7] = rgb1;
    prim[8] = xy + w;
    xy += vs_getXY(0, 2);
    prim[9] = rgb0;
    prim[10] = xy;
    prim[11] = rgb1;
    prim[12] = xy + w;
    prim[13] = vs_getTpage(0, 0, 0, 0, 0);
    *before = (psx_to_int(u_long, prim) << 8) >> 8;
    psx_set(vs_scratch.unk0, prim + 14);
#endif
}

/* Her bars hide while the game hides Ashley's HUD (cutscenes, menus: vs_battle_hudHidden). After a
 * cutscene she comes back once it is shown again (also if a room change ended the scene). */
void vs_mod_hud(void)
{
    vs_battle_actor* callo;
    vs_battle_actor2* stats;
    int xy;

    vs_battle_drawBattleHud();
    if (vs_battle_hudHidden) {
        return;
    }
    if (_awayForScene) {
        _awayForScene = 0;
        _returnPending = 1;
    }
    callo = _calloActor();
    if (callo == NULL) {
        return;
    }
    if ((vs_actors_actorRecords[_calloSlot] == NULL) || vs_actors_actorRecords[_calloSlot]->instance.skip) {
        return;
    }
    stats = psx_get(callo->stats);
    /* Slides in with Ashley's (vs_battle_hudSlideOffset = how far his is still up), from above the screen */
    xy = vs_getXY(MINI_HUD_X, MINI_HUD_Y) - vs_battle_hudSlideOffset * 2;
    _renderMiniBar(0, stats->currentHP, stats->maxHP, xy);
    _renderMiniBar(1, stats->currentMP, stats->maxMP, xy + vs_getXY(0, MINI_HUD_ROW));
    if (stats->risk != 0) {
        _renderMiniBar(2, stats->risk, 100, xy + vs_getXY(0, MINI_HUD_ROW * 2));
    }
}

/* --- MAGIC menu (MENU0.PRG): choosing her spells ------------------------------------------------
 * Before each school list's vs_mainmenu_setMenuRows call, and after its per-frame
 * _setMPCost(highlighted spell) call; the work is in the module. */
#include <libetc.h>

#define FIRST_MAGIC_LIST 7 /* list ids: warlock, shaman, sorcerer, enchanter */

void vs_mod_markSpells(int rowInfo, int* rowTypes)
{
    int school = (rowInfo & 0xFF) - FIRST_MAGIC_LIST;

    if ((school >= 0) && (school < 4) && _loadMenuModule()) {
        ((void (*)(int, int*))MENU_ENTRY(menuMarkSpells))(school, rowTypes);
    }
}

void vs_mod_spellHighlighted(int id)
{
    if ((vs_main_buttonsPressed.all & PADRleft) && MENU_MODULE_PRESENT()) {
        ((void (*)(int))MENU_ENTRY(menuToggleSpell))(id);
    }
}

#ifdef ROOD_PC
/* Her state for the developer RPC's `state` method (pc/src/dev_state.c), for tests */
extern int sprintf(char*, const char*, ...);

static int _hex(char* out, const u_char* bytes, int count)
{
    static const char digits[] = "0123456789abcdef";
    int i;

    for (i = 0; i < count; ++i) {
        out[i * 2] = digits[bytes[i] >> 4];
        out[i * 2 + 1] = digits[bytes[i] & 15];
    }
    out[count * 2] = 0;
    return count * 2;
}

#ifdef ROOD_PC
/* The encounter lab's seeded arrivals (pc/src/encounter_lab.c): her interval
 * timers start from zero, so the fight repeats whatever time passed since the
 * load (the hostility check's phase decides when she sets off). */
void vs_mod_reset_timers(void)
{
    _gearSaveTimer = 0;
    _hostilityTimer = 0;
    _weaponTimer = 0;
    _leashFrames = 0;
    _stuckFrames = 0;
    _levelFrames = 0;
    _following = 0;
}
#endif

/* Her chosen spells, for the RPC state (the MAGIC menu's own count is in menu.c) */
static int _stateSpellCount(void)
{
    int count = 0;
    int i;

    for (i = 0; i < SPELL_COUNT; ++i) {
        count += _spellChosen(i);
    }
    return count;
}

int vs_mod_describe(char* out)
{
    vs_battle_actor* callo = _calloActor();
    vs_battle_actor2* stats = callo ? psx_get(callo->stats) : NULL;
    u_char* loadout = LOADOUT;
    char actor[0x40 * 2 + 1] = "";
    char ai[0x40 * 2 + 1] = "";
    int used;

    /* Raw state for diagnosing her AI live: the actor's first 0x40 bytes (+08 acting, +09 AI
     * state, +1C team, +38 AI parameters) and the start of her AI record (vs_battle_aiActorAiStates) */
    if (callo != NULL) {
        _hex(actor, (u_char*)callo, 0x40);
        if (vs_battle_aiActorAiStates[_calloSlot] != NULL) {
            _hex(ai, vs_battle_aiActorAiStates[_calloSlot], 0x40);
        }
    }
    used = sprintf(out,
        "{\"slot\":%d,\"present\":%s,\"hp\":%d,\"max_hp\":%d,\"mp\":%d,\"max_mp\":%d,\"team\":%d,"
        "\"away_for_scene\":%d,\"menu_mode\":%d,\"progress\":%d,\"weapon_slot\":%d,\"spells\":%d,"
        "\"leash_frames\":%d,\"respawn_pending\":%d,\"actor\":\"%s\",\"ai\":\"%s\"}",
        _calloSlot, callo ? "true" : "false", stats ? stats->currentHP : 0,
        stats ? stats->maxHP : 0, stats ? stats->currentMP : 0, stats ? stats->maxMP : 0,
        callo ? callo->allegiance : 0, _awayForScene, _menuMode, vs_battle_getStateFlag(PROGRESS_FLAG),
        loadout[loadoutVersion] == LOADOUT_VERSION ? loadout[loadoutWeapon] : -1,
        _stateSpellCount(), _leashFrames, _respawnPending, actor, ai);
    return used;
}
#endif

#ifndef VS_CALLO
void vs_mod_magicRows(int rowCount, int rowInfo, char** strings, int* rowTypes)
{
    vs_mod_markSpells(rowInfo, rowTypes);
    ((void (*)(int, int, char**, int*))MAINMENU_SET_MENU_ROWS)(
        rowCount, rowInfo, strings, rowTypes);
}

void vs_mod_magicCost(int id)
{
    ((void (*)(int))0x80102884)(id); /* MENU0's _setMPCost */
    vs_mod_spellHighlighted(id);
}
#endif
