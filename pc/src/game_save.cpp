#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h> /* BSD integer aliases used by game headers. */
#undef LoadImage
#define RECT SaveSdkRect
#endif
#include "game_save.h"
#include "room_warp.h" /* the disc's rooms */
#ifdef _WIN32
#undef RECT
#endif
#include "ui/container_store.h"

namespace {

/* V1 only has integer values, arrays and objects with ASCII identifier keys.
 * Keep integers exact, including values like an unsigned RNG seed. */
struct Value {
    enum Type { Integer, Array, Object } type = Integer;
    int64_t integer = 0;
    std::vector<Value> items;
    std::vector<std::pair<std::string_view, Value>> fields;
};

class Parser {
public:
    explicit Parser(std::string_view text) : text(text) {}

    bool parse(Value& root)
    {
        if (!value(root, 0))
            return false;
        space();
        return text.empty();
    }

private:
    std::string_view text;

    void space()
    {
        const auto next = text.find_first_not_of(" \t\r\n");
        text.remove_prefix(next == text.npos ? text.size() : next);
    }

    bool consume(char c)
    {
        space();
        if (text.empty() || text.front() != c)
            return false;
        text.remove_prefix(1);
        return true;
    }

    bool key(std::string_view& result)
    {
        if (!consume('"'))
            return false;
        const auto end = text.find('"');
        if (end == text.npos || end == 0 || end > 48)
            return false;
        result = text.substr(0, end);
        if (result.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != text.npos)
            return false;
        text.remove_prefix(end + 1);
        return consume(':');
    }

    bool value(Value& out, int depth)
    {
        if (depth > 12)
            return false;
        if (consume('{')) {
            out.type = Value::Object;
            if (!consume('}')) {
                do {
                    std::string_view name;
                    if (out.fields.size() == 64 || !key(name))
                        return false;
                    for (const auto& field : out.fields)
                        if (field.first == name)
                            return false;
                    out.fields.emplace_back(name, Value{});
                    if (!value(out.fields.back().second, depth + 1))
                        return false;
                } while (consume(','));
                return consume('}');
            }
            return true;
        }
        if (consume('[')) {
            out.type = Value::Array;
            if (!consume(']')) {
                do {
                    if (out.items.size() == sizeof(vs_main_flags_t))
                        return false;
                    out.items.emplace_back();
                    if (!value(out.items.back(), depth + 1))
                        return false;
                } while (consume(','));
                return consume(']');
            }
            return true;
        }

        if (text.empty())
            return false;
        const auto digits = text.front() == '-' ? text.substr(1) : text;
        if (digits.size() > 1 && digits[0] == '0' && digits[1] >= '0' && digits[1] <= '9')
            return false;
        const auto end = text.data() + text.size();
        auto conversion = std::from_chars(text.data(), end, out.integer);
        if (conversion.ec != std::errc{})
            return false;
        text.remove_prefix(conversion.ptr - text.data());
        return true;
    }
};

struct Reader;
struct Writer;

template <typename T>
constexpr int64_t minOf()
{
    return std::numeric_limits<T>::min();
}
template <typename T>
constexpr int64_t maxOf()
{
    return std::numeric_limits<T>::max();
}

struct Reader {
    const Value& value;
    size_t read = 0;
    bool ok = true;

    template <typename T>
    void number(T& result, int64_t low = minOf<T>(), int64_t high = maxOf<T>())
    {
        ok = value.type == Value::Integer && value.integer >= low && value.integer <= high;
        if (ok)
            result = static_cast<T>(value.integer);
    }

    template <typename T>
    void data(T& result);

    template <typename T, size_t N>
    void data(T (&result)[N])
    {
        ok = value.type == Value::Array && value.items.size() == N;
        for (size_t i = 0; ok && i < N; ++i) {
            Reader child{value.items[i]};
            child.data(result[i]);
            ok = child.ok;
        }
    }

    template <typename F>
    void array(int& count, int limit, F visit)
    {
        ok = value.type == Value::Array && value.items.size() <= static_cast<size_t>(limit);
        if (!ok)
            return;
        count = static_cast<int>(value.items.size());
        for (int i = 0; ok && i < count; ++i) {
            Reader child{value.items[i]};
            visit(child, i);
            ok = child.ok && child.read == child.value.fields.size();
        }
    }

    template <typename F>
    void field(const char* name, F visit)
    {
        if (!ok)
            return;
        for (const auto& entry : value.fields) {
            if (entry.first == name) {
                ++read;
                Reader child{entry.second};
                visit(child);
                ok = child.ok;
                return;
            }
        }
        ok = false;
    }
};

struct Writer {
    std::string& text;
    const char* fieldName = nullptr;
    bool first = true;
    bool ok = true;

    template <typename T>
    void number(T value, int64_t low = minOf<T>(), int64_t high = maxOf<T>())
    {
        const int64_t integer = value;
        ok = integer >= low && integer <= high;
        if (ok)
            text += std::to_string(integer);
        else
            std::fprintf(stderr, "[save] %s is %lld and must be within %lld..%lld\n",
                fieldName ? fieldName : "array element", static_cast<long long>(integer),
                static_cast<long long>(low), static_cast<long long>(high));
    }

    template <typename T>
    void data(T& value);

    template <typename T, size_t N>
    void data(T (&value)[N])
    {
        text += '[';
        for (size_t i = 0; ok && i < N; ++i) {
            if (i)
                text += ',';
            Writer child{text};
            child.data(value[i]);
            ok = child.ok;
        }
        text += ']';
    }

    template <typename F>
    void array(int count, int limit, F visit)
    {
        ok = count >= 0 && count <= limit;
        text += '[';
        for (int i = 0; ok && i < count; ++i) {
            if (i)
                text += ',';
            text += '{';
            Writer child{text};
            visit(child, i);
            ok = child.ok;
            text += '}';
        }
        text += ']';
    }

    template <typename F>
    void field(const char* name, F visit)
    {
        if (!ok)
            return;
        if (!std::exchange(first, false))
            text += ',';
        text += '"';
        text += name;
        text += "\":";
        Writer child{text, name};
        visit(child);
        ok = child.ok;
    }
};

template <typename IO, typename T, typename M>
void member(IO& io, const char* name, T& record, M T::* slot)
{
    io.field(name, [&](auto& child) { child.data(record.*slot); });
}

#define FIELD(name) member(io, #name, record, &std::remove_reference_t<decltype(record)>::name)
#define RANGE(name, low, high) io.field(#name, [&](auto& child) { child.number(record.name, low, high); })
/* Bit fields cannot bind to an lvalue reference. Stage the checked integer. */
#define BITS(name, member, low, high) \
    io.field(#name, [&](auto& child) { \
        int value = record.member; \
        child.number(value, low, high); \
        if (child.ok) \
            record.member = value; \
    })

template <typename IO>
void fields(IO& io, vs_Gametime_t& record)
{
    io.field("frames", [&](auto& child) { child.number(record.t.f, 0, 59); });
    io.field("seconds", [&](auto& child) { child.number(record.t.s, 0, 59); });
    io.field("minutes", [&](auto& child) { child.number(record.t.m, 0, 59); });
    io.field("hours", [&](auto& child) { child.number(record.t.h, 0, 100); });
}

template <typename IO>
void fields(IO& io, vs_main_settings_t& record)
{
    BITS(modeFlags, modeFlags, 0, 15);
    BITS(containerEmpty, containerEmpty, 0, 1);
    BITS(abilityTimingDisplay, abilityTimingDisplay, 0, 1);
    BITS(weaponStatChange, weaponStatChange, 0, 1);
    BITS(armorStatChange, armorStatChange, 0, 1);
    FIELD(cursorMemory);
    FIELD(menuFlags);
    FIELD(slotState);
    FIELD(information);
    FIELD(simpleMap);
    FIELD(monoSound);
    FIELD(vibrationOn);
    FIELD(mappedChainAbilities);
    FIELD(mappedDefenseAbilities);
    FIELD(key);
    RANGE(cumulativeSaveCount, 0, 9999);
    RANGE(currentGameSaveCount, 0, 9999);
    FIELD(saveFileGeneration);
}

template <typename IO>
void fields(IO& io, vs_trialScore_t& record)
{
    BITS(time, time, 0, 16777215);
    BITS(round, round, 0, 127);
    BITS(difficulty, difficulty, 0, 1);
}

template <typename IO>
void fields(IO& io, vs_battle_range_t& record)
{
    FIELD(range);
    member(io, "rangeY", record, &vs_battle_range_t::rangeY);
    member(io, "rangeZ", record, &vs_battle_range_t::rangeZ);
    BITS(attackShape, attackShape, 0, 7);
    BITS(attackShapeAngle, attackShapeAngle, 0, 31);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryBlade& record)
{
    FIELD(id);
    FIELD(subId);
    FIELD(wepId);
    FIELD(category);
    FIELD(maxDp);
    FIELD(maxPp);
    FIELD(currentDp);
    FIELD(currentPp);
    FIELD(strength);
    FIELD(intelligence);
    FIELD(agility);
    FIELD(cost);
    BITS(damageType, damageType, 0, 3);
    BITS(costType, costType, 0, 7);
    FIELD(recoveryDelay);
    FIELD(range);
    FIELD(classes);
    FIELD(affinities);
    FIELD(material);
    FIELD(assembledWeaponIndex);
    FIELD(index);
}

template <typename IO>
void fields(IO& io, decltype(vs_main_artsStatus_t{}.kills)& record)
{
    FIELD(weaponCategories);
    FIELD(battleAbilitiesUnlocked);
    FIELD(total);
}

template <typename IO>
void fields(IO& io, vs_main_scoredata_t& record)
{
    FIELD(titles);
    FIELD(enemyKills);
    FIELD(weaponAttacks);
    FIELD(bossTimeTrialScores);
    FIELD(maxChain);
    FIELD(clearCount);
    FIELD(completionTimeMinutes);
    FIELD(mapCompletion);
    FIELD(openedChestCount);
    FIELD(enemyKillFlags);
    FIELD(streakScore);
    FIELD(miscScore);
    FIELD(killStreakEnemyClass);
    FIELD(killStreakEnemyCount);
    FIELD(weaponKillStreakBladeCategory);
    FIELD(weaponKillStreak);
    FIELD(chainStreak);
    FIELD(healCount);
}

template <typename IO>
void fields(IO& io, vs_state_AshleyLimbSnapshot& record)
{
    FIELD(hp);
    FIELD(maxHp);
    FIELD(types);
    FIELD(affinities);
}

template <typename IO>
void fields(IO& io, vs_state_AshleyStatsSnapshot& record)
{
    FIELD(isPending);
    FIELD(currentHP);
    FIELD(maxHP);
    FIELD(currentMP);
    FIELD(maxMP);
    FIELD(strength);
    FIELD(totalStrength);
    FIELD(intelligence);
    FIELD(totalIntelligence);
    FIELD(agility);
    FIELD(totalAgility);
    FIELD(risk);
    FIELD(flags);
    FIELD(statuses);
    FIELD(statusTimers);
    FIELD(limbs);
    FIELD(weaponDrawn);
    FIELD(cameraPitch);
    FIELD(cameraDistance);
}

template <typename IO>
void fields(IO& io, vs_main_mapStatus_t& record)
{
    FIELD(roomFlags);
    FIELD(areaFlags);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryGrip& record)
{
    FIELD(id);
    FIELD(subId);
    FIELD(category);
    FIELD(gemSlots);
    FIELD(strength);
    FIELD(intelligence);
    FIELD(agility);
    FIELD(types);
    FIELD(assembledWeaponIndex);
    FIELD(index);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryGem& record)
{
    FIELD(id);
    FIELD(subId);
    FIELD(gemEffects);
    FIELD(strength);
    FIELD(intelligence);
    FIELD(agility);
    FIELD(classes);
    FIELD(affinities);
    FIELD(setItemIndex);
    FIELD(index);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryWeapon& record)
{
    FIELD(index);
    FIELD(blade);
    FIELD(grip);
    FIELD(isEquipped);
    FIELD(gems);
    FIELD(name);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryArmor& record)
{
    FIELD(id);
    FIELD(subId);
    FIELD(wepId);
    FIELD(category);
    FIELD(maxDp);
    FIELD(maxPp);
    FIELD(currentDp);
    FIELD(currentPp);
    FIELD(gemSlots);
    FIELD(strength);
    FIELD(intelligence);
    FIELD(agility);
    FIELD(types);
    FIELD(classes);
    FIELD(affinities);
    FIELD(material);
    FIELD(limb);
    FIELD(index);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryShield& record)
{
    FIELD(index);
    FIELD(isEquipped);
    FIELD(base);
    FIELD(gems);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryMisc& record)
{
    FIELD(id);
    FIELD(count);
    FIELD(index);
}

template <typename IO>
void fields(IO& io, vs_main_inventory_t& record)
{
    FIELD(weapons);
    FIELD(shields);
    FIELD(blades);
    FIELD(grips);
    FIELD(armor);
    FIELD(gems);
    FIELD(misc);
}

template <typename IO>
void fields(IO& io, vs_main_inventoryIndices_t& record)
{
    FIELD(weapons);
    FIELD(blades);
    FIELD(grips);
    FIELD(shields);
    FIELD(armor);
    FIELD(gems);
    FIELD(misc);
}

template <typename IO>
void fields(IO& io, vs_menu_cardContainer& record)
{
    FIELD(weapons);
    FIELD(shields);
    FIELD(blades);
    FIELD(grips);
    FIELD(armor);
    FIELD(gems);
    FIELD(misc);
}

template <typename IO>
void fields(IO& io, vs_main_artsStatus_t& record)
{
    FIELD(artsLearned);
    FIELD(kills);
}

template <typename IO>
void fields(IO& io, pc_saved_enemy& record)
{
    FIELD(spawnSlot);
    FIELD(hidden);
    FIELD(aiFlags);
    FIELD(currentHp);
    FIELD(maxHp);
    FIELD(currentMp);
    FIELD(maxMp);
    FIELD(strength);
    FIELD(intelligence);
    FIELD(agility);
    FIELD(limbHp);
    FIELD(statuses);
    FIELD(tileX);
    FIELD(surface);
    FIELD(tileZ);
    FIELD(facing);
}

template <typename IO>
void fields(IO& io, pc_saved_room& record)
{
    FIELD(recency);
    FIELD(zone);
    FIELD(room);
    RANGE(nextSlot, 0, 7);
    FIELD(actors);
}

template <typename IO>
void fields(IO& io, pc_saved_location& record)
{
    FIELD(zone);
    FIELD(room);
    FIELD(doorId);
    RANGE(tileX, 0, 31);
    RANGE(tileZ, 0, 31);
    RANGE(floorLayer, 0, 7);
    RANGE(entrySurface, 0, 7);
    RANGE(entryTileX, 0, 31);
    RANGE(entryTileZ, 0, 31);
    RANGE(entryFacing, 0, 3);
    FIELD(requiredFlagValue);
    RANGE(hasEntryStep, 0, 1);
    RANGE(walksIn, 0, 1);
    RANGE(scene, 0, 1023);
}

template <typename IO>
void fields(IO& io, pc_saved_place& record)
{
    RANGE(kind, PC_SAVE_PLACE_POINT, PC_SAVE_PLACE_ROOM);
    FIELD(zone);
    FIELD(room);
    RANGE(facing, 0, 4095);
}

/* One entry a part, a door and a spawn line, in the order of their numbers. */
template <typename IO>
void fields(IO& io, pc_saved_room_state& record)
{
    auto list = [&](const char* name, unsigned char& count, int limit, const char* numberName, const char* stateName, unsigned char* states) {
        io.field(name, [&](auto& array) {
            int entries = count;
            array.array(entries, limit, [&](auto& entry, int index) {
                int number = index;
                entry.field(numberName, [&](auto& child) { child.number(number, index, index); });
                entry.field(stateName, [&](auto& child) { child.number(states[index], 0, 1); });
            });
            count = static_cast<unsigned char>(entries);
        });
    };
    FIELD(zone);
    FIELD(room);
    list("parts", record.partCount, PC_SAVE_ROOM_PARTS, "part", "shown", record.partShown);
    list("doors", record.doorCount, PC_SAVE_ROOM_DOORS, "door", "open", record.doorOpen);
    list("spawns", record.spawnCount, PC_SAVE_ROOM_SPAWNS, "line", "standing", record.spawnStanding);
}

template <typename IO>
void fields(IO& io, pc_saved_card_art& record)
{
    FIELD(titleGlyphs);
    FIELD(iconPalette);
    FIELD(iconPixels);
}

template <typename IO>
void fields(IO& io, pc_saved_file_identity& record)
{
    FIELD(slotState);
    FIELD(key);
    FIELD(generation);
    RANGE(cumulativeSaveCount, 0, 9999);
}

/* What every version has. */
template <typename IO>
void stateFields(IO& io, pc_game_save& record)
{
    FIELD(fileIdentity);
    FIELD(playTime);
    // The file menu draws a fallback icon for IDs outside its first 48.
    // Container-only saves can use those IDs.
    FIELD(saveLocation);
    RANGE(mapCompletion, 0, 100);
    FIELD(scriptFlags);
    FIELD(learnedActions);
    FIELD(visits);
    FIELD(settings);
    FIELD(ashley);
    FIELD(inventory);
    FIELD(inventoryIndices);
    FIELD(location);
    FIELD(score);
    RANGE(roomCacheSlot, 0, 3);
    FIELD(roomCache);
    FIELD(arts);
    FIELD(container);
    FIELD(cardArt);
}

template <typename IO>
void fields(IO& io, pc_game_save& record)
{
    stateFields(io, record);
    FIELD(place);
    FIELD(roomState);
}

/* Version 1 had no place, version 2 no room state. */
template <int Version>
struct OldState {
    pc_game_save state;
};

template <typename IO, int Version>
void fields(IO& io, OldState<Version>& old)
{
    auto& record = old.state;
    stateFields(io, record);
    if constexpr (Version == 2)
        FIELD(place);
}


/* The resident container uses one array per category with 1-based
 * references in display order. Its record buffers are the game's typed
 * items. V1 writes each item and attachment as a named field. */
template <typename Item, typename IO>
void wideItem(IO& io, pc_store_item& item, int category)
{
    static_assert(sizeof(Item) <= PC_STORE_REC);
    Item record{};
    if constexpr (std::is_same_v<IO, Writer>)
        std::memcpy(&record, item.rec, sizeof record);
    io.field("item", [&](auto& child) { child.data(record); });
    auto reference = [&](const char* name, int& index) {
        io.field(name, [&](auto& child) { child.number(index, 0, PC_CTR_CAP_MAX); });
    };
    switch (category) {
    case itemCategoryWeapon:
        reference("blade", item.ref[0]);
        reference("grip", item.ref[1]);
        reference("firstGem", item.ref[2]);
        reference("secondGem", item.ref[3]);
        reference("thirdGem", item.ref[4]);
        break;
    case itemCategoryShield:
        reference("firstGem", item.ref[0]);
        reference("secondGem", item.ref[1]);
        reference("thirdGem", item.ref[2]);
        break;
    case itemCategoryBlade:
    case itemCategoryGrip:
        reference("weapon", item.parent);
        break;
    case itemCategoryGem:
        reference("parent", item.parent);
        io.field("inShield", [&](auto& child) { child.number(item.parent_shield, 0, 1); });
        break;
    default:
        break;
    }
    if constexpr (std::is_same_v<IO, Reader>)
        std::memcpy(item.rec, &record, sizeof record);
}

template <typename Item, typename IO>
void wideCategory(IO& io, const char* name, pc_store& store, int category)
{
    io.field(name, [&](auto& array) {
        array.array(store.count[category], PC_CTR_CAP_MAX, [&](auto& entry, int index) {
            wideItem<Item>(entry, store.item[category][index], category);
        });
    });
}

template <typename IO>
void fields(IO& io, pc_store& store)
{
    io.field("available", [&](auto& child) { child.number(store.valid, 0, 1); });
    wideCategory<vs_main_inventoryWeapon>(io, "weapons", store, itemCategoryWeapon);
    wideCategory<vs_main_inventoryBlade>(io, "blades", store, itemCategoryBlade);
    wideCategory<vs_main_inventoryGrip>(io, "grips", store, itemCategoryGrip);
    wideCategory<vs_main_inventoryShield>(io, "shields", store, itemCategoryShield);
    wideCategory<vs_main_inventoryArmor>(io, "armor", store, itemCategoryArmor);
    wideCategory<vs_main_inventoryGem>(io, "gems", store, itemCategoryGem);
    wideCategory<vs_main_inventoryMisc>(io, "misc", store, itemCategoryMisc);
}

template <size_t N>
bool validIndices(const unsigned char (&indices)[N])
{
    for (auto index : indices)
        if (index > N)
            return false;
    return true;
}

/* Whether the parts, doors and spawn lines a save lists are as many as the disc's room has. */
static bool roomHas(const pc_saved_room_state& saved)
{
    for (int i = 0; i < pc_rooms_count(); ++i) {
        const pc_room_info* room = pc_rooms_get(i);
        if (room->zone == saved.zone && room->room == saved.room)
            return room->parts == saved.partCount && room->inner_doors == saved.doorCount && room->spawns == saved.spawnCount;
    }
    return false;
}

static const char* invalidState(const pc_game_save& state)
{
    const auto& bag = state.inventory;
    const auto& order = state.inventoryIndices;
    if (state.fileIdentity.slotState < 3 || state.settings.slotState < 3)
        return "save identity";
    if (state.place.zone != state.location.zone || state.place.room != state.location.room)
        return "place room";
    if ((state.place.kind == PC_SAVE_PLACE_POINT) != (state.saveLocation != 0))
        return "place kind";
    if (state.roomState.zone != state.place.zone || state.roomState.room != state.place.room)
        return "room state of another room";
    if (state.place.kind != PC_SAVE_PLACE_ROOM && (state.roomState.partCount || state.roomState.doorCount || state.roomState.spawnCount))
        return "room state of a save point";
    if ((state.roomState.doorCount || state.roomState.spawnCount) && !state.roomState.partCount)
        return "room state without parts";
    if (state.roomState.partCount && !roomHas(state.roomState))
        return "room state: not the room's parts, doors and spawns";
    if (!validIndices(order.weapons) || !validIndices(order.blades) || !validIndices(order.grips)
        || !validIndices(order.shields) || !validIndices(order.armor) || !validIndices(order.gems)
        || !validIndices(order.misc))
        return "inventory display order";
    for (const auto& weapon : bag.weapons) {
        if (weapon.blade > std::size(bag.blades) || weapon.grip > std::size(bag.grips))
            return "weapon component";
        for (int socket = 0; socket < 3; ++socket)
            if (weapon.gems[socket] > std::size(bag.gems))
                return "weapon gem";
    }
    for (const auto& shield : bag.shields)
        for (int socket = 0; socket < 3; ++socket)
            if (shield.gems[socket] > std::size(bag.gems))
                return "shield gem";
    for (const auto& blade : bag.blades)
        if (blade.assembledWeaponIndex > std::size(bag.weapons))
            return "blade parent";
    for (const auto& grip : bag.grips)
        if (grip.assembledWeaponIndex > std::size(bag.weapons))
            return "grip parent";
    for (const auto& gem : bag.gems)
        if (static_cast<unsigned>(gem.setItemIndex & ~gemTargetShield)
            > ((gem.setItemIndex & gemTargetShield) ? std::size(bag.shields) : std::size(bag.weapons)))
            return "gem parent";
    return nullptr;
}

static bool validStorage(const pc_store& store)
{
    const int* count = store.count;
    for (int category = 0; category < PC_STORE_CATEGORIES; ++category)
        if (count[category] < 0 || count[category] > PC_CTR_CAP_MAX || (!store.valid && count[category]))
            return false;
    for (int i = 0; i < count[itemCategoryWeapon]; ++i) {
        const auto& ref = store.item[itemCategoryWeapon][i].ref;
        if (ref[0] > count[itemCategoryBlade] || ref[1] > count[itemCategoryGrip]
            || ref[2] > count[itemCategoryGem] || ref[3] > count[itemCategoryGem] || ref[4] > count[itemCategoryGem])
            return false;
    }
    for (int i = 0; i < count[itemCategoryShield]; ++i) {
        const auto& ref = store.item[itemCategoryShield][i].ref;
        if (ref[0] > count[itemCategoryGem] || ref[1] > count[itemCategoryGem] || ref[2] > count[itemCategoryGem])
            return false;
    }
    for (int category : {itemCategoryBlade, itemCategoryGrip})
        for (int i = 0; i < count[category]; ++i)
            if (store.item[category][i].parent > count[itemCategoryWeapon])
                return false;
    for (int i = 0; i < count[itemCategoryGem]; ++i) {
        const auto& gem = store.item[itemCategoryGem][i];
        if (gem.parent > count[gem.parent_shield ? itemCategoryShield : itemCategoryWeapon])
            return false;
    }
    return true;
}

template <typename T>
void Reader::data(T& result)
{
    if constexpr (std::is_integral_v<T>) {
        number(result);
    } else {
        if (value.type != Value::Object) {
            ok = false;
            return;
        }
        fields(*this, result);
        ok = ok && read == value.fields.size();
    }
}

template <typename T>
void Writer::data(T& value)
{
    if constexpr (std::is_integral_v<T>) {
        number(value);
    } else {
        text += '{';
        fields(*this, value);
        text += '}';
    }
}

} // namespace

extern "C" enum pc_game_save_result pc_game_save_decode_storage(
    const void* json, size_t size, pc_game_save* save, pc_store* storage)
{
    if (!json || !size || size > PC_GAME_SAVE_LIMIT)
        return PC_GAME_SAVE_INVALID;
    Value root;
    if (!Parser(std::string_view(static_cast<const char*>(json), size)).parse(root) || root.type != Value::Object)
        return PC_GAME_SAVE_INVALID;
    Reader reader{root};
    int version;
    reader.field("version", [&](Reader& field) { field.number(version, 1); });
    if (!reader.ok)
        return PC_GAME_SAVE_INVALID;
    if (version > PC_GAME_SAVE_VERSION)
        return PC_GAME_SAVE_VERSION_UNSUPPORTED;
    pc_game_save staged{};
    if (version == 1) {
        OldState<1> first{};
        reader.field("state", [&](Reader& field) { field.data(first); });
        staged = first.state;
        pc_game_save_place_from_location(&staged);
    } else if (version == 2) {
        OldState<2> second{};
        reader.field("state", [&](Reader& field) { field.data(second); });
        staged = second.state;
        pc_game_save_no_room_state(&staged);
    } else {
        reader.field("state", [&](Reader& field) { field.data(staged); });
    }
    auto stagedStorage = std::make_unique<pc_store>();
    reader.field("storage", [&](Reader& field) { field.data(*stagedStorage); });
    /* "picture" is optional: saves from before it have none. A version this build does not know is no picture. */
    for (const auto& entry : root.fields) {
        if (!reader.ok || entry.first != "picture")
            continue;
        ++reader.read;
        Reader picture{entry.second};
        int pictureVersion = 0, width = 0, height = 0;
        if (entry.second.type != Value::Object)
            return PC_GAME_SAVE_INVALID;
        picture.field("version", [&](Reader& field) { field.number(pictureVersion, 0, 1 << 20); });
        if (picture.ok && pictureVersion == PC_SAVE_PICTURE_VERSION) {
            picture.field("width", [&](Reader& field) { field.number(width, 1, 16384); });
            picture.field("height", [&](Reader& field) { field.number(height, 1, 16384); });
            if (picture.ok)
                staged.picture = { 1, static_cast<unsigned short>(width), static_cast<unsigned short>(height) };
        } else if (!picture.ok) {
            return PC_GAME_SAVE_INVALID;
        }
    }
    if (!reader.ok || reader.read != root.fields.size() || !validStorage(*stagedStorage))
        return PC_GAME_SAVE_INVALID;
    if (const char* invalid = invalidState(staged)) {
        std::fprintf(stderr, "[save] refused: %s\n", invalid);
        return PC_GAME_SAVE_INVALID;
    }
    if (storage)
        *storage = *stagedStorage;
    if (save)
        *save = staged;
    return PC_GAME_SAVE_OK;
}

extern "C" int pc_game_save_encode_storage(
    const pc_game_save* save, const pc_store* storage, unsigned char** json, size_t* size)
{
    pc_game_save staged = *save;
    auto stagedStorage = std::make_unique<pc_store>();
    if (storage)
        *stagedStorage = *storage;
    if (const char* invalid = invalidState(staged)) {
        std::fprintf(stderr, "[save] invalid %s in captured state\n", invalid);
        return -1;
    }
    if (!validStorage(*stagedStorage)) {
        std::fprintf(stderr, "[save] out-of-range reference in captured storage\n");
        return -1;
    }
    std::string text = "{";
    Writer writer{text};
    writer.field("version", [](Writer& field) { field.number(PC_GAME_SAVE_VERSION, 1, PC_GAME_SAVE_VERSION); });
    writer.field("state", [&](Writer& field) { field.data(staged); });
    writer.field("storage", [&](Writer& field) { field.data(*stagedStorage); });
    if (staged.picture.present)
        writer.field("picture", [&](Writer& field) {
            field.text += '{';
            Writer body{field.text};
            body.field("version", [](Writer& v) { v.number(PC_SAVE_PICTURE_VERSION, 1, PC_SAVE_PICTURE_VERSION); });
            body.field("width", [&](Writer& v) { v.number(staged.picture.width, 1, 16384); });
            body.field("height", [&](Writer& v) { v.number(staged.picture.height, 1, 16384); });
            field.ok = body.ok;
            field.text += '}';
        });
    text += "}\n";
    if (!writer.ok || text.size() > PC_GAME_SAVE_LIMIT)
        return -1;
    auto* data = static_cast<unsigned char*>(std::malloc(text.size() + 1));
    if (!data)
        return -1;
    std::memcpy(data, text.c_str(), text.size() + 1);
    *json = data;
    *size = text.size();
    return 0;
}
