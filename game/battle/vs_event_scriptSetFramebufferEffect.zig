//! Script opcodes 185-237 and 191: camera, fade, colour and screen-effect commands
//! (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetFramebufferEffect (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Runs the camera, fade, colour or screen-effect opcode at script; returns 1 while a timed effect in progress blocks it.
pub fn vs_event_scriptSetFramebufferEffect(script: [*c]u8, _: c_short) callconv(.c) c_int {
    // uninitialised in the original: the callees copy the whole struct, but only the fields written here are read.
    var values: v.vs_render_FramebufferEffectTranslation = .{ .x = 0, .y = 0, .reserved08 = 0, .reserved0c = 0 };
    var color: v.P_CODE = .{ .r0 = 0, .g0 = 0, .b0 = 0, .code = 0 };

    switch (script[0]) {
        185 => {
            c.vs_render_setFramebufferEffectDepth(psx.conv(c_uint, c.vs_battle_getShort(script + 1)));
            return 0;
        },
        186 => {
            c.vs_render_setFramebufferEffectPreviousFrame(@as(c_int, script[1]));
            return 0;
        },
        228 => {
            v.g.vs_event_camera().*.?.screenScale.durationFrames = @as(i16, script[4]);
            if (v.g.vs_event_camera().*.?.screenScale.durationFrames == 0) {
                values.x = @as(c_int, script[1]) << 7;
                values.y = @as(c_int, script[2]) << 7;
                c.vs_render_setFramebufferEffectScale(psx.cptr(c.vs_render_FramebufferEffectTranslation, &values));
            } else {
                v.g.vs_event_camera().*.?.screenScale.elapsedFrames = 0;
                c.vs_render_readFramebufferEffectScale(&values.x);
                const st = v.g.vs_event_camera().*.?;
                st.screenScale.startValue0 = psx.conv(i16, values.x);
                st.screenScale.deltaValue0 = psx.conv(i16, (@as(c_int, script[1]) << 7) -% @as(c_int, st.screenScale.startValue0));
                st.screenScale.startValue1 = psx.conv(i16, values.y);
                st.screenScale.deltaValue1 = psx.conv(i16, (@as(c_int, script[2]) << 7) -% @as(c_int, st.screenScale.startValue1));
                st.screenScale.easingMode = script[3];
            }
            return 0;
        },
        229 => {
            v.g.vs_event_camera().*.?.screenTint.durationFrames = @as(i16, script[5]);
            if (v.g.vs_event_camera().*.?.screenTint.durationFrames == 0) {
                color.r0 = script[1];
                color.g0 = script[2];
                color.b0 = script[3];
                c.vs_render_setFramebufferEffectTint(psx.cptr(c.P_CODE, &color));
            } else {
                v.g.vs_event_camera().*.?.screenTint.elapsedFrames = 0;
                c.vs_render_readFramebufferEffectTint(psx.cptr(c.P_CODE, &color));
                const st = v.g.vs_event_camera().*.?;
                st.screenTint.startValue0 = @as(i16, color.r0);
                st.screenTint.deltaValue0 = psx.conv(i16, @as(c_int, script[1]) -% @as(c_int, st.screenTint.startValue0));
                st.screenTint.startValue1 = @as(i16, color.g0);
                st.screenTint.deltaValue1 = psx.conv(i16, @as(c_int, script[2]) -% @as(c_int, st.screenTint.startValue1));
                st.screenTint.startValue2 = @as(i16, color.b0);
                st.screenTint.deltaValue2 = psx.conv(i16, @as(c_int, script[3]) -% @as(c_int, st.screenTint.startValue2));
                st.screenTint.easingMode = script[4];
            }
            return 0;
        },
        230 => {
            v.g.vs_event_camera().*.?.screenTranslation.durationFrames = @as(i16, script[4]);
            if (v.g.vs_event_camera().*.?.screenTranslation.durationFrames == 0) {
                values.x = psx.conv(c_int, psx.conv(i8, script[1]));
                values.y = psx.conv(c_int, psx.conv(i8, script[2]));
                c.vs_render_setFramebufferEffectOffset(psx.cptr(c.vs_render_FramebufferEffectTranslation, &values));
            } else {
                v.g.vs_event_camera().*.?.screenTranslation.elapsedFrames = 0;
                c.vs_render_readFramebufferEffectOffset(psx.cptr(c.vs_render_FramebufferEffectTranslation, &values));
                const st = v.g.vs_event_camera().*.?;
                st.screenTranslation.startValue0 = psx.conv(i16, values.x);
                st.screenTranslation.deltaValue0 = psx.conv(i16, @as(c_int, psx.conv(i8, script[1])) -% @as(c_int, st.screenTranslation.startValue0));
                st.screenTranslation.startValue1 = psx.conv(i16, values.y);
                st.screenTranslation.deltaValue1 = psx.conv(i16, @as(c_int, psx.conv(i8, script[2])) -% @as(c_int, st.screenTranslation.startValue1));
                st.screenTranslation.easingMode = script[3];
            }
            return 0;
        },
        231 => {
            c.vs_render_setFramebufferEffectBlendMode(@as(c_int, script[1]));
            return 0;
        },
        237 => {
            if (v.g.vs_event_camera().*.?.screenEffectTween.durationFrames > 0) {
                return 1;
            }
            v.g.vs_event_camera().*.?.screenEffectTween.durationFrames = @as(i16, script[4]);
            if (v.g.vs_event_camera().*.?.screenEffectTween.durationFrames == 0) {
                const effectValue: i16 = psx.conv(i16, @as(c_int, script[1]) << 6);
                const st = v.g.vs_event_camera().*.?;
                st.screenEffectTween.currentValue0 = effectValue;
                st.screenEffectTween.currentValue1 = @as(i16, psx.conv(i8, script[2]));
                // ROOD_PC: the screen-effect warp hook (vs_effects_setScreenLensDistortion on the PS1).
                c.pc_screff2_set_warp(@as(c_int, effectValue), @as(c_int, st.screenEffectTween.currentValue1));
            } else {
                const st = v.g.vs_event_camera().*.?;
                st.screenEffectTween.elapsedFrames = 0;
                st.screenEffectTween.startValue0 = st.screenEffectTween.currentValue0;
                st.screenEffectTween.deltaValue0 = psx.conv(i16, (@as(c_int, script[1]) << 6) -% @as(c_int, st.screenEffectTween.startValue0));
                st.screenEffectTween.startValue1 = st.screenEffectTween.currentValue1;
                st.screenEffectTween.deltaValue1 = psx.conv(i16, @as(c_int, psx.conv(i8, script[2])) -% @as(c_int, st.screenEffectTween.startValue1));
                st.screenEffectTween.easingMode = script[3];
            }
            return 0;
        },
        191 => {
            const mode: c_short = c.vs_battle_getShort(script + 1);
            if (mode == 0) {
                c.vs_render_setFramebufferEffectBlendMode(0);
                values.x = 0;
                values.y = 0;
                c.vs_render_setFramebufferEffectOffset(psx.cptr(c.vs_render_FramebufferEffectTranslation, &values));
                values.x = 4096;
                values.y = 4096;
                c.vs_render_setFramebufferEffectScale(psx.cptr(c.vs_render_FramebufferEffectTranslation, &values));
                color.r0 = 128;
                color.g0 = 128;
                color.b0 = 128;
                c.vs_render_setFramebufferEffectTint(psx.cptr(c.P_CODE, &color));
                c.vs_render_setFramebufferEffectDepth(0);
                c.vs_render_setFramebufferEffectPreviousFrame(0);
                c.vs_render_setFramebufferEffectEnabled(0);
            } else {
                c.vs_render_setFramebufferEffectEnabled(1);
                c.vs_render_setFramebufferEffectBlendMode(0);
                values.x = 0;
                values.y = 2;
                c.vs_render_setFramebufferEffectOffset(psx.cptr(c.vs_render_FramebufferEffectTranslation, &values));
                values.x = 4096;
                values.y = 4096;
                c.vs_render_setFramebufferEffectScale(psx.cptr(c.vs_render_FramebufferEffectTranslation, &values));
                color.r0 = 144;
                color.g0 = 144;
                color.b0 = 144;
                c.vs_render_setFramebufferEffectPreviousFrame(1);
                c.vs_render_setFramebufferEffectTint(psx.cptr(c.P_CODE, &color));
                c.vs_render_setFramebufferEffectDepth(psx.conv(c_uint, mode));
            }
            return 0;
        },
        // No case matches: the original falls off the end and returns the object's %eax. Outside the jump
        // table's range 185..237 that is the opcode + 0x47 (both targets); inside it, the address of the
        // default code, which is not reproducible: 0 here.
        else => return if (script[0] >= 185 and script[0] <= 237)
            0
        else
            @as(c_int, script[0]) +% 0x47,
    }
}
