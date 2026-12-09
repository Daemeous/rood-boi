#pragma once

typedef struct {
    char range;
    char rangeY;
    char rangeZ;
    char attackShape : 3;
    char attackShapeAngle : 5;
} vs_battle_range_t;

typedef struct {
    u_char id;
    char subId;
    char wepId;
    char category;
    u_short maxDp;
    u_short maxPp;
    u_short currentDp;
    u_short currentPp;
    signed char strength;
    signed char intelligence;
    signed char agility;
    char cost;
    char damageType : 2;
    char costType : 3;
    char unk10_5 : 3;
    char unk11;
    u_short recoveryDelay;
    vs_battle_range_t range;
    signed char classes[8];
    signed char affinities[8];
    u_short material;
    char assembledWeaponIndex;
    char index;
} vs_main_inventoryBlade;

typedef struct {
    u_short id;
    char subId;
    u_char category;
    char gemSlots;
    signed char strength;
    signed char intelligence;
    signed char agility;
    signed char types[4];
    u_short assembledWeaponIndex;
    u_short index;
} vs_main_inventoryGrip;

typedef struct {
    u_short id;
    char subId;
    char unk3;
    char gemEffects;
    signed char strength;
    signed char intelligence;
    signed char agility;
    signed char classes[8];
    signed char affinities[8];
    u_short setItemIndex;
    short index;
} vs_main_inventoryGem;

typedef struct {
    char index;
    u_char blade;
    u_char grip;
    char isEquipped;
    u_char gems[4];
    char name[24];
} vs_main_inventoryWeapon;

typedef struct {
    u_char id;
    u_char subId;
    char wepId;
    char category;
    u_short maxDp;
    u_short maxPp;
    u_short currentDp;
    u_short currentPp;
    char gemSlots;
    signed char strength;
    signed char intelligence;
    signed char agility;
    signed char types[4]; // 0x10
    signed char classes[8];
    signed char affinities[8];
    u_short material;
    u_char limb;
    u_char index;
} vs_main_inventoryArmor;

typedef struct {
    char index;
    char isEquipped;
    short unk2;
    vs_main_inventoryArmor base;
    u_char gems[4]; // 0x2C
} vs_main_inventoryShield;

typedef struct {
    u_short id;
    char count;
    char index;
} vs_main_inventoryMisc;

/* The card's container section (savedata_t.containerData): what a save file holds, the PS1 container's limits. */
typedef struct {
    vs_main_inventoryWeapon weapons[32];
    vs_main_inventoryShield shields[32];
    vs_main_inventoryBlade blades[64];
    vs_main_inventoryGrip grips[64];
    vs_main_inventoryArmor armor[64];
    vs_main_inventoryGem gems[192];
    vs_main_inventoryMisc misc[256];
    // 0x3C00
} vs_menu_cardContainer;

/* The container the menus work in (MENUD, the native Container screen, the move to storage): the PC's, 999 slots of
 * every category (the setting container_capacity limits what is added, ui/container_caps.h). The records are the game's
 * (so the stat reads and names work on them), but their reference bytes are too narrow for 999 (a weapon's blade and
 * grip and a gem's shield link are bytes, an index a char): the references between records are kept here instead,
 * wide, as slot + 1 (0 none), and the records' own reference bytes are not used (they read 0). A gem set in a shield
 * carries VS_CTR_SET_SHIELD in gemSet. The card section (vs_menu_cardContainer) and the bag (vs_main_inventory_t) keep
 * the game's narrow references; ui/container_store.c and container_ops.c convert. */
#define VS_MENU_CONTAINER_SLOTS 999
#define VS_CTR_SET_SHIELD 0x8000
typedef struct {
    vs_main_inventoryWeapon weapons[VS_MENU_CONTAINER_SLOTS];
    vs_main_inventoryShield shields[VS_MENU_CONTAINER_SLOTS];
    vs_main_inventoryBlade blades[VS_MENU_CONTAINER_SLOTS];
    vs_main_inventoryGrip grips[VS_MENU_CONTAINER_SLOTS];
    vs_main_inventoryArmor armor[VS_MENU_CONTAINER_SLOTS];
    vs_main_inventoryGem gems[VS_MENU_CONTAINER_SLOTS];
    vs_main_inventoryMisc misc[VS_MENU_CONTAINER_SLOTS];
    u_short weaponBlade[VS_MENU_CONTAINER_SLOTS]; /* a weapon is in its slot while this is not 0 */
    u_short weaponGrip[VS_MENU_CONTAINER_SLOTS];
    u_short weaponGems[VS_MENU_CONTAINER_SLOTS][3]; /* (the QoL slots' byte, weapons[].gems[3], stays in the record) */
    u_short shieldGems[VS_MENU_CONTAINER_SLOTS][3];
    u_short bladeWeapon[VS_MENU_CONTAINER_SLOTS]; /* the weapon a blade or grip is part of */
    u_short gripWeapon[VS_MENU_CONTAINER_SLOTS];
    u_short gemSet[VS_MENU_CONTAINER_SLOTS];      /* the weapon or shield a gem is set in */
    u_short pad; /* the game's word copies and vs_battle_rMemzero need a size that is a multiple of 4 */
} vs_menu_containerData;

typedef struct {
    u_short weapons[VS_MENU_CONTAINER_SLOTS];
    u_short blades[VS_MENU_CONTAINER_SLOTS];
    u_short grips[VS_MENU_CONTAINER_SLOTS];
    u_short shields[VS_MENU_CONTAINER_SLOTS];
    u_short armor[VS_MENU_CONTAINER_SLOTS];
    u_short gems[VS_MENU_CONTAINER_SLOTS];
    u_short misc[VS_MENU_CONTAINER_SLOTS];
    u_short pad; /* (as vs_menu_containerData's) */
} vs_menu_containerIndices;

typedef struct {
    vs_menu_containerData data;
    vs_menu_containerIndices indices;
} vs_menu_container;

typedef struct {
    u_char weapons[8];
    u_char blades[16];
    u_char grips[16];
    u_char shields[8];
    u_char armor[16];
    u_char gems[48];
    u_char misc[64];
} vs_main_inventoryIndices_t;

typedef struct {
    char savedInventory[15][256];
    vs_main_inventoryIndices_t savedInventoryIndices;
    vs_menu_containerData storedContainer;
    vs_menu_containerData transferPreview;
    vs_menu_containerData stagedTransfer;
    u_short itemsToTransfer[64];
    vs_menu_container container;
    vs_menu_container gadgetBag;
} vs_menu_inventoryStorage_t;

/* Named C view of the inventory storage shared with the container UI. */
typedef struct __attribute__((may_alias)) {
    char savedInventory[15][256];
    vs_main_inventoryIndices_t savedInventoryIndices;
    vs_menu_containerData storedContainer;
    vs_menu_containerData transferPreview;
    vs_menu_containerData stagedTransfer;
    u_short itemsToTransfer[64];
    vs_menu_container container;
    vs_menu_container gadgetBag;
} vs_menu_InventoryStorageView;

#ifdef __cplusplus
#define VS_MENU_STORAGE_ASSERT static_assert
#else
#define VS_MENU_STORAGE_ASSERT _Static_assert
#endif
#define VS_MENU_STORAGE_CHECK(name, field) \
    VS_MENU_STORAGE_ASSERT(__builtin_offsetof(vs_menu_InventoryStorageView, name) \
        == __builtin_offsetof(vs_menu_inventoryStorage_t, field), "inventory storage layout: " #name)
VS_MENU_STORAGE_CHECK(savedInventory, savedInventory);
VS_MENU_STORAGE_CHECK(savedInventoryIndices, savedInventoryIndices);
VS_MENU_STORAGE_CHECK(storedContainer, storedContainer);
VS_MENU_STORAGE_CHECK(transferPreview, transferPreview);
VS_MENU_STORAGE_CHECK(stagedTransfer, stagedTransfer);
VS_MENU_STORAGE_CHECK(itemsToTransfer, itemsToTransfer);
VS_MENU_STORAGE_CHECK(container, container);
VS_MENU_STORAGE_CHECK(gadgetBag, gadgetBag);
#undef VS_MENU_STORAGE_CHECK
VS_MENU_STORAGE_ASSERT(sizeof(vs_menu_InventoryStorageView) == sizeof(vs_menu_inventoryStorage_t),
    "inventory storage size");
#undef VS_MENU_STORAGE_ASSERT

static inline vs_menu_InventoryStorageView* vs_menu_inventoryStorageView(void* storage)
{
    return (vs_menu_InventoryStorageView*)storage;
}

enum vs_itemCategories {
    itemCategoryWeapon,
    itemCategoryBlade,
    itemCategoryGrip,
    itemCategoryShield,
    itemCategoryArmor,
    itemCategoryGem,
    itemCategoryMisc,
    itemCategoryManage
};

enum vs_gemTargets { gemTargetShield = 0x80 };

typedef struct {
    char difficultyFlags;
    char unk1;
    char unk2;
    char unk3;
    vs_main_inventoryBlade blade;
    vs_main_inventoryGrip grip;
    vs_main_inventoryGem gems[3];
    char name[24];
} vs_battle_lootedWeapon;

typedef struct {
    char difficultyFlags;
    char unk1;
    char unk2;
    char unk3;
    vs_main_inventoryBlade blade;
} vs_battle_lootedBlade;

typedef struct {
    char difficultyFlags;
    char unk1;
    char unk2;
    char unk3;
    vs_main_inventoryGrip grip;
} vs_battle_lootedGrip;

typedef struct {
    char difficultyFlags;
    char unk1;
    char unk2;
    char unk3;
    vs_main_inventoryArmor shield;
    vs_main_inventoryGem gems[3];
} vs_battle_lootedShield;

typedef struct {
    char difficultyFlags;
    char unk1;
    char unk2;
    char unk3;
    vs_main_inventoryArmor armor;
} vs_battle_lootedArmor;

typedef struct {
    char difficultyFlags;
    char unk1;
    char unk2;
    char unk3;
    vs_main_inventoryArmor accessory;
} vs_battle_lootedAccessory;

typedef struct {
    char difficultyFlags;
    char unk1;
    char unk2;
    char unk3;
    vs_main_inventoryGem gem;
} vs_battle_lootedGem;

typedef struct {
    u_short id;
    char difficultyFlags;
    char count;
} vs_battle_lootedMisc;

typedef struct {
    vs_battle_lootedWeapon weapon;
    vs_battle_lootedBlade blade;
    vs_battle_lootedGrip grip;
    vs_battle_lootedShield shield; // 0xF0
    vs_battle_lootedArmor armor[2]; // 0x170
    vs_battle_lootedAccessory accessory; // 0x1C8
    vs_battle_lootedGem gem; // 0x1F4
    vs_battle_lootedMisc misc[3]; // 0x214
} vs_battle_loot;