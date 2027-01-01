---@meta
-- rood.hud and rood.draw: claims on the game's HUD elements and the draw commands a claim (or a
-- panel) issues (pc/docs/Extensions.md, "HUD: claims and drawing"; pc/src/lua/lua_api_hud.cpp).
-- `rood.draw` is also the `d` a draw function is given: `fn(e, d)`.

---Every kind of HUD element (`rood.hud.kinds()` lists the modern look's, `kinds("classic")` the
---classic look's). `name_window` is an event only: the game draws it.
---@alias rood.HudKind
---| "status"
---| "chain"
---| "buff"
---| "damage"
---| "travel"
---| "notice"
---| "name_window"
---| "gauges"
---| "figure"
---| "status_icons"
---| "battle_mode"
---| "ability_icons"
---| "actor_word"
---| "timer"
---| "emote"
---| "text_frame"
---| "text_band"
---| "box_text"
---| "image"
---| "target_row"
---| "target_line"
---| "target_marker"
---| "menu_background"
---| "menu_command"
---| "menu_row"
---| "menu_cursor"
---| "menu_tabs"
---| "option_value"
---| "items_category"
---| "items_status_button"
---| "equip_stats"
---| "dp_pp_bars"
---| "gem_slots"
---| "stat_page"
---| "ok_mark"
---| "storage_buttons"
---| "storage_counts"
---| "loot_capacities"
---| "discard_count"
---| "rename_grid"
---| "rename_box"
---| "file_menu"
---| "file_element"
---| "menuf"
---| "menuf_load"
---| "map_rooms"
---| "minimap"

---`both` (the default), or the look a claim draws in.
---@alias rood.HudFlavour "both" | "modern" | "classic"

---A PS1 colour as a plugin gives it: `0xRRGGBB` or `"#rrggbb"`.
---@alias rood.Color integer | string

---Where widescreen anchors a draw.
---@alias rood.Anchor "left" | "right" | "centre" | "element" | "game" | "screen"

---@alias rood.Edge "left" | "right" | "game" | "element"

---One of the game's HUD elements, as a claim's draw function (and the `hud.<kind>` events) get it.
---One table, reused each frame: copy what must outlive the call. Every element has the common
---fields; the kind's own follow (a kind's fields are present only for it; the classic kinds' nested
---records are `table`, see Extensions.md).
---@class rood.HudElement
---@field kind rood.HudKind
---@field id integer
---@field text string
---The game's drawing's box in its screen (320 x 224 in the field): `x, y` its centre.
---@field x number
---@field y number
---@field w number
---@field h number
---@field rgb integer
---@field age integer
---@field life integer
---@field anchor "centre" | "left" | "right" | "picture"
---@field held boolean
---@field synthetic boolean
---@field flavour "modern" | "classic"
---@field parts? { x: number, y: number, w: number, h: number, text: string }[]
---status:
---@field timing? "too_fast" | "fast" | "success" | "slow" | "too_slow"
---@field variant? integer The success word.
---chain / buff / damage:
---@field value? integer
---buff / damage:
---@field sign? integer
---buff:
---@field slot? string `WEAPON`, `SHIELD`, `R.ARM`, `L.ARM`, `HEAD`, `BODY`, `LEGS`
---buff (a word) or damage (0..5 with pool `stat`):
---@field stat? string | integer
---damage:
---@field pool? "hp" | "mp" | "stat"
---@field bounce? number
---travel / notice:
---@field glyph? string
---@field corner? integer
---@field unit? number Game pixels per layout unit of the menus (720 high).
---name_window:
---@field index? integer
---@field message? integer
---classic kinds (see Extensions.md for each kind's fields):
---@field call_x? number
---@field call_y? number
---@field row? table
---@field option? table
---@field items? table
---@field equip? table
---@field bars? table
---@field gems? table
---@field page? table
---@field ok? table
---@field storage? table
---@field loot? table
---@field file? table
---@field load? table
---@field menuf? table
---@field rename? table
---@field highlight? table
---@field hp? integer
---@field max_hp? integer
---@field mp? integer
---@field max_mp? integer
---@field risk? integer
---@field slide? integer
---@field glyphs? integer[]

---`fn(e, d)`: draws each element of the kind on every presented frame.
---@alias rood.HudDraw fun(e: rood.HudElement, d: rood.Draw)

---`at(previous, this, t)`: the element's record at the fraction `t` (0 .. 1, not 1) between the game
---frame before and this one; nil: nothing in between (classic flavour).
---@alias rood.HudAt fun(previous: rood.HudElement, this: rood.HudElement, t: number): rood.HudElement?

---@class rood.HudClaimOptions
---@field flavour? rood.HudFlavour
---@field at? rood.HudAt

---@class rood.Hud
rood.hud = {}

---Claim a kind: the game's packets for it are no-ops while the claim is honoured. One owner per
---kind and look: a claim for that look's flavour alone first, then the last in load order.
---Returns whether this plugin owns it now.
---@param kind rood.HudKind
---@param fn rood.HudDraw
---@param opts? rood.HudClaimOptions
---@return boolean owner
function rood.hud.claim(kind, fn, opts) end

---@param kind rood.HudKind
function rood.hud.release(kind) end

---The kinds a look can claim.
---@param flavour? "modern" | "classic"
---@return rood.HudKind[]
function rood.hud.kinds(flavour) end

---Whether the game draws nothing for the kind because a claim covers it.
---@param kind rood.HudKind
---@return boolean
function rood.hud.honoured(kind) end

---@return "classic" | "modern"
function rood.hud.look() end

---One line at the top of the picture for a moment ("Autosaved"), in either look. While a menu is open it waits, and shows once it is closed.
---@param text string 1 to 31 bytes
function rood.hud.notice(text) end

---The classic look's data, `pc/assets/ui/classic_<name>.json`, as a table (nil when missing): the
---values the plugin and the renderer's UI pass share.
---@param name string Lowercase letters and `_`, e.g. "damage".
---@return table?
function rood.hud.look_data(name) end

---@alias rood.TypographyStyle "dialogue" | "menu" | "info" | "digits" | "status" | "labels"

---A ui_text style's fields (`font`, `size`, `stroke`, `tracking`, `stretch`, `slant`, `embolden`,
---... the `ui_text_<style>_<field>` settings) and ui_text's tunables for this run, never saved; nil
---gives the settings' back. Dropped when the plugin unloads.
---@param style rood.TypographyStyle | string
---@param fields? table<string, number | string | boolean>
function rood.hud.typography(style, fields) end

---How many 4:3-screen pixels the view shows beyond each side of the 4:3 screen: 0 at 4:3, 53 at 16:9, 107 at 21:9. Where a row anchored to an edge lands further out.
---@return integer
function rood.hud.view() end

---@class rood.DrawStyleSpec
---@field font? "dialogue" | "menu" | "info" | "digits" | "status" | "labels" | "theme_name" | "theme_label" | "theme_data" A ui_text style's font; the `theme_` ones are the modern menus' name, label and data fonts (the modern pass only: `d.text`, `d.fit` and `d.measure` with one raise in the classic flavour).
---@field size? number Em, game pixels.
---@field cap? number Instead of size: a capital H this tall.
---@field color? rood.Color
---@field alpha? number
---@field stroke? number Game pixels.
---@field stroke_color? rood.Color
---@field stroke_alpha? number
---@field tracking? number Em.
---@field stretch? number
---@field align? "left" | "center" | "right"
---@field anchor? "top" | "middle" | "baseline" | "bottom"

---An immutable handle from `rood.draw.style` (at most 256 at once).
---@class rood.DrawStyle

---@class rood.PanelView
---@field width number 240 times the picture's aspect.
---@field height number 240
---@field aspect number
---@field look "classic" | "modern"
---@field flavour "modern" | "classic"
---@field dt number

---@class rood.PanelOptions
---The panel in the classic look, by the game's own frame with the classic primitives.
---@field classic? boolean

---@class rood.SpriteDescriptor
---@field page_x integer A multiple of 64.
---@field page_y integer 0 or 256.
---@field bits integer 4, 8 or 15.
---@field u integer
---@field v integer
---@field w integer
---@field h integer
---@field clut_x integer A multiple of 16.
---@field clut_y integer
---An exact GPU modulation word (0xBBGGRR, 0x80 full) instead of the colour.
---@field bgr? integer
---False leaves the game's NOP instead of setting a texture page (default true).
---@field set_page? boolean
---The page's blending, 0..3 (the game's setTPage).
---@field abr? integer

---@class rood.QuadDescriptor: rood.SpriteDescriptor
---The texture unmodulated (setShadeTex 1).
---@field raw? boolean
---Four corners from `x, y` in the packet's vertex order: `{x0, y0, .. x3, y3}`.
---@field corners? integer[]
---Their texels `{u0, v0, .. u3, v3}`.
---@field uvs? integer[]

---@class rood.TextRawTypeset
---@field style? string
---@field blanks? "one" | "each"
---@field keep_on_screen? boolean
---@field screen_w? number
---@field margin? number
---@field word_space? number

---@class rood.MenuRowOverride
---@field x? number
---@field y? number
---@field w? integer 0..255

---@class rood.OptionTextOptions
---@field room? integer Cut to this many pixels with `..`.
---@field upper? boolean Capitals (default true).

---@class rood.FrameDescriptor
---@field box integer 0..7
---@field shape integer
---@field flip? boolean
---@field tail? integer

---@class rood.BandDescriptor
---@field top boolean
---@field edge integer
---@field lines integer
---@field settled? boolean
---@field icon? integer

---The draw commands. Inside a claim's draw function or a panel only (they queue; outside, they
---raise). Coordinates are game pixels; the commands marked classic work in the classic flavour only.
---@class rood.Draw
rood.draw = {}

---An immutable style handle, parsed once (make styles at load).
---@param spec rood.DrawStyleSpec
---@return rood.DrawStyle
function rood.draw.style(spec) end

---Text, widescreen narrowing it about the element's anchored edge. Returns whether it was queued.
---@param style rood.DrawStyle
---@param s string
---@param x number
---@param y number
---@param color? rood.Color
---@param alpha? number
---@return boolean queued
function rood.draw.text(style, s, x, y, color, alpha) end

---Text inside the box (top-left `x, y`): no larger than the style, smaller to fit its height and
---condensed to fit its width (`w` 0: any).
---@param style rood.DrawStyle
---@param s string
---@param x number
---@param y number
---@param w number
---@param h number
---@param color? rood.Color
---@param alpha? number
---@return boolean queued
function rood.draw.fit(style, s, x, y, w, h, color, alpha) end

---A button's prompt icon for the device used last (`l2` .. `left`, `travel`), `h` high, its left at
---`x`, its middle at `y`. Returns its width (0 when that device has none).
---@param button string
---@param x number
---@param y number
---@param h number
---@param style? rood.DrawStyle
---@param color? rood.Color
---@param alpha? number
---@return number width
function rood.draw.glyph(button, x, y, h, style, color, alpha) end

---@param button string
---@param h number
---@return number width
function rood.draw.glyph_width(button, h) end

---@param x number
---@param y number
---@param w number
---@param h number
---@param color rood.Color
---@param alpha? number
---@return boolean queued
function rood.draw.rect(x, y, w, h, color, alpha) end

---@param style rood.DrawStyle
---@param s string
---@return number w
---@return number h
function rood.draw.measure(style, s) end

---`color` at the left (the top when `vertical`) to `color2` at the right (the bottom).
---@param x number
---@param y number
---@param w number
---@param h number
---@param color rood.Color
---@param color2 rood.Color
---@param vertical? boolean
---@param alpha? number
---@return boolean queued
function rood.draw.gradient(x, y, w, h, color, color2, vertical, alpha) end

---Modern pass only (raises in the classic flavour): a circle about (`cx`, `cy`), `r` in panel pixels. `width` nil or 0: filled; otherwise an outline that wide.
---@param cx number
---@param cy number
---@param r number
---@param color rood.Color
---@param alpha? number
---@param width? number
---@return boolean queued
function rood.draw.circle(cx, cy, r, color, alpha, width) end

---Modern pass only: the Items list's own icon (the modern menus' `bag_icon`) of `kind`, centred at (`cx`, `cy`), `size` panel pixels square. `sub` is the part's category word (`rood.game` parts' `category`, e.g. "Helm"): an armour row picks its icon from it.
---@param kind "weapon" | "blade" | "grip" | "shield" | "armor" | "gem"
---@param cx number
---@param cy number
---@param size number
---@param color rood.Color
---@param alpha? number
---@param sub? string
---@return boolean queued
function rood.draw.item_icon(kind, cx, cy, size, color, alpha, sub) end

---@class rood.DrawTheme
---@field colors table<string, integer> ground, panel, rule, rule2, bone, ash, dim, accent, accent_soft, gold, hp, mp, risk, up, down: `0xRRGGBB`.
---@field alpha table<string, number> The same names: 0..1.
---@field sizes table<string, number> tab_size, label_size, name_size, body_size, hint_size, margin_x, top, tab_height, row_height, rail_width, layout_min_w (layout units: 1280 x 720 or 960 x 720), focus_grow (seconds).
---@field fonts { name: string, label: string, data: string } The style `font` values of the menus' three fonts.

---The modern menus' live theme (tinted, at the menus' opacity: what they draw with), read only, a new table on each call. nil where the menus are not linked.
---@return rood.DrawTheme?
function rood.draw.theme() end

---Classic: a VRAM rectangle by the game's sprite call; `color` modulates it.
---@param x number
---@param y number
---@param descriptor rood.SpriteDescriptor
---@param color? rood.Color
---@param alpha? number
---@return boolean queued
function rood.draw.sprite(x, y, descriptor, color, alpha) end

---Classic: a textured four-point polygon as the label loop builds its numbers and buffs.
---@param x number
---@param y number
---@param w number
---@param h number
---@param descriptor rood.QuadDescriptor
---@param alpha? number
---@return boolean queued
function rood.draw.quad(x, y, w, h, descriptor, alpha) end

---Classic (menu_row): the row the element recorded drawn by the game's own emit.
---@param override? rood.MenuRowOverride
---@return boolean queued
function rood.draw.menu_row(override) end

---Classic (map_rooms): the map's rooms by MENU5's own draw from a camera: yaw, pitch (game angles), distance and the screen pan. `limits`: how far
---a step between two game frames goes and is still drawn between them at the display's rate (max_turn, max_zoom, max_pan, near; a field left
---out: no limit).
---@param yaw integer
---@param pitch integer
---@param distance integer
---@param gx integer
---@param gy integer
---@param limits? {max_turn?: integer, max_zoom?: integer, max_pan?: integer, near?: integer}
---@return boolean queued
function rood.draw.map_rooms(yaw, pitch, distance, gx, gy, limits) end

---Classic (minimap): the field's area map's rooms by the game's own draw from a yaw (game angles, 4096 a turn) and how far the map has slid in (1 to 8).
---`limits` as rood.draw.map_rooms' (max_turn, near).
---@param yaw integer
---@param slide? integer
---@param limits? {max_turn?: integer, near?: integer}
---@return boolean queued
function rood.draw.minimap(yaw, slide, limits) end

---Classic (option_value): our Option pages' value text by their own draw. Returns the pen.
---@param text string
---@param x number
---@param y number
---@param colour integer 0 white, 1 lit, 3 grey.
---@param opts? rood.OptionTextOptions
---@return integer pen
function rood.draw.option_text(text, x, y, colour, opts) end

---Classic: that text's width (nothing drawn).
---@param text string
---@param opts? rood.OptionTextOptions
---@return integer
function rood.draw.option_width(text, opts) end

---Classic: a slider's gauge (`fill` 0..64).
---@param x number
---@param y number
---@param fill integer
---@param colour integer 0..3
---@return boolean queued
function rood.draw.option_bar(x, y, fill, colour) end

---Classic: a number by MAINMENU's printer (digits right to left from `x`, 8 pixels each); `word` the
---PS1 colour word 0xBBGGRR. Returns the pen the game's call returns.
---@param value integer
---@param x number
---@param y number
---@param word integer
---@return number x
---@return number y
function rood.draw.menu_int(value, x, y, word) end

---Classic: the game's gauge (`colour` 0..3, `fill` its width, 0..64 within its frame).
---@param x number
---@param y number
---@param fill integer
---@param colour integer
---@return boolean queued
function rood.draw.stat_bar(x, y, fill, colour) end

---Classic: a button's window as MAINMENU draws it behind a button and its word.
---@param x number
---@param y number
---@param w integer 0..320
---@param h integer 0..64
---@return boolean queued
function rood.draw.button_background(x, y, w, h) end

---@class rood.ClassicDrawPrimitive
---@field kind "tile" | "sprite" | "line" | "quad" | "area"
---@field vertices integer[][] Vertex arrays in the order x, y, BGR colour, u, v
---@field w? integer Rectangle width
---@field h? integer Rectangle height
---@field page? integer Texture page for a textured quad
---@field clut? integer Texture CLUT
---@field shaded? boolean
---@field textured? boolean
---@field semi? boolean
---@field raw? boolean
---@field call? integer The record call a quad or area draws (MENUF's: 1 + its index), so a presenter's layout finds its picture; 0 none

---Classic: queue up to two primitives together at the current layer. Pass nil to leave a draw mode unchanged.
---@param mode integer | nil Draw mode before the primitives
---@param after integer | nil Draw mode after the primitives
---@param first? rood.ClassicDrawPrimitive
---@param second? rood.ClassicDrawPrimitive
---@return boolean queued
function rood.draw.draw_run(mode, after, first, second) end

---Classic: read a rectangle of image `name` (its own words, 1..1024 of them) into the draw's own buffer.
---@param name string an image's name (e.file.palette)
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@return boolean queued
function rood.draw.image_store(name, x, y, w, h) end

---Classic: write `pixels` (a string of `w * h` 16-bit words, little-endian) to a rectangle of image `name`; or, given
---only a record's upload handle (`e.load.uploads[i].pixels`), make that upload again where the game made it.
---@param name string | integer an image's name (e.file.location_palette), or an upload handle
---@param x? integer
---@param y? integer
---@param w? integer
---@param h? integer
---@param pixels? string
---@return boolean queued
function rood.draw.image_load(name, x, y, w, h, pixels) end

---Classic: put the last read back.
---@return boolean queued
function rood.draw.image_restore() end

---Classic, immediate draws: the next command, a `d.draw_run` of one sprite, is a printer's glyph `code` at `x, y` with `advance`
---(`code` -1 a space). Before any other command it is dropped (logged once).
---@param code integer
---@param x number
---@param y number
---@param advance integer 0..64
---@return boolean queued
function rood.draw.text_glyph(code, x, y, advance) end

---Classic: text in the text boxes' font by the game's printer (`style` 0..15; `step` 1..64 moves the
---pen that far a glyph). `s` is the menu charset or a table of its codes (0..0xE6, at most 64).
---Returns the pen after it.
---@param s string | integer[]
---@param x number
---@param y number
---@param style integer
---@param step? integer
---@return number pen
function rood.draw.font_text(s, x, y, style, step) end

---Classic: that pen, nothing drawn.
---@param s string | integer[]
---@param x number
---@return number pen
function rood.draw.font_width(s, x) end

---Classic: a text box's frame by the game's own routine on a copy of box `descriptor.box`.
---@param x number
---@param y number
---@param w number
---@param h number
---@param descriptor rood.FrameDescriptor
---@return boolean queued
function rood.draw.frame(x, y, w, h, descriptor) end

---Classic: a text box's band across the screen (the name window's) on a copy of box `box`.
---@param box integer 0..7
---@param descriptor rood.BandDescriptor
---@return boolean queued
function rood.draw.band(box, descriptor) end

---Classic (box_text): one glyph of the text boxes' font by the game's printer.
---@param code integer 0..255
---@param x number
---@param y number
---@param font integer 0 or 1
---@param style integer 0..7
---@param brightness integer 0..0x1FF
---@return boolean queued
function rood.draw.char(code, x, y, font, style, brightness) end

---Classic (target_row): a target row's plate, one packet: a black tile, then a dithered gradient from
---the PS1 colour word `left` to `right`.
---@param x number
---@param y number
---@param w number
---@param h number
---@param left integer
---@param right integer
---@param shadow_x number
---@param shadow_y number
---@param shadow_w number
---@param shadow_h number
---@return boolean queued
function rood.draw.plate(x, y, w, h, left, right, shadow_x, shadow_y, shadow_w, shadow_h) end

---Classic (target_line): a leader line by the game's own routine.
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param count integer -64..64
---@param left? boolean
---@return boolean queued
function rood.draw.leader(x0, y0, x1, y1, count, left) end

---Classic (image): a portrait or still by the game's own drawer.
---@param image integer 0..2
---@param drawer integer 0..2
---@param clut integer
---@return boolean queued
function rood.draw.image(image, drawer, clut) end

---Classic: the game's text box window (stone body, frame, shadow); brightness 1 a selected box.
---@param x number
---@param y number
---@param w number
---@param h number
---@param brightness? number
---@return boolean queued
function rood.draw.window(x, y, w, h, brightness) end

---Classic, a plugin's own screen: a menu row by the game's own emit, built from the fields
---(x, y, w, text, icon, material, selected, gradient, color, invert, background, count, max, scroll,
---outset, unselectable); a field not listed raises. See Extensions.md.
---@param row table
---@return boolean queued
function rood.draw.menu_item(row) end

---Classic: the words under INFORMATION, set by the game's own routine when `text` changes; `\n` splits
---the two lines.
---@param text string
---@return boolean queued
function rood.draw.information(text) end

---Classic: the menus' pointing hand at animation `step` (0..15).
---@param x number
---@param y number
---@param step? integer
---@return boolean queued
function rood.draw.cursor(x, y, step) end

---Classic: the status display's bar filled value / max.
---@param x number
---@param y number
---@param value integer
---@param max integer
---@param pool? "hp" | "mp" | "risk"
---@return boolean queued
function rood.draw.bar(x, y, value, max, pool) end

---Classic: the game's raw printer as the game calls it (`$` centres on `x`, `#` right-aligns);
---`word` the PS1 colour word; `typeset` how ui_text sets it.
---@param s string
---@param x number
---@param y number
---@param word integer
---@param typeset? rood.TextRawTypeset
---@return boolean queued
function rood.draw.text_raw(s, x, y, word, typeset) end

---Where the commands that follow sit in 16:9.
---@param where rood.Anchor
function rood.draw.anchor(where) end

---Classic: the screen edge the commands that follow hold in 16:9.
---@param where rood.Edge
function rood.draw.edge(where) end

---Classic: the ordering-table slot the commands that follow link into (bytes from
---`vs_scratch.unk4`, -64..64, a multiple of 4; `"unk8", bytes` from `vs_scratch.unk8`; nil the
---kind's own).
---@param slot? integer | "unk8"
---@param bytes? integer
function rood.draw.layer(slot, bytes) end

---Classic flavour: the commands that follow are drawn at opacity `v` (0..1); nil or 1 as they are.
---@param v? number
function rood.draw.opacity(v) end

---Classic flavour: the commands that follow draw at an opacity that runs from `a0` at screen line
---`y0` to `a1` at line `y1`; nil `a1`: whole.
---@param y0 number
---@param a0 number
---@param y1 number
---@param a1? number
function rood.draw.fade(y0, a0, y1, a1) end

---Classic: the HUD's digits (`vs_battle_renderValue`; font 0 small, 1 large, 2 the separator).
---Returns the pen the game's call leaves.
---@param font integer 0..2
---@param x number
---@param y number
---@param value integer
---@return number x
---@return number y
function rood.draw.value(font, x, y, value) end

---Classic: one digit.
---@param font integer 0..2
---@param x number
---@param y number
---@param digit integer 0..9
---@return boolean queued
function rood.draw.digit(font, x, y, digit) end

---The game's packed position arithmetic: `x, y` packed as the game packs them plus `delta`.
---@param x integer
---@param y integer
---@param delta integer
---@return integer x
---@return integer y
function rood.draw.xy(x, y, delta) end

---The plugin's own layer over the picture (one per plugin; nil removes it): `fn(d, view)` every
---presented frame, after the HUD and the menus. Coordinates are the picture's square pixels from
---its top-left. `{classic = true}`: drawn by the game's own frame with the classic primitives.
---@param fn? fun(d: rood.Draw, view: rood.PanelView)
---@param opts? rood.PanelOptions
function rood.draw.panel(fn, opts) end
