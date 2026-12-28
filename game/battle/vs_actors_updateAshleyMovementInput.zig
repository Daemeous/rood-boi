//! The battle camera's stick, d-pad and angle input (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

const AnalogMove = *const fn (*c_int, *c_int, *c_int, c_int) callconv(.c) c_int;
const AnalogIdle = *const fn () callconv(.c) void;

/// The run speed (the stat in whole units, as the request's 12-bit fixed point) at `frac` of 4096 of it: the run itself at 4096.
fn runSpeed(stat: anytype, frac: c_int) c_int {
    const full: c_int = @as(c_int, stat) *% 4096;
    if (frac >= 4096) return full;
    return @intCast(@divTrunc(@as(i64, full) * frac, 4096));
}

/// orig: vs_actors_updateAshleyMovementInput (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Reads the camera input and steers the camera by the stick, the d-pad or the buttons.
pub fn vs_actors_updateAshleyMovementInput() callconv(.c) c_int {
    var unksp10: v.func_800A1108_t = undefined;
    _ = c.vs_actors_actorPlacement(0, &unksp10);
    c.vs_field_updateCameraTileConstraint(0, @ptrCast(&unksp10));
    const temp_s0 = psx.get(v.g.vs_battle_characterState().*.?.stats);
    const temp_s1: c_uint = c.vs_actors_actorStateFlags(0);

    const step = v.g.vs_battle_screenTransitionStep().*;
    if ((step -% 1) < 2 or step == 4) {
        if (psx.getBits(&v.g.vs_field_pendingDestinationDoor().entryWord.entry, "walksIn") != 0) {
            c.vs_actors_setDirectMovement(
                0,
                @as(c_int, psx.getBits(v.g.vs_field_pendingDestinationDoor(), "entryFacing")) << 10,
                @divTrunc(@as(c_int, temp_s0.?.walkSpeed) *% 4096, 2),
            );
        } else {
            c.vs_actors_setDirectMovement(0, 0, 0);
        }
        if (psx.weak(AnalogIdle, "pc_analog_move_idle")) |idle| idle();
    } else {
        c.vs_field_updateCameraOrbitInput();

        const pad = v.g.vs_actors_ashleyMoveInput();
        pad[3] = 0;
        pad[1] = 0;

        if (v.g.vs_main_padInput()[0].analog != 0) {
            const port = &v.g.vs_main_padInput()[0];
            var temp_a1: c_int = @as(c_int, port.rStickX) -% 128;
            var temp_a0: c_int = @as(c_int, port.rStickY) -% 128;

            if (psx.conv(c_uint, @as(c_int, port.rStickX) -% 64) > 128 or temp_a0 < -64 or temp_a0 > 64) {
                if (temp_a1 > 64) {
                    temp_a1 -%= 64;
                } else if (temp_a1 < -64) {
                    temp_a1 +%= 64;
                } else {
                    temp_a1 = 0;
                }

                if (temp_a0 > 64) {
                    temp_a0 -%= 64;
                } else if (temp_a0 < -64) {
                    temp_a0 +%= 64;
                } else {
                    temp_a0 = 0;
                }
                pad[3] = 0;
                pad[1] = 0 -% temp_a1;
                pad[3] = temp_a0;
            }
        }

        if (pad[1] == 0 and pad[3] == 0) {
            if ((v.g.vs_main_buttonsPreviousState().* & btn.down) != 0) {
                pad[1] = 0;
                pad[3] = 16;
            }
            if ((v.g.vs_main_buttonsPreviousState().* & btn.up) != 0) {
                pad[1] +%= 0;
                pad[3] -%= 16;
            }
            if ((v.g.vs_main_buttonsPreviousState().* & btn.left) != 0) {
                pad[3] +%= 0;
                pad[1] +%= 16;
            }
            if ((v.g.vs_main_buttonsPreviousState().* & btn.right) != 0) {
                pad[3] +%= 0;
                pad[1] -%= 16;
            }
        }

        // PC: the left stick's own heading and pace (pc/src/analog_move.c, the setting analog_move, on by default: a gamepad's stick).
        var analog_walk = false; // the walking pace: the one R2 held gives (stats unk31); the D-pad's own is the run
        var analog_frac: c_int = 4096; // a continuous pace: the share of the run speed, 4096 the run itself
        if (psx.weak(AnalogMove, "pc_analog_move_get")) |analog| {
            var ax: c_int = 0;
            var az: c_int = 0;
            var frac: c_int = 4096;
            if (analog(&ax, &az, &frac, @intFromBool(pad[1] != 0 or pad[3] != 0)) != 0) {
                pad[1] = psx.conv(@TypeOf(pad[1]), ax);
                pad[3] = psx.conv(@TypeOf(pad[3]), az);
                analog_walk = frac < 0;
                if (frac >= 0) analog_frac = frac;
            }
        }

        const cam = v.g.vs_battle_cameraCurrentSpherical();
        if (cam.values.distance > 2304) {
            cam.values.distance = 2304;
        } else if (cam.values.distance < 1536) {
            cam.values.distance = 1536;
        }

        if (pad[1] != 0 or pad[3] != 0) {
            // ratan2 is called once on every path of this block, with the same arguments.
            const angle: c_int = (fixed_angle.atan2Angle(pad[1], pad[3]) +% cam.values.yaw +% 2048) & 0xFFF;
            if ((temp_s1 & 0x80000) != 0) {
                c.vs_actors_setDirectMovement(0, angle, @as(c_int, temp_s0.?.walkSpeed) *% 4096);
            } else if ((v.g.vs_main_buttonsPreviousState().* & btn.r2) != 0 or analog_walk) {
                if ((v.g.vs_main_buttonsPressed().all & btn.square) != 0) {
                    c.vs_actors_beginActorJumpMovement(0, angle, @as(c_int, temp_s0.?.walkSpeed) *% 4096);
                } else {
                    c.vs_actors_setDirectMovement(0, angle, @as(c_int, temp_s0.?.walkSpeed) *% 4096);
                }
            } else if ((v.g.vs_main_buttonsPressed().all & btn.square) != 0) {
                c.vs_actors_beginActorJumpMovement(0, angle, runSpeed(temp_s0.?.runSpeed, analog_frac));
            } else {
                c.vs_actors_setDirectMovement(0, angle, runSpeed(temp_s0.?.runSpeed, analog_frac));
            }
        } else if ((temp_s1 & 0x80000) == 0 and (v.g.vs_main_buttonsPressed().all & btn.square) != 0) {
            c.vs_actors_beginActorJumpMovement(0, (fixed_angle.atan2Angle(0, 0) +% cam.values.yaw +% 2048) & 0xFFF, 0);
        } else {
            c.vs_actors_setDirectMovement(0, fixed_angle.atan2Angle(0, 0) & 0xFFF, 0);
        }
    }

    return 0;
}

const btn = @import("common").buttons;
