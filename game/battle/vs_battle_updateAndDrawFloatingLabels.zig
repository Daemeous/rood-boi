//! Floating battle labels: ticks them, draws the damage, status, chain and buff
//! labels, and removes the expired ones (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const gte = common.gte;
const v = @import("views_2842C");
const c = @import("c_2842C");

const SiteFn = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;
const MarkerCount = *const fn () callconv(.c) c_int;
const PlaceMarkers = *const fn (c_int, c_int) callconv(.c) void;

/// The packet cursor.
fn scratchPtr() ?*anyopaque {
    return common.scratch.get().nextPrim;
}

/// `*vs_battle_floatingLabels`: the label array's base.
fn labelBase() [*]v.D_800F1BAC_t {
    const raw: *align(2) anyopaque = @alignCast(v.g.vs_battle_floatingLabels().*.?);
    return @ptrCast(raw);
}

fn halfTick() c_int {
    return @divTrunc(v.g.vs_gametime_tickspeed().*, 2);
}

/// `label->frame += vs_gametime_tickspeed / 2`.
fn advance(label: *v.D_800F1BAC_t) void {
    label.frame = psx.conv(u8, @as(c_int, label.frame) +% halfTick());
}

/// The `waiting:` tail of the switch.
fn waiting(label: *v.D_800F1BAC_t) void {
    advance(label);
    if (label.frame >= 10) _ = c.vs_battle_advanceFloatingLabelQueue(psx.cptr(c.D_800F1BAC_t, label));
}

/// PC_HUD: the classic-draw site, with the scratchpad word read after the draw.
fn hudSite(kind: c_int, label: *v.D_800F1BAC_t, x: c_int, y: c_int, first: ?*anyopaque) void {
    if (psx.weak(SiteFn, "pc_classic_site")) |site| site(kind, label, x, y, first, scratchPtr());
}

const WorldFn = *const fn (c_int, c_int, c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) void;

/// The point in the world a label is placed over (an actor's anchor with the label's spread), for the host's presenter
/// (hud_bridge.c pc_hud_label_world: a host copy; nothing is written); `on` 0: this label has none.
fn labelWorld(on: c_int, actor: c_int, x: c_int, y: c_int, z: c_int, spread: [3]i16) void {
    if (psx.weak(WorldFn, "pc_hud_label_world")) |hook| hook(on, actor, x, y, z, spread[0], spread[1], spread[2]);
}

/// classic_hook.h PC_CLASSIC_SITE_ACTOR_WORD (a macro: not in `c`).
const site_actor_word: c_int = 13;

/// PC_ACTOR_WORD (2842C.c): a word over an actor for the classic layer, MISS
/// (vs_battle_drawLockedFloatingLabel) or the combat label (vs_battle_drawActorStatusLabel); which draw and its
/// inputs are copied before it runs, the site told after.
fn actorWord(miss: c_int, x: c_int, y: c_int, label: *v.D_800F1BAC_t) void {
    var word: c.pc_classic_actor_word = .{
        .label = label,
        .miss = miss,
        .age = label.frame,
        .index = label.value,
        .lowered = label.colorFlags & 1,
    };
    const first = scratchPtr();
    if (miss != 0) {
        _ = c.vs_battle_drawLockedFloatingLabel(x, y, psx.cptr(c.D_800F1BAC_t, label));
    } else {
        _ = c.vs_battle_drawActorStatusLabel(x, y, psx.cptr(c.D_800F1BAC_t, label));
    }
    if (psx.weak(SiteFn, "pc_classic_site")) |site| site(site_actor_word, &word, x, y, first, scratchPtr());
}

/// Place the submitted HUD items at the left menu edge.
fn placeLabel(first_marker: c_int) void {
    if (psx.weak(PlaceMarkers, "pc_frame_view_layer_markers")) |hook| {
        hook(first_marker, @as(c_int, c.PC_LAYER_MENU_LEFT));
    }
}

/// orig: vs_battle_updateAndDrawFloatingLabels (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Ticks the floating labels, draws each by kind and removes the expired ones.
pub fn vs_battle_updateAndDrawFloatingLabels() callconv(.c) void {
    if (v.g.vs_battle_abilityTimingCueFrames().* > 0) {
        v.g.vs_battle_abilityTimingCueFrames().* -%= 1;
        _ = c.vs_battle_drawAbilityTimingCue();
    }
    if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
        v.g.vs_battle_statusLabelStepTimer().* = psx.conv(i16, @as(c_int, v.g.vs_battle_statusLabelStepTimer().*) +% halfTick());
    }
    if (v.g.vs_battle_statusLabelStepTimer().* > 20) {
        const base = labelBase();
        v.g.vs_battle_statusLabelStepTimer().* = 0;
        var i: c_int = 0;
        while (i < @as(c_int, v.g.vs_battle_floatingLabelCount().*)) : (i +%= 1) {
            const label = &base[@intCast(i)];
            if (label.key.u8[0] == 6) {
                label.queueDelay -%= 1;
                if (label.queueDelay == -1) {
                    var p: c_int = 0;
                    while (p < i) : (p +%= 1) {
                        const other = &labelBase()[@intCast(p)];
                        if (other.key.u8[0] == 6) {
                            other.scaleY = psx.conv(i16, @as(c_int, other.scaleY) +% 10);
                        }
                    }
                }
            }
        }
    }

    var removed: c_int = 0;
    const base = labelBase();
    v.g.vs_battle_placedLabelCount().* = 0;
    var i: c_int = 0;
    while (i < @as(c_int, v.g.vs_battle_floatingLabelCount().*)) : (i +%= 1) {
        const label = &base[@intCast(i)];
        if (label.key.u8[0] == 0) continue;

        var position: c.SVECTOR = std.mem.zeroes(c.SVECTOR);
        var screen: [2]i16 align(4) = .{ 0, 0 };
        var visible: c_int = 0;
        labelWorld(0, 0, 0, 0, 0, .{ 0, 0, 0 });

        remove: {
            if (label.key.u8[0] < 3) {
                const actor: c_int = label.key.u8[1];
                if (c.vs_actors_anchorPoint(actor, 0xFB, &position, 0) != 0) break :remove;
                if (position.vy > 0) position.vy = 0;
                const spread = [3]i16{ label.positionX, label.positionY, label.positionZ };
                position.vx +%= spread[0];
                position.vy +%= spread[1];
                position.vz +%= spread[2];
                labelWorld(1, actor, position.vx, position.vy, position.vz, spread);
                v.g.pc_gte_anchored().* +%= 1;
                const frame = gte.frame();
                const projected = gte.project(&frame, &position);
                @as(*align(1) c_int, @ptrCast(&screen)).* = projected.sxy;
                visible = @intCast(projected.otz);
                v.g.pc_gte_anchored().* -%= 1;
                if (screen[0] < 32) screen[0] = 32;
                if (screen[0] > 288) screen[0] = 288;
                if (screen[1] < 40) screen[1] = 40;
                if (screen[1] > 200) screen[1] = 200;
            } else if (label.key.u8[0] == 3) {
                v.g.pc_gte_anchored().* +%= 1;
                const frame = gte.frame();
                const projected = gte.project(&frame, label);
                @as(*align(1) c_int, @ptrCast(&screen)).* = projected.sxy;
                visible = @intCast(projected.otz);
                v.g.pc_gte_anchored().* -%= 1;
            } else {
                visible = 1;
            }
            if (visible <= 0) break :remove;

            sw: switch (label.key.u8[0]) {
                1 => {
                    if (label.queueDelay <= 0) {
                        label.colorFlags &= 0x7F;
                        screen[1] = psx.conv(i16, @as(c_int, screen[1]) +% 8);
                        _ = c.vs_battle_placeActorValueLabel(&screen, psx.cptr(c.D_800F1BAC_t, label));
                        if (label.colorFlags == 2) {
                            actorWord(1, @as(c_int, screen[0]), @as(c_int, screen[1]), label);
                        } else {
                            const first = scratchPtr();
                            _ = c.vs_battle_drawActorValueLabel(@as(c_int, screen[0]), @as(c_int, screen[1]), psx.cptr(c.D_800F1BAC_t, label));
                            hudSite(@as(c_int, c.PC_HUD_DAMAGE), label, @as(c_int, screen[0]), @as(c_int, screen[1]), first);
                        }
                        advance(label);
                        if (label.frame >= 10) label.queueDelay = -1;
                        if (label.frame < 31) break :sw;
                        break :remove;
                    }
                    screen[1] = psx.conv(i16, @as(c_int, screen[1]) +% 8);
                    _ = c.vs_battle_placeActorValueLabel(&screen, psx.cptr(c.D_800F1BAC_t, label));
                    if ((label.colorFlags & 0x80) != 0) {
                        label.colorFlags &= 0x7F;
                        _ = c.vs_battle_advanceFloatingLabelQueue(psx.cptr(c.D_800F1BAC_t, label));
                        break :sw;
                    }
                    waiting(label);
                },
                2 => {
                    if (label.queueDelay > 0) {
                        waiting(label);
                        break :sw;
                    }
                    screen[1] = psx.conv(i16, @as(c_int, screen[1]) -% @as(c_int, label.displayTextLen));
                    if (label.key.u8[1] != 0 or v.g.vs_battle_ashleyStatusLabelsSuppressed().* == 0) {
                        if (label.colorFlags == 2) {
                            actorWord(1, @as(c_int, screen[0]), @as(c_int, screen[1]), label);
                        } else {
                            actorWord(0, @as(c_int, screen[0]), @as(c_int, screen[1]), label);
                        }
                    }
                    advance(label);
                    if (label.frame >= 10) label.queueDelay = -1;
                    if (label.frame >= 31) {
                        label.key.u8[0] = 0;
                        removed +%= 1;
                    }
                },
                3 => {
                    actorWord(1, @as(c_int, screen[0]), @as(c_int, screen[1]), label);
                    advance(label);
                    if (label.frame >= 31) {
                        label.key.u8[0] = 0;
                        removed +%= 1;
                    }
                },
                4 => {
                    const first = scratchPtr();
                    const first_marker = if (psx.weak(MarkerCount, "pc_frame_marker_count")) |count| count() else -1;
                    _ = c.vs_battle_drawAbilityTimingResult(44, 48, psx.cptr(c.D_800F1BAC_t, label));
                    placeLabel(first_marker);
                    hudSite(@as(c_int, c.PC_HUD_STATUS), label, 44, 48, first);
                    advance(label);
                    if (label.frame >= 46) {
                        label.key.u8[0] = 0;
                        removed +%= 1;
                    }
                },
                5 => {
                    const first = scratchPtr();
                    const first_marker = if (psx.weak(MarkerCount, "pc_frame_marker_count")) |count| count() else -1;
                    _ = c.vs_battle_drawChainCount(44, 64, psx.cptr(c.D_800F1BAC_t, label));
                    placeLabel(first_marker);
                    hudSite(@as(c_int, c.PC_HUD_CHAIN), label, 44, 64, first);
                    advance(label);
                    if (label.frame >= 91) {
                        label.key.u8[0] = 0;
                        removed +%= 1;
                    }
                },
                6 => {
                    if (label.queueDelay >= 0) break :sw;
                    const first = scratchPtr();
                    const first_marker = if (psx.weak(MarkerCount, "pc_frame_marker_count")) |count| count() else -1;
                    _ = c.vs_battle_drawEquipmentStatChange(8, 172, psx.cptr(c.D_800F1BAC_t, label));
                    placeLabel(first_marker);
                    hudSite(@as(c_int, c.PC_HUD_BUFF), label, 8, 172, first);
                    if (v.g.vs_field_areRoomUpdatesPaused().* != 0) break :sw;
                    advance(label);
                    if (label.frame >= 61) {
                        label.key.u8[0] = 0;
                        removed +%= 1;
                    }
                },
                0, 7 => {},
                else => {},
            }
            continue;
        }
        label.key.u8[0] = 0;
        removed +%= 1;
    }
    if (removed > 0) _ = c.vs_battle_compactFloatingLabels(removed);
}
