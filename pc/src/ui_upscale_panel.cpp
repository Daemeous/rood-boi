// Editor: Graphics > "2D / UI" (ui_upscale.h): how 2D screen furniture (HUD,
// menus, text, talk bubbles, icons) is sampled. Kept out of dev_overlay.cpp,
// which only calls pc_ui_upscale_panel().
#include <stdio.h>
#include <string.h>
#include "imgui.h"
#include "ui_upscale.h"
#include "ui_text.h"
#define ROOD_UI_TRACED_GAME_ONLY /* (the look: ui_traced.h's first part) */
#include "ui_traced.h"
#include "ui_bubbles.h"
#include "button_prompts.h"
#include "ui/ui_shell.h"

extern "C" int pc_gim_text; /* gim_text.cpp: GIM pictures of text as real text */
extern "C" char pc_gim_text_fill[1024];
extern "C" int pc_gim_text_fill_force;
extern "C" float pc_gim_text_size, pc_gim_text_gradient, pc_gim_text_caps, pc_gim_text_glow;

extern "C" int pc_hw_scale, pc_hw_active;

namespace {
// One setting, as a settings line would set it (saved with the settings).
void set(const char* key, float value)
{
    char text[32];
    snprintf(text, sizeof text, "%.4g", value);
    pc_ui_text_setting(key, text);
}

// HUD typography: each style's fields and the tunables, as settings (ui_text_<style>_<field>, saved with the
// settings file).
void hud_typography()
{
    if (!ImGui::TreeNode("HUD typography"))
        return;
    static int style = PC_UI_TEXT_STATUS;
    const char* names[PC_UI_TEXT_STYLES];
    for (int i = 0; i < PC_UI_TEXT_STYLES; i++)
        names[i] = pc_ui_text_styles[i].name;
    ImGui::Combo("Style", &style, names, PC_UI_TEXT_STYLES);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("status: the battle's SLOW!, COOL!, 3 CHAINS (set as whole words). labels: words baked\n"
                          "into the HUD's images (HP, MP, RISK, ...). info: the HUD's small capitals (RISK ZERO,\n"
                          "NEXT). digits: the HUD's numbers. dialogue, menu: talk bubbles and menus.");
    pc_ui_text_style& st = pc_ui_text_styles[style];
    char key[64];
    static char font[256];
    static int font_style = -1;
    if (font_style != style)
        snprintf(font, sizeof font, "%s", st.font), font_style = style;
    ImGui::InputText("Font file", font, sizeof font);
    ImGui::SameLine();
    if (ImGui::Button("Use")) {
        snprintf(key, sizeof key, "ui_text_%s_font", st.name);
        pc_ui_text_setting(key, font);
    }
    struct Field {
        const char* name;
        float* v;
        float lo, hi;
        const char* help;
    } fields[] = {
        { "size", &st.size, 0.5f, 2.0f, "status, labels: cap height x the original's" },
        { "stretch", &st.stretch, 0.5f, 2.0f, "horizontal scale of the font's own proportions" },
        { "tracking", &st.tracking, -0.1f, 0.3f, "status, labels: added letter spacing (em)" },
        { "embolden", &st.embolden, -0.08f, 0.08f, "thicker (> 0) or thinner strokes (em)" },
        { "stroke", &st.stroke, 0.0f, 3.0f, "outlined styles: the outline's width (PS1 pixels)" },
        { "slant", &st.slant, -0.4f, 0.4f, "added shear" },
        { "aspect", &st.aspect, 0.0f, 1.0f, "digits: least share of the font's own width" },
    };
    for (const Field& f : fields) {
        float v = *f.v;
        if (ImGui::SliderFloat(f.name, &v, f.lo, f.hi, "%.3f")) {
            snprintf(key, sizeof key, "ui_text_%s_%s", st.name, f.name);
            set(key, v);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("ui_text_%s_%s: %s", st.name, f.name, f.help);
    }
    bool small = st.small_caps != 0, outline = st.outline != 0, match = st.match_strokes != 0;
    if (ImGui::Checkbox("Small capitals", &small)) {
        snprintf(key, sizeof key, "ui_text_%s_small_caps", st.name);
        pc_ui_text_setting(key, small ? "1" : "0");
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Outlined", &outline)) {
        snprintf(key, sizeof key, "ui_text_%s_outline", st.name);
        pc_ui_text_setting(key, outline ? "1" : "0");
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Stroke matching", &match)) {
        snprintf(key, sizeof key, "ui_text_%s_match_strokes", st.name);
        pc_ui_text_setting(key, match ? "1" : "0");
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_%s_match_strokes: Stroke match applies to this style (off: a face whose thin strokes are its design)",
                          st.name);
    float word = pc_ui_text_word_space, margin = pc_ui_text_edge_margin, popup = pc_ui_text_scale_stored();
    if (ImGui::SliderFloat("Word space", &word, 0.5f, 3.0f, "%.2f"))
        set("ui_text_word_space", word);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_word_space: line layout's space, x the font's own");
    if (ImGui::SliderFloat("Edge margin", &margin, 0.0f, 1.0f, "%.2f px"))
        set("ui_text_edge_margin", margin);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_edge_margin: PS1 pixels an outline's anti-aliased edge keeps from the box the\n"
                          "game draws it in (nothing cut at its edges)");
    float lift = pc_ui_text_descender_lift;
    if (ImGui::SliderFloat("Descender lift", &lift, 0.0f, 1.0f, "%.2f"))
        set("ui_text_descender_lift", lift);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_descender_lift: the HUD digits rise together by this much of the room their\n"
                          "old-style descenders (3 4 5 7 9) lack below the baseline; the rest is squeezed");
    if (ImGui::SliderFloat("Popup scale", &popup, 0.5f, 3.0f, "%.2f"))
        set("ui_text_popup_scale", popup);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_popup_scale: battle number popups (damage, heal, a stat change) x this");
    float gap = pc_ui_text_word_gap;
    if (ImGui::SliderFloat("Word gap", &gap, 0.0f, 6.0f, "%.2f px"))
        set("ui_text_word_gap", gap);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_word_gap: PS1 pixels of blank ink a space the game left keeps at least (line layout):\n"
                          "the font's capitals run wider than the game's, and a long word used to eat the space after it");
    float darken = pc_ui_text_stem_darkening, full = pc_ui_text_darken_full, none = pc_ui_text_darken_none;
    if (ImGui::SliderFloat("Stem darkening", &darken, 0.0f, 1.5f, darken <= 0.0f ? "off" : "%.2f px"))
        set("ui_text_stem_darkening", darken);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_stem_darkening: output pixels small lettering's strokes grow by (half each side), so thin\n"
                          "strokes on few pixels read as ink and not as grey; 0: off");
    if (ImGui::SliderFloat("Darken fully at", &full, 1.0f, 256.0f, "%.0f px/em"))
        set("ui_text_darken_full", full);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_darken_full: at this many output pixels per em and below, the whole stem darkening");
    if (ImGui::SliderFloat("No darkening from", &none, 1.0f, 256.0f, "%.0f px/em"))
        set("ui_text_darken_none", none);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_darken_none: from this many output pixels per em up, none (linear between):\n"
                          "large text keeps the font's own weight");
    float icon_height = pc_ui_text_icon_height, icon_weight = pc_ui_text_icon_weight;
    if (ImGui::SliderFloat("Button symbol height", &icon_height, 0.5f, 2.0f, "%.2f x cap"))
        set("ui_text_icon_height", icon_height);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_icon_height: the button symbols in text (the game's triangle, square, circle, cross)\n"
                          "drawn as icons this many times the text's cap height, centred on it");
    if (ImGui::SliderFloat("Button symbol weight", &icon_weight, 0.0f, 0.1f, "%.3f"))
        set("ui_text_icon_weight", icon_weight);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_icon_weight: the icons' strokes thickened by this much of their height each side,\n"
                          "to the text's stems");
    float stroke_match = pc_ui_text_stroke_match, stroke_match_cap = pc_ui_text_stroke_match_cap;
    if (ImGui::SliderFloat("Stroke match", &stroke_match, 0.0f, 1.0f, stroke_match <= 0.0f ? "off" : "%.2f"))
        set("ui_text_stroke_match", stroke_match);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_stroke_match: a glyph whose thinnest strokes are thinner than its style's stems (the H's)\n"
                          "emboldened by this much of the difference (a w's inner diagonals); 0: off");
    if (ImGui::SliderFloat("Stroke match cap", &stroke_match_cap, 0.0f, 0.1f, "%.3f em"))
        set("ui_text_stroke_match_cap", stroke_match_cap);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_stroke_match_cap: the most stroke matching emboldens a glyph, each side, in ems");
    float stroke_match_angle = pc_ui_text_stroke_match_angle;
    if (ImGui::SliderFloat("Stroke match angle", &stroke_match_angle, 1.0f, 90.0f, "%.0f deg"))
        set("ui_text_stroke_match_angle", stroke_match_angle);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_stroke_match_angle: only strokes at least this steep count against the stems\n"
                          "(a type's horizontals are thinner by design: the hyphen, the bar of e)");
    float line_slack = pc_ui_text_line_slack;
    if (ImGui::SliderFloat("Line slack", &line_slack, -1.0f, 8.0f, line_slack < 0.0f ? "off (box)" : "%.2f px"))
        set("ui_text_line_slack", line_slack);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_line_slack: off (below 0): a string may end anywhere inside its own box and is condensed\n"
                          "only where it would leave it. 0 and up: the old bound, letters end at most this many PS1 pixels\n"
                          "after the game's");
    float min_gap = pc_ui_text_min_gap, box_margin = pc_ui_text_box_margin, room = pc_ui_text_unboxed_room;
    float tolerance = pc_ui_text_align_tolerance, edge = pc_ui_text_align_edge;
    if (ImGui::SliderFloat("Letter gap", &min_gap, 0.0f, 2.0f, "%.2f px"))
        set("ui_text_min_gap", min_gap);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_min_gap: PS1 pixels of blank ink kept between neighbouring letters on every row they share");
    if (ImGui::SliderFloat("Box margin", &box_margin, 0.0f, 6.0f, "%.2f px"))
        set("ui_text_box_margin", box_margin);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_box_margin: PS1 pixels a string's ink keeps from the edge of its window or bar");
    if (ImGui::SliderFloat("Unboxed room", &room, 0.0f, 16.0f, "%.2f px"))
        set("ui_text_unboxed_room", room);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_unboxed_room: PS1 pixels past the game's ink (each side) a string may reach where no\n"
                          "box was drawn under it (talk bubbles)");
    if (ImGui::SliderFloat("Centre tolerance", &tolerance, 0.0f, 6.0f, "%.2f px"))
        set("ui_text_align_tolerance", tolerance);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_align_tolerance: a string whose gaps to its box's two sides differ by at most this\n"
                          "many PS1 pixels is centred (and stays centred on its own new width)");
    if (ImGui::SliderFloat("Right-edge reach", &edge, 0.0f, 24.0f, "%.2f px"))
        set("ui_text_align_edge", edge);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_align_edge: a string this near its box's right edge, and at least as far again from the\n"
                          "left, is right-aligned (its end stays where the game's was)");
    bool words = pc_ui_text_info_words >= 0.5f;
    if (ImGui::Checkbox("Small-capital words", &words))
        set("ui_text_info_words", words ? 1.0f : 0.0f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_info_words: menu labels and headings in small capitals (WEAPON, UNDEAD,\n"
                          "ATTACK/STR) set as words with the font's own spacing, not letter by letter");
    float slack = pc_ui_text_info_slack, track = pc_ui_text_info_tracking;
    if (ImGui::SliderFloat("Word slack", &slack, 0.0f, 4.0f, "%.2f px"))
        set("ui_text_info_slack", slack);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_info_slack: PS1 pixels a small-capital word may run past the game's\n"
                          "before it is condensed");
    if (ImGui::SliderFloat("Word tracking", &track, 0.0f, 3.0f, "%.2f px"))
        set("ui_text_info_tracking", track);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("ui_text_info_tracking: most PS1 pixels added between two letters of a narrower\n"
                          "small-capital word towards the game's width (the rest is centred)");
    ImGui::TreePop();
}

// The end screen's font (ui_traced.h): its look live, read again from or written to pc/assets/ui/end_screen_font.json (RPC
// end_screen_font sets the same).
void end_screen_font()
{
    if (!ImGui::TreeNode("End screen font"))
        return;
    bool on = pc_ui_traced_look_on(-1) != 0;
    if (ImGui::Checkbox("Set in the font", &on))
        pc_ui_traced_look_on(on);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The boss-clear screen's words in Rood Inscription (with ui_text font); off: the PS1 pictures.");
    for (int i = 0; i < pc_ui_traced_look_count(); i++) {
        float v, lo, hi;
        const char *label, *help;
        const char* key = pc_ui_traced_look_field(i, &v, &lo, &hi, &label, &help);
        if (ImGui::SliderFloat(label, &v, lo, hi, "%.3g"))
            pc_ui_traced_look_set(key, v);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s (%s)", help, key);
    }
    static char message[320] = "";
    if (ImGui::Button("Reload")) {
        char font[256];
        const int read = pc_ui_traced_look_reload();
        const int in_use = pc_ui_traced_look_font(font, sizeof font);
        snprintf(message, sizeof message, "%s%s", read ? "Read again" : "No file: the defaults",
            in_use ? "" : " (its font at the next start)");
    }
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        char error[300] = "";
        if (pc_ui_traced_look_save(error, sizeof error))
            snprintf(message, sizeof message, "Saved pc/assets/ui/end_screen_font.json");
        else
            snprintf(message, sizeof message, "Not saved: %s", *error ? error : "unknown");
    }
    if (*message)
        ImGui::TextDisabled("%s", message);
    ImGui::TreePop();
}
} // namespace

extern "C" void pc_ui_upscale_panel(void)
{
    if (!ImGui::CollapsingHeader("2D / UI"))
        return;
    if (!pc_hw_active) {
        ImGui::TextDisabled("Needs the hardware renderer");
        return;
    }
    static const char* modes[] = { "Nearest (original)", "MMPX (style-preserving)" };
    ImGui::Combo("2D textures", &pc_ui_upscale, modes, 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("How 2D textures (HUD, menus, text, talk bubbles, icons) are magnified to the internal\n"
                          "resolution. Nearest: the PS1's blocks. MMPX (McGuire & Gagiu 2021): curves, diagonals\n"
                          "and corners are reconstructed from the game's own pixels; the palette, transparency\n"
                          "and single-pixel details stay exact. 3D textures always keep nearest sampling.");
    if (pc_ui_upscale == PC_UI_MMPX) {
        int factor = pc_ui_upscale_factor(pc_hw_scale);
        pc_ui_upscale_stats s;
        pc_ui_upscale_get_stats(&s);
        if (!factor)
            ImGui::TextDisabled("Internal resolution 1x: nothing to magnify");
        else
            ImGui::TextDisabled("MMPX %dx (%s), %ld regions cached, %ld new last frame, %.2f ms", factor,
                s.gpu == 1 ? "Vulkan compute" : s.gpu == 2 ? "OpenGL compute" : "CPU", s.entries, s.frame_misses,
                s.frame_ms + s.miss_ms);
    }
    pc_ui_menus_editor_row(); /* modern menus (pc/src/ui) */
    static const char* text_modes[] = { "Original glyphs", "Modern fonts" };
    ImGui::Combo("Text", &pc_ui_text, text_modes, 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Original: the PS1's glyphs. Modern fonts: the game's own text (same characters, places,\n"
                          "colours and timing) drawn anti-aliased from open-licensed fonts matched to each style\n"
                          "(pc/tools/font_match.py): talk bubbles, menus, the information box, HUD numbers and\n"
                          "labels.");
    if (pc_ui_text == PC_UI_TEXT_FONT) {
        static const char* layout_modes[] = { "Per glyph (original cells)", "Lines (font spacing)" };
        ImGui::Combo("Text layout", &pc_ui_text_layout, layout_modes, 2);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Lines: each line of dialogue and menu text set with the font's own spacing and\n"
                              "kerning from where the game starts it, descenders below the line, keeping its\n"
                              "alignment (left, centred, right) in its own box and condensed only where it would\n"
                              "leave the box (Line slack below: the old bound). Per glyph:\n"
                              "each letter drawn inside the original's 12-pixel cell at the game's advance.");
        if (pc_ui_text_layout == PC_UI_TEXT_LAYOUT_LINE) {
            static const char* align_modes[] = { "Left (where the game starts them)", "Centred" };
            ImGui::Combo("Bubble lines", &pc_ui_text_bubble_align, align_modes, 2);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Talk bubbles' lines (menus and the information box stay left). Left: each line\n"
                                  "starts where the game starts it (set with the font's spacing it usually ends a\n"
                                  "little short of the original). Centred: each line centred within the original\n"
                                  "line's extent, letters still appearing where they stay as the bubble types out.");
        }
        static const char* overlay_modes[] = { "Off (internal resolution)", "Auto (window resolution)" };
        ImGui::Combo("Text sharpness", &pc_ui_text_overlay, overlay_modes, 2);
        {
            static const char* field_modes[] = { "SDF (one channel)", "MSDF (corners kept)" };
            int field = pc_ui_text_field;
            if (ImGui::Combo("Text outlines", &field, field_modes, 2))
                pc_ui_text_setting("ui_text_field", field ? "msdf" : "sdf");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("The glyphs' distance fields: one channel rounds a corner to the field's resolution; three\n"
                                  "(multi-channel, msdfgen) keep it sharp at any size. Settings key ui_text_field.");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Auto: while the window is finer than the internal resolution, text and button icons\n"
                              "are drawn at the window's own resolution over the picture (anti-aliased edges one\n"
                              "window pixel wide), unless something the game draws later covers them. Off: they\n"
                              "are drawn into the picture at the internal resolution and scaled with it.");
        {
            bool snap = pc_ui_text_snap != 0;
            if (ImGui::Checkbox("Snap glyphs to window pixels", &snap))
                pc_ui_text_setting("ui_text_snap", snap ? "1" : "0");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Text at the window's own resolution starts each letter on a whole window pixel (a letter\n"
                                  "moves by under half a pixel), so thin strokes (i, l) look the same wherever they fall.\n"
                                  "Settings key ui_text_snap.");
        }
        pc_ui_text_stats t;
        pc_ui_text_get_stats(&t);
        ImGui::TextDisabled("%d fonts, %d glyphs, %ld regions drawn", t.fonts, t.glyphs, t.regions);
        for (int i = 0; i < PC_UI_TEXT_STYLES; i++) {
            const char* file = strrchr(pc_ui_text_styles[i].font, '/');
            ImGui::TextDisabled("  %-8s %s", pc_ui_text_styles[i].name, file ? file + 1 : pc_ui_text_styles[i].font);
        }
        hud_typography();
        end_screen_font();
    }
    static const char* line_modes[] = { "Legacy (gaps when upscaled)", "Joined (default)" };
    ImGui::Combo("Lines", &pc_ui_lines, line_modes, 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("2D lines (menu rules, the map, targeting, talk bubble outlines) at the internal\n"
                          "resolution. Joined: one PS1 pixel thick at any scale, end pixels whole so lines meet\n"
                          "without gaps, covering the edges of shapes drawn along them (no light dots along\n"
                          "talk bubble outlines). Legacy: the earlier one-pixel quads, for comparison.");
    ImGui::SliderInt("Outline boost", &pc_ui_outline_boost, 0, 3, pc_ui_outline_boost ? "+%d px" : "off");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("2D lines and vector bubble outlines this many screen pixels thicker: a bolder,\n"
                          "inked look. Off: as the game.");
    static const char* bubble_modes[] = { "Original", "Vector" };
    ImGui::Combo("Talk bubbles", &pc_ui_bubbles, bubble_modes, 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Original: the game's polygons and one-pixel lines. Vector: each bubble the game builds\n"
                          "this frame (its corners, tail, size and zoom) drawn as one smooth shape: the same\n"
                          "paper fill, drop shadow and an anti-aliased outline. Text is unchanged.");
    if (pc_ui_bubbles == PC_UI_BUBBLES_VECTOR)
        ImGui::SliderFloat("Bubble outline", &pc_ui_bubble_outline, 0.5f, 4.0f, "%.2f PS1 px");
        ImGui::SliderFloat("Wire width", &pc_ui_wire_width, 0.0f, 6.0f, pc_ui_wire_width > 0.0f ? "%.1f px" : "game's");
    ImGui::SeparatorText("Pictures of text (GIM)");
    {
        bool on = pc_gim_text != 0;
        if (ImGui::Checkbox("Real text for GIM pictures", &on))
            pc_gim_text = on;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The intro quote, the briefing pages and the staff cards are pictures. With the modern fonts (Text) and your text pack for a\n"
                              "picture (pc/user/gim_text/<FILE>.txt, from pc/tools/gim_text_pack.py), its words are drawn as text at the picture's places\n"
                              "and in its colours. Settings gim_text, gim_text_size, gim_text_gradient, gim_text_glow, gim_text_caps, gim_text_fill; the font is the pictures style (HUD typography).");
        ImGui::SliderFloat("Words size", &pc_gim_text_size, 0.5f, 1.5f, "%.2f x the line");
        ImGui::SliderFloat("Gradient", &pc_gim_text_gradient, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Glow", &pc_gim_text_glow, 0.0f, 3.0f, pc_gim_text_glow > 0.0f ? "%.2f x the fill's" : "off");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The halo behind the words (the loading screen's): how much of the fill's glow shows (glow=rrggbb glow_radius=PS1px glow_strength=X in the fill).");
        ImGui::SliderFloat("Small capitals", &pc_gim_text_caps, 0.0f, 1.0f, pc_gim_text_caps > 0.0f ? "%.2f of the capitals" : "off");
        ImGui::InputText("Fill", pc_gim_text_fill, sizeof pc_gim_text_fill);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The words' colour as data: [STEM-or-glob=]type [angle=N] [scope=block|line] [strength=X] | pos:rrggbb ...; ...\n"
                              "e.g. STAFF*=linear angle=0 | 0:9d5006 0.5:ffd24a 1:7a3d10. Empty: each picture's own fill from its pack.\n"
                              "Applies at once; the pack's fill lines are re-read as they change.");
        bool force = pc_gim_text_fill_force != 0;
        if (ImGui::Checkbox("Fill wins over the pack's", &force))
            pc_gim_text_fill_force = force;
    }
    static const char* prompt_modes[] = { "Auto (last device used)", "PlayStation", "Xbox", "Nintendo",
        "Keyboard", "Original glyphs" };
    ImGui::Combo("Button prompts", &pc_button_prompts, prompt_modes, PC_PROMPTS_MODES);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The PS1 buttons the game shows (in text, menus, the quick manual) drawn as the key or\n"
                          "gamepad button bound to them (settings bind_key_* / bind_pad_*), from Kenney's Input\n"
                          "Prompts (CC0). Auto follows the device used last: key caps after a key, the gamepad's\n"
                          "own labels after a gamepad button. Original: the PS1's glyphs.");
    if (pc_button_prompts != PC_PROMPTS_ORIGINAL) {
        int family = pc_button_prompts_family();
        ImGui::TextDisabled("Showing %s", family ? pc_button_prompts_names[family] : "original");
        static const char* styles[] = { "Solid", "Outline", "Colour solid", "Colour outline" };
        ImGui::Combo("Prompt style", &pc_button_prompts_style, styles, PC_PROMPTS_STYLES);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Solid: a filled cap with the symbol knocked out. Outline: ring and symbol, no fill.\n"
                              "Colour: the PlayStation and Xbox face buttons in their own colours (others neutral).");
        ImGui::SliderFloat("Prompt size", &pc_button_prompts_scale, 0.4f, 1.0f, "%.2f of the cell");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The 16 x 16 button sprites' icons fit in a circle this fraction of the cell across,\n"
                              "centred where the original's is: 0.7 keeps the face-button diamond's neighbours apart.");
        static const char* dpads[] = { "Whole D-pad", "Dim arms without an action", "Fill arms with an action" };
        ImGui::Combo("Shortcut D-pad", &pc_button_prompts_dpad, dpads, PC_PROMPTS_DPADS);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The L2 shortcut cross's D-pad. Whole D-pad: the family's D-pad in the prompt style.\n"
                              "Dim: the arms with no usable action beside them dimmed. Fill: the arms with one\n"
                              "filled (outline styles; solid styles dim the others' insides).");
        if (ImGui::TreeNode("Prompt colours")) {
            static const char* const labels[PC_PROMPTS_COLORS] = { "Neutral", "PlayStation triangle",
                "PlayStation circle", "PlayStation cross", "PlayStation square", "Xbox A", "Xbox B", "Xbox X", "Xbox Y",
                "Dimmed toward" };
            for (int k = 0; k < PC_PROMPTS_COLORS; k++) {
                unsigned v = pc_button_prompts_colors[k];
                float c[3] = { (v >> 16 & 255) / 255.0f, (v >> 8 & 255) / 255.0f, (v & 255) / 255.0f };
                if (ImGui::ColorEdit3(labels[k], c, ImGuiColorEditFlags_NoInputs)) {
                    unsigned r = (unsigned)(c[0] * 255 + 0.5f), g = (unsigned)(c[1] * 255 + 0.5f),
                             b = (unsigned)(c[2] * 255 + 0.5f);
                    pc_button_prompts_colors[k] = r << 16 | g << 8 | b;
                    pc_button_prompts_colors_changed();
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Settings button_prompts_color_%s (#rrggbb).%s", pc_button_prompts_color_names[k],
                        k == PC_PROMPTS_COLOR_DIM ? "\nWhat a dimmed D-pad arm's colour mixes toward." : "");
                if (k % 2 == 0 && k + 1 < PC_PROMPTS_COLORS)
                    ImGui::SameLine(220);
            }
            if (ImGui::SliderFloat("Dim mix", &pc_button_prompts_dim_mix, 0.0f, 1.0f, "%.2f"))
                pc_button_prompts_colors_changed();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings button_prompts_dim_mix: how far a dimmed D-pad arm goes toward that colour.");
            if (ImGui::SmallButton("Default colours")) {
                for (int k = 0; k < PC_PROMPTS_COLORS; k++)
                    pc_button_prompts_colors[k] = pc_button_prompts_color_defaults[k];
                pc_button_prompts_dim_mix = 0.62f;
                pc_button_prompts_colors_changed();
            }
            ImGui::TreePop();
        }
    }
    bool subpixel = pc_ui_subpixel != 0;
    if (ImGui::Checkbox("Sub-pixel text placement", &subpixel))
        pc_ui_subpixel = subpixel;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Text glyphs drawn where the game places them in 16.16 fixed point instead of whole\n"
                          "PS1 pixels: even spacing while talk bubbles zoom open and shut. Off: as the PS1.");
}
