---@meta
-- Type stub for the `rood` table the game gives every plugin (pc/docs/Extensions.md; the bindings
-- are pc/src/lua/). Never loaded by the game: a language server reads it so that a plugin opened
-- in an editor has no undefined `rood`, completes its fields and checks its calls. The names are
-- held against the running game by pc/tests/lua_stub_test.py (it walks the real `rood`).
--
-- Files: rood.lua (this: the core, events, registry, storage, settings, menus, game queries),
-- rood_hud.lua (rood.hud, rood.draw and the elements), rood_photo.lua (the photo mode foundation),
-- rood_dev.lua (developer tools: rood.dev, rood.imgui), sandbox.lua (the base library a plugin has). A name written as
-- `function rood.a.b()` or `rood.a.b = value` is one the test checks.

---@alias rood.Capability
---| "fs.read"
---| "fs.write"
---| "net"
---| "exec"
---| "memory.read"
---| "memory.write"
---| "flags.write"
---| "native"
---| "game.pause"
---| "camera"
---| "post"
---| "ui.hide"
---| "capture"
---| "input.capture"
---| "dev.tools"

---@alias rood.PluginState "loaded" | "failed" | "disabled" | "off"

---The game's mode, as `rood.game.mode()` names it.
---@alias rood.GameMode "title" | "attract" | "cutscene" | "menu" | "battle" | "field" | "none"

---The bag's categories (menu extensions: `item.category`).
---@alias rood.ItemCategory "weapon" | "blade" | "grip" | "shield" | "armor" | "gem" | "misc"

---What a core effect answers: `ok`, or why not.
---@alias rood.EffectCode "ok" | "full" | "no_item" | "assembled" | "equipped" | "no_store" | "key" | "refused"

---The core's named effects a menu action may request (Extensions.md, "Menu extensions").
---@alias rood.EffectName "container.store_bag_item" | "container.store_loot_row" | "save.auto"

---The kinds of `rood.registry` the core itself reads.
---@alias rood.RegistryKind "menu.page" | "menu.item_action" | "menu.loot_organize" | "menu.take_all_hook" | "menu.data_save" | "menu.workshop_screen" | string

---The plugin's own manifest and what it holds (read only).
---@class rood.Plugin
---@field id string
---@field name string
---@field version string
---@field description string
---@field author string
---The plugin's folder.
---@field dir string
---Its storage folder (settings.json, store.json, `rood.storage.*_data`).
---@field data_dir string
---The API it was written for.
---@field api_version integer
---A plugin of the game's own (pc/plugins).
---@field shipped boolean
---An elevated capability is granted (not the photo mode's).
---@field elevated boolean
---What its manifest declares.
---@field capabilities string[]
---What the player granted (a declared capability is granted only for the code's hash).
---@field granted string[]
---Declared and not granted.
---@field missing string[]

---@class rood
---Every plugin's one global. Read only: its tables are locked.
rood = {}

---The game's version text.
---@type string
rood.version = ""

---The plugin API's version (this build: 1).
---@type integer
rood.api_version = 0

---@type rood.Plugin
---@diagnostic disable-next-line: missing-fields
rood.plugin = {}
rood.plugin.id = ""
rood.plugin.name = ""
rood.plugin.version = ""
rood.plugin.description = ""
rood.plugin.author = ""
rood.plugin.dir = ""
rood.plugin.data_dir = ""
rood.plugin.api_version = 0
rood.plugin.shipped = false
rood.plugin.elevated = false
rood.plugin.capabilities = {}
rood.plugin.granted = {}
rood.plugin.missing = {}

-- ---- log -------------------------------------------------------------------------------------

---Write to the game's log and the console (`print` does too).
---@param ... any
function rood.log(...) end

---As `log`, as a warning.
---@param ... any
function rood.warn(...) end

---As `log`, as an error (does not raise).
---@param ... any
function rood.error(...) end

-- ---- events ----------------------------------------------------------------------------------

---@class rood.TickEvent
---@field vsync integer The game's vsync count.
---@field game_time number Game seconds (stops while paused).

---@class rood.FrameEvent
---@field dt number Real seconds since the last presented frame.
---@field real_time number Real seconds since the first one.

---@class rood.PluginEvent
---@field id string

---@class rood.RegistryChangedEvent
---@field kind string
---@field id string
---@field action "register" | "remove"

---@class rood.InputActionEvent
---A port action's button pressed (`photo`: bind_key_photo F12, bind_pad_photo back+dpup).
---@field name string
---@field device "keyboard" | "pad"

---@class rood.RecoveredEvent
---A plugin loaded again after a fault disable.
---@field reason string
---@field by "action" | "cooldown"

---@class rood.PhotoReleasedEvent
---A photo hold given back by the core (`Escape` or `Start`, a reload, ...).
---@field what string
---@field reason string

---@class rood.PhotoCaptureResult
---@field id integer
---@field ok boolean
---@field path string
---@field width integer
---@field height integer
---@field scale integer
---@field error? string
---@field done? boolean While `status` is asked before it finished.

---Listen to an event. The core's: `tick`, `frame`, `plugin.loaded`, `plugin.unloaded`,
---`registry.changed`, `unload` (to the plugin itself), `input.action`, `plugin.recovered`,
---`photo.released`, `photo.capture`, `hud.<kind>` (once per appearance of the game's element);
---a plugin's own are namespaced (`my.plugin/changed`). `sender` is the emitting plugin's id
---(nil for the core's events). Returns a handle for `rood.off`.
---@overload fun(event: "tick", fn: fun(payload: rood.TickEvent, sender: string?)): integer
---@overload fun(event: "frame", fn: fun(payload: rood.FrameEvent, sender: string?)): integer
---@overload fun(event: "plugin.loaded" | "plugin.unloaded", fn: fun(payload: rood.PluginEvent, sender: string?)): integer
---@overload fun(event: "registry.changed", fn: fun(payload: rood.RegistryChangedEvent, sender: string?)): integer
---@overload fun(event: "unload", fn: fun(payload: table?, sender: string?)): integer
---@overload fun(event: "input.action", fn: fun(payload: rood.InputActionEvent, sender: string?)): integer
---@overload fun(event: "plugin.recovered", fn: fun(payload: rood.RecoveredEvent, sender: string?)): integer
---@overload fun(event: "photo.released", fn: fun(payload: rood.PhotoReleasedEvent, sender: string?)): integer
---@overload fun(event: "photo.capture", fn: fun(payload: rood.PhotoCaptureResult, sender: string?)): integer
---@overload fun(event: `hud.${rood.HudKind}`, fn: fun(payload: rood.HudElement, sender: string?)): integer
---@param event string
---@param fn fun(payload: any, sender: string?)
---@return integer handle
function rood.on(event, fn) end

---Stop listening. False when the handle is not this plugin's.
---@param handle integer
---@return boolean
function rood.off(handle) end

---Emit a namespaced event (`my.plugin/changed`; the name needs a `/`) to every listener, in every
---plugin. The payload is copied. Returns how many handlers ran.
---@param event string
---@param payload? any
---@return integer count
function rood.emit(event, payload) end

---@class rood.Timer
rood.timer = {}

---@class rood.TimerOptions
---@field clock? "game" | "real" `game` (the default) stops while paused.

---Run `fn` once after `seconds`. Returns an id for `cancel`.
---@param seconds number
---@param fn fun()
---@param opts? rood.TimerOptions
---@return integer id
function rood.timer.after(seconds, fn, opts) end

---Run `fn` every `seconds` (at least 1/240).
---@param seconds number
---@param fn fun()
---@param opts? rood.TimerOptions
---@return integer id
function rood.timer.every(seconds, fn, opts) end

---@param id integer
---@return boolean cancelled False when it is not this plugin's (or has run).
function rood.timer.cancel(id) end

---@class rood.Clock
rood.clock = {}

---Game seconds (stops while paused).
---@return number
function rood.clock.game() end

---Game seconds a count of game fields lasts (the field rate is data: pc/assets/game/clock.txt). A HUD element's
---`age` and `life` are in fields.
---@param fields number
---@return number
function rood.clock.seconds(fields) end

---Real seconds since the first frame.
---@return number
function rood.clock.real() end

---Seconds left of the running call's budget, on the budget's own clock (the thread's CPU time; Windows: the monotonic clock),
---the host's work excluded; nil outside a budgeted call. A handler doing its work in pieces stops before a piece would not fit.
---@return number?
function rood.clock.budget() end

-- ---- registry --------------------------------------------------------------------------------

---@class rood.RegistryEntry
---@field kind string
---@field id string `<plugin id>/<name>`
---@field owner string The registering plugin.
---@field group? string
---@field after string[] Ids or `group:<name>`.
---@field before string[]
---@field data any A copy of what was registered.

---@class rood.RegistryOptions
---Ids or `group:<name>` (one, or a list of at most 32): this entry is placed after them.
---@field after? string | string[]
---@field before? string | string[]
---@field group? string

---@class rood.Registry
rood.registry = {}

---Register `data` under `kind` with an id in the plugin's namespace. Gone when the plugin unloads.
---Registers for `menu.page`, `menu.item_action`, `menu.loot_organize`, `menu.take_all_hook`, `menu.workshop_screen` are
---read by the menus; see `rood.MenuItemAction` and friends.
---@param kind rood.RegistryKind
---@param id string `<plugin id>/<name>`
---@param data? any Plain data and the plugin's own functions.
---@param opts? rood.RegistryOptions
---@return string id
function rood.registry.register(kind, id, data, opts) end

---@param kind string
---@param id string
---@return rood.RegistryEntry?
function rood.registry.get(kind, id) end

---Every entry of a kind in order (`after` / `before` applied).
---@param kind string
---@param opts? { group: string }
---@return rood.RegistryEntry[]
function rood.registry.list(kind, opts) end

---Remove one of this plugin's own.
---@param kind string
---@param id string
---@return boolean removed
function rood.registry.remove(kind, id) end

---The kinds in use and their entry counts.
---@return table<string, integer>
function rood.registry.kinds() end

-- ---- storage ---------------------------------------------------------------------------------

---@class rood.Storage
rood.storage = {}

---A value kept in the plugin's store (plain data, 1 MB in all).
---@param key string
---@return any
function rood.storage.get(key) end

---@param key string
---@param value any Plain data (nil removes it).
function rood.storage.set(key, value) end

---@param key string
function rood.storage.remove(key) end

---@return string[] keys Sorted.
function rood.storage.keys() end

---Write the store now (it is written within a second of a change anyway).
---@return boolean ok
function rood.storage.flush() end

---Read a file of the plugin's own folder (no `..`, no links out).
---@param path string
---@return string? text
---@return string? error
function rood.storage.read(path) end

---Read a file of the plugin's data folder (not store.json or settings.json).
---@param path string
---@return string? text
---@return string? error
function rood.storage.read_data(path) end

---Write a file of the plugin's data folder (at most 1 MB; store.json and settings.json are reserved).
---@param path string
---@param text string
---@return boolean ok
function rood.storage.write_data(path, text) end

---@return string[] names
function rood.storage.list_data() end

-- ---- plugins ---------------------------------------------------------------------------------

---@class rood.PluginListing
---@field id string
---@field name string
---@field description string
---Switchable by the player in Options > Plugins (the manifest says `optional`).
---@field optional boolean
---@field enabled boolean
---@field state rood.PluginState

---@class rood.Plugins
rood.plugins = {}

---Every plugin found.
---@return rood.PluginListing[]
function rood.plugins.list() end

---Turn an optional plugin on or off (settings.cfg's `plugin_enabled`; applied at once). Only shipped
---plugins may call it, and the target must be optional.
---@param id string
---@param enabled boolean
function rood.plugins.set_enabled(id, enabled) end

-- ---- capabilities that need a grant ---------------------------------------------------------

---@class rood.Fs
---Exists with `fs.read` / `fs.write`: the plugin's folder and the folders granted.
rood.fs = {}

---@param path string
---@return string? text
---@return string? error
function rood.fs.read(path) end

---@param path string
---@return boolean
function rood.fs.exists(path) end

---@param path string
---@return string[]? names
---@return string? error
function rood.fs.list(path) end

---@param path string
---@param text string
---@return boolean ok
function rood.fs.write(path, text) end

---@param path string
---@return boolean removed
function rood.fs.remove(path) end

-- Granted and not implemented yet: each raises "not available in this version".

---@class rood.Net
rood.net = {}

---Not available in this version (the `net:<host>` capability is declared only).
---@param url string
function rood.net.request(url) end

---@class rood.Exec
rood.exec = {}

---Not available in this version (the `exec` capability is declared only).
---@param ... any
function rood.exec.run(...) end

---@class rood.Memory
rood.memory = {}

---Not available in this version (the `memory.read` capability is declared only).
---@param ... any
function rood.memory.read(...) end

---Not available in this version (the `memory.write` capability is declared only).
---@param ... any
function rood.memory.write(...) end

---@class rood.Flags
rood.flags = {}

---Not available in this version (the `flags.write` capability is declared only).
---@param ... any
function rood.flags.write(...) end

---@class rood.Native
rood.native = {}

---Not available in this version (the `native` capability is declared only).
---@param ... any
function rood.native.load(...) end

-- ---- settings --------------------------------------------------------------------------------

---What a setting holds: a boolean (toggle), a number (slider), the choice's id (choice), or a table of
---numbers (a colour). Which one depends on the setting, so the type is not narrowed.
---@alias rood.SettingValue any

---@class rood.SettingChoice
---@field id string
---@field label string
---@field available boolean
---@field reason? string

---@class rood.SettingInfo
---One setting as `rood.settings.list` shows it.
---@field id string `"skip_intro"`, `"<kind>/<field>"` or `"plugin:<id>/<name>"`.
---@field label string
---@field help string
---@field kind string `choice`, `toggle`, `slider`, `action`, `binding`, `info` (System rows) or a schema type.
---@field page string
---@field source string
---@field value rood.SettingValue
---@field text? string
---@field enabled? boolean
---@field reason? string
---@field game_option? boolean
---@field min? number
---@field max? number
---@field step? number
---@field default? rood.SettingValue
---@field choices? rood.SettingChoice[]

---@class rood.SettingSpec
---@field type "number" | "integer" | "boolean" | "enum" | "colour" | "color"
---@field label? string
---@field help? string
---@field category? string
---@field unit? string
---@field min? number Needed for `number` and `integer`.
---@field max? number
---@field step? number
---@field default? boolean | number | string | number[]
---@field options? string[] Needed for `enum`.

---@class rood.Settings
---System rows (`"skip_intro"`), schema kinds (`"<kind>/<field>"`), the plugin's own
---(`"plugin:<id>/<name>"`; another plugin's are read and watched, never changed); settings.cfg keys
---without a row are read and watched only.
rood.settings = {}

---@param id string
---@return rood.SettingValue
function rood.settings.get(id) end

---Change a setting (validated by its own metadata); returns the value now.
---@param id string
---@param value rood.SettingValue
---@return rood.SettingValue
function rood.settings.set(id, value) end

---Put a plugin setting back to its default (System rows have no recorded default).
---@param id string
---@return rood.SettingValue
function rood.settings.reset(id) end

---Run an action row.
---@param id string
---@return boolean
function rood.settings.run(id) end

---@param filter? { page: string }
---@return rood.SettingInfo[]
function rood.settings.list(filter) end

---@return { id: string, title: string }[]
function rood.settings.pages() end

---Define one of the plugin's own settings. Returns its id (`plugin:<plugin id>/<name>`).
---@param name string 1 to 48 letters, digits and `_`.
---@param spec rood.SettingSpec
---@return string id
function rood.settings.define(name, spec) end

---Call `fn(value)` when the setting changes. Returns a handle.
---@param id string
---@param fn fun(value: rood.SettingValue)
---@return integer handle
function rood.settings.on_change(id, fn) end

---@param handle integer
---@return boolean
function rood.settings.off_change(handle) end

-- ---- tests -----------------------------------------------------------------------------------

---@class rood.Test
---Lua tests of a plugin (`tests/*.lua`; Extensions.md, "Testing"). Cases run as coroutines.
rood.test = {}

---@param name string
---@param fn fun()
function rood.test.case(name, fn) end

---Deep equality.
---@param actual any
---@param expected any
---@param msg? string
function rood.test.eq(actual, expected, msg) end

---@generic T
---@param value T
---@param msg? string
---@return T
function rood.test.ok(value, msg) end

---@param actual number
---@param expected number
---@param eps? number Default 1e-6.
---@param msg? string
function rood.test.near(actual, expected, eps, msg) end

---`fn` must raise; `pattern` (a Lua pattern) must match its message. Returns the message.
---@param fn fun()
---@param pattern? string
---@param msg? string
---@return string error
function rood.test.raises(fn, pattern, msg) end

---@param reason? string
function rood.test.skip(reason) end

---Yield for `ticks` game ticks (the case waits; default 1).
---@param ticks? integer
function rood.test.wait(ticks) end

-- ---- menu pages (the Option screens) ---------------------------------------------------------

---@alias rood.MenuWhere "classic" | "modern" | "all"

---A row of a page: a setting key, or a table with exactly one of `setting`, `define`, `header`,
---`page`, `action` (or `help` alone: a line of help).
---@class rood.MenuRow
---@field setting? string A catalog key (`rood.settings.list()`).
---@field define? string A setting defined in place (with `rood.SettingSpec`'s fields, `kind` for `type`).
---@field header? string
---@field page? string A link to a page id (local names are this plugin's).
---@field action? string A core action (`settings.save`, `plugins.reload`) or this plugin's (`rood.menu.action`).
---@field label? string
---@field help? string
---@field where? rood.MenuWhere
---@field preview? boolean
---@field kind? "toggle" | "choice" | "slider" With `define`.
---@field default? boolean | number | string
---@field min? number
---@field max? number
---@field step? number
---@field options? string[]

---@class rood.MenuPage
---@field id string A slug (1-32 of a-z 0-9 _ -).
---@field title string 1-24 characters the game's font has.
---@field help? string
---@field rows (string | rood.MenuRow)[] At most 64.
---@field after? string
---@field before? string
---@field parent? string
---@field group? string Default `plugins`; `system` is the shipped pages'.

---@class rood.MenuPageInfo
---@field id string
---@field title string
---@field help string
---@field source string
---@field group string
---@field parent string
---@field depth integer

---@class rood.MenuRowInfo
---@field id string
---@field form string
---@field kind string
---@field label string
---@field help string
---@field text string
---@field enabled boolean
---@field reason string
---@field page string
---@field where string
---@field preview boolean

---@class rood.MenuActionInfo
---@field id string
---@field label string
---@field help string
---@field owner string
---@field plugin_ok boolean

---@class rood.MenuActionOptions
---@field label? string
---@field help? string

---@class rood.MenuStyle
---@field classic? table<string, number | boolean> `row_x`, `row_w`, `value_x`, `uppercase`, `toggle_gap`, `bar_colour`, `bar_width`, `lit`, `other`, `help_width`, `help_seconds`, `help_lines`
---@field confirm? table<string, number> `seconds`

---@class rood.Menu
rood.menu = {}

---Define (or redefine in place) a page `"<plugin id>/<id>"`. Raises on a bad definition.
---@param page rood.MenuPage
---@return string id
function rood.menu.page(page) end

---A function the player runs from a row `{ action = name }`. Returns `"<plugin id>/<name>"`.
---@param name string
---@param fn fun()
---@param opts? rood.MenuActionOptions
---@return string id
function rood.menu.action(name, fn, opts) end

---Remove one of this plugin's pages.
---@param id string
---@return boolean
function rood.menu.remove(id) end

---@return rood.MenuPageInfo[]
function rood.menu.pages() end

---The rows a screen shows for a page now.
---@param id string
---@param where? rood.MenuWhere
---@return rood.MenuRowInfo[]
function rood.menu.rows(id, where) end

---The core's actions (`plugin_ok`) and the plugins'.
---@return rood.MenuActionInfo[]
function rood.menu.actions() end

---The page model's change counter.
---@return integer
function rood.menu.generation() end

---The Option screens' look and feel (only rood.options sets it). No argument: the values.
---@param style? rood.MenuStyle
---@return rood.MenuStyle
function rood.menu.style(style) end

-- ---- menu extensions (registry kinds) --------------------------------------------------------

---@class rood.BagItem
---An item of the bag, for `menu.item_action`.
---@field category rood.ItemCategory
---@field slot integer The bag record, 0-based.

---@class rood.LootRow
---A row of the loot's own inventory, for `menu.loot_organize` and `menu.take_all_hook`.
---@field category rood.ItemCategory
---@field record integer

---Registered as `rood.registry.register("menu.item_action", id, entry, {after = ...})`: a row of
---the Items action list (the classic MENU3 and MENUB's Organize inventory, the modern Items and
---Loot screens). `after` defaults to `core/move`; at most two rows.
---@class rood.MenuItemAction
---@field label string
---@field help? string
---Read only: `ok` (a missing function means enabled) and the reason shown when not.
---@field state? fun(item: rood.BagItem): boolean, string?
---@field run fun(item: rood.BagItem) Changes the game only by requesting a core effect.

---`menu.loot_organize`: the loot's Organize menu, for a row the bag has no room for (one row).
---@class rood.MenuLootOrganize
---@field label string
---@field help? string
---@field state? fun(item: rood.LootRow): boolean, string?
---@field run fun(item: rood.LootRow)

---`menu.take_all_hook`: Take all would leave rows behind. The first hook decides.
---@class rood.MenuTakeAllHook
---A question for the game's Yes / No frame (`\n` breaks a line), or nil to leave it.
---@field ask fun(left: rood.LootRow[]): string?
---Called for each row left, when the player says Yes.
---@field apply fun(row: rood.LootRow)

---`menu.data_save`: DATA > Save away from a save point. Only the first registered is asked.
---@class rood.MenuDataSave
---nil: not offered, the row stays the original's grey. Else `ok`, and when not the reason shown on its help line. The core
---also refuses whatever `rood.game.save_safe` refuses.
---@field state fun(): boolean?, string?

---`menu.workshop_screen`: a screen that replaces Setup > Combine and the modern Workshop's Combine. Only the
---first registered is honoured. `rood.game.effect.run` is allowed in all four functions.
---@class rood.MenuWorkshopScreen
---Once, when the screen opens. `look`: "classic" or "modern".
---@field open? fun(look: "classic"|"modern")
---Each pressed edge of the pad: "cross", "circle", "square", "up", "down", "left", "right", "l1", "r1", "l2", "r2",
---"start", "select" (never "triangle": it closes the menu).
---@field button? fun(name: string)
---Every frame while open: "running" (or nil), "back" (to the Setup list / the Workshop's commands) or "classic" (the original Combine).
---@field tick fun(): "running"|"back"|"classic"|nil
---Once, whichever way the screen ends (back, classic, Triangle, the menu closing).
---@field close? fun()

---@class rood.EffectArgs
---@field category? rood.ItemCategory The storage effects take it.
---@field slot? integer For `container.store_bag_item`.
---@field record? integer For `container.store_loot_row`.
---@field slots? integer For `save.auto`: how many files, 1 to 20; 0 drops the one asked for.

-- ---- game queries ----------------------------------------------------------------------------

---@class rood.Vec3
---@field x number
---@field y number
---@field z number

---@class rood.AshleyStatus
---@field name string The game's word.
---@field buff boolean
---@field seconds number

---Ashley's HUD record and actor (`rood.game.ashley`).
---@class rood.Ashley
---@field hp integer
---@field max_hp integer
---@field mp integer
---@field max_mp integer
---@field risk integer
---@field str integer
---@field int integer
---@field agl integer
---@field position rood.Vec3
---@field facing number
---@field battle boolean The weapon is drawn.
---@field statuses rood.AshleyStatus[]

---@class rood.RoomInfo
---@field zone integer
---@field room integer
---@field area string
---@field name string

---A row of the classic menus (`vs_battle_menuItems`).
---@class rood.GameMenuRow
---@field id integer
---@field state integer
---@field x integer
---@field y integer
---@field w integer
---@field background integer
---@field target_x integer
---@field target_y integer
---@field selected boolean
---@field unselectable boolean
---@field invert boolean
---@field scrollable boolean
---@field gradient integer
---@field anim integer
---@field button integer
---@field icon integer
---@field outset integer
---@field material integer
---@field color integer
---@field count integer
---@field max integer
---@field page integer
---@field text string Decoded.
---@field glyphs integer[] The codes the game set.
---@field sub any

---@class rood.GameMenuCursor
---@field row integer
---@field page integer
---@field sub_menu integer
---@field row_info integer
---@field rows integer
---@field list_open boolean
---@field list_row integer
---@field row_offset integer
---@field memory_row integer
---@field memory_page integer

---The classic menus' model (battle builds; `pc/src/classic/menu_model.h`).
---@class rood.GameMenu
---@field menu integer
---@field screen integer
---@field loaded boolean
---@field submenu integer
---@field hidden boolean
---@field rows rood.GameMenuRow[]
---@field cursor rood.GameMenuCursor
---@field command integer
---@field command_next integer
---@field fade integer
---@field fade_in integer
---Text box 7 while it is up.
---@field info? string

---@class rood.Count
---@field count integer
---@field capacity integer

---A bag record of the misc kinds.
---@class rood.MiscRecord
---@field kind "item" | "key" | "sigil"
---@field record integer
---@field id integer
---@field name string
---@field count integer

---A part (a record): the fields its kind has (Extensions.md, "Player state").
---@class rood.Part
---@field kind "weapon" | "blade" | "grip" | "shield" | "armor" | "accessory" | "gem" | "item" | "key" | "sigil"
---@field record integer From 1, in the game's array of that kind.
---@field id integer
---@field name string
---@field count? integer
---@field material? string
---@field category? string
---@field dp? integer
---@field dp_max? integer
---@field pp? integer
---@field pp_max? integer
---@field str? integer
---@field int? integer
---@field agl? integer
---@field classes? { human: integer, beast: integer, undead: integer, phantom: integer, dragon: integer, evil: integer }
---@field affinities? { physical: integer, air: integer, fire: integer, earth: integer, water: integer, light: integer, dark: integer }
---@field types? { blunt: integer, edged: integer, piercing: integer }
---@field damage_type? "blunt" | "edged" | "piercing"
---@field range? integer
---@field risk? integer
---@field two_handed? boolean
---@field gem_slots? integer
---A blade, grip or gem: the weapon it is part of.
---@field weapon? integer
---A gem: the shield it is set in.
---@field shield? integer
---@field equipped? boolean
---A stored part or a template: the record as the game stores it (hex).
---@field raw? string
---Storage: the gems fetching it brings (a shield's, or a weapon-locked blade's weapon's).
---@field stored_gems? integer
---Storage, a weapon-locked blade: its weapon's grip as `grip_fits` takes it.
---@field grip? { raw: string, gem_slots: integer }
---@field template? boolean A stand-in from `rood.game.template`.
---@field where? "equipped" | "bag"
---@field slot? string The slot it is equipped on.
---@field quick? integer The quick-swap slot.
---A weapon: its parts.
---@field blade? rood.Part
---@field grip? rood.Part
---@field gems? rood.Part[]

---@class rood.Inventory
---@field counts table<"weapons" | "blades" | "grips" | "shields" | "armor" | "gems" | "misc", rood.Count>
---@field items rood.MiscRecord[]
---@field keys rood.MiscRecord[]
---@field sigils rood.MiscRecord[]
---@field blades rood.Part[]
---@field grips rood.Part[]
---@field gems rood.Part[]

---@class rood.Equipment
---An empty slot is absent.
---@field weapon? rood.Part
---@field shield? rood.Part
---@field right_arm? rood.Part
---@field left_arm? rood.Part
---@field head? rood.Part
---@field body? rood.Part
---@field legs? rood.Part
---@field accessory? rood.Part

---@class rood.Workshop
---@field number integer 1..6
---@field name string
---@field materials string[]

---@class rood.Labels
---@field classes string[]
---@field affinities string[]
---@field types string[]

---@class rood.CombineInput
---A part from the queries (a part of `rood.game.storage()` or `rood.game.template()` by its `raw`), or `{kind = "blade", record = 3}`.
---@field kind string
---@field record integer

---@class rood.CombineResult
---@field kind string
---@field first { record: integer, name: string }
---@field second { record: integer, name: string }
---@field allowed boolean Whether the current workshop would do it.
---@field why? string
---@field result rood.Part

---@class rood.Game
rood.game = {}

---Nil, or Ashley's HUD record and actor.
---@return rood.Ashley?
function rood.game.ashley() end

--- Effective status update counts by timing ID after startup.
---@return table<string, integer>?
function rood.game.status_timings() end

--- Effective applicability masks and limb rules by field ID after startup.
---@return table<string, integer>?
function rood.game.status_rules() end

--- Effective Break Art kill thresholds by weapon category and art index after startup.
---@return table<string, integer>?
function rood.game.break_art_learning() end

--- Effective battle ability total-kill thresholds by progression index after startup.
---@return table<string, integer>?
function rood.game.battle_ability_learning() end


---@return rood.GameMode
function rood.game.mode() end

---@return rood.RoomInfo?
function rood.game.room() end

---The first-person view.
---@return boolean
function rood.game.first_person() end

---Nil (no menu frame), or the classic menus' model.
---@return rood.GameMenu?
function rood.game.menu() end

---Why the game cannot be saved now, as `rood.game.save_safe()` names it (`ok`: it can).
---@alias rood.SaveReason
---| "ok"
---| "no_room"
---| "warped"
---| "event"
---| "game_over"
---| "disabled"
---| "menu"
---| "time_attack"
---| "timer"
---| "hostile"
---| "falling"
---| "climbing"
---| "carrying"
---| "on_crate"
---| "trap"
---| "busy"
---| "drops"
---| "room_state"

---Whether the game can be saved now, on a save point or not, and why not. With a menu open: the field under it.
---@return boolean ok
---@return rood.SaveReason code
function rood.game.save_safe() end

---The photo mode's pause holds the game (or was asked for).
---@return boolean
function rood.game.paused() end

---Nil (no player), or the bag's records.
---@return rood.Inventory?
function rood.game.inventory() end

---The weapons in the menus' order.
---@return rood.Part[]?
function rood.game.weapons() end

---@return rood.Part[]?
function rood.game.shields() end

---Body armour.
---@return rood.Part[]?
function rood.game.armour() end

---@return rood.Part[]?
function rood.game.accessories() end

---@return rood.Equipment?
function rood.game.equipment() end

---Nil when not in a workshop.
---@return rood.Workshop?
function rood.game.workshop() end

---@return rood.Labels
function rood.game.labels() end

---The result the game would produce (its own code, on copies), or nil and why.
---@param a rood.Part | rood.CombineInput
---@param b rood.Part | rood.CombineInput
---@return rood.CombineResult?
---@return string? why
function rood.game.combine(a, b) end

---What `combine(a, b)` makes, without the table (for a search that asks thousands of pairs): the result's name, its
---material (nil: none), whether the current workshop would do it, the record as the game would store it (hex), the
---first's and the second's records, the result's class word (nil: unknown); or nil and why, as `combine`.
---@param a rood.Part | rood.CombineInput
---@param b rood.Part | rood.CombineInput
---@return string? name
---@return string? material_or_why
---@return boolean? allowed
---@return string? raw
---@return integer? first
---@return integer? second
---@return string? category
function rood.game.combine_key(a, b) end

---Whether a grip (a bag part or its record, or the `grip` of a stored weapon's blade) fits a blade given by its `raw` (a combine's `raw`, or a part of the storage): the
---assemble check's rule, so a plan can tell before the blade exists. Nil when it cannot say.
---@param grip rood.Part | integer
---@param blade { raw: string }
---@return boolean?
function rood.game.grip_fits(grip, blade) end

---A stand-in for an item the player does not own: the template `id` (the game's row: a blade's item id, a shield's or
---armour's subId) in `material` 1..7, every stat zero, with its `raw`, record 0 and `template = true`. Give a copy of it
---a `record` of your own (it is the stand-in's identity in `combine`: two of one record are refused) to combine it. Nil
---when the game has no such template.
---@param kind "blade" | "shield" | "armor"
---@param id integer
---@param material integer
---@return rood.Part?
function rood.game.template(kind, id, material) end

---Every combination the Combine screen allows here (empty outside a workshop).
---@return rood.CombineResult[]
function rood.game.craftable() end

---The resident container's blades, shields and armor (accessories are armor of kind `accessory`), in the store's order: parts with
---`storage = true`, `where = "storage"`, `record` the store position, `category` the container's category (0..6), `category_name` the
---game's word, `raw` the record as the game stores it (hex: what `combine` reads), for a weapon's blade `weapon` and `grip`
---`{raw, gem_slots}`, and `stored_gems`. Nil and `"no_store"` when the game holds no container for the journey.
---@return rood.Part[]?
---@return string? why
function rood.game.storage() end

---The resident container's records and room per category, by the bag's names (`weapons`, `blades`, `grips`, `shields`,
---`armor`, `gems`, `misc`), each `{count, capacity}`; nil and `"no_store"` when the game holds no container.
---@return table<string, { count: integer, capacity: integer }>?
---@return string? why
function rood.game.storage_counts() end

---@class rood.GameWorkshopScreen
---The game's own pieces a `menu.workshop_screen` drives: its stat panels, category strip and sort list. All but `open` and `sorting` work
---only inside the screen's `open`, `button` and `tick` while it is open. `kind` is `"blade"`, `"shield"` or `"armor"`; a record is a
---part's hex `raw`.
rood.game.workshop_screen = {}

---Whether the screen is open (the game closes it when the menu is left any way, a reset to the title too).
---@return boolean
function rood.game.workshop_screen.open() end

---The DP / PP gauges, class / affinity / type page and ORG / EQP numbers show that record; no arguments: zeroes them.
---@param kind? "blade" | "shield" | "armor"
---@param raw? string
function rood.game.workshop_screen.stats(kind, raw) end

---The Items screens' category strip slides in with that kind's icon lit; no arguments: out.
---@param kind? "blade" | "shield" | "armor"
function rood.game.workshop_screen.category(kind) end

---The stat panels slide in or out.
---@param on boolean
function rood.game.workshop_screen.panels(on) end

---Opens the bag's sort list for a kind with one row more after By name: the screen's own (`label` at most 25 glyphs, `help`). Returns whether it opened.
---@param kind "blade" | "shield" | "armor"
---@param label string
---@param help string
---@return boolean
function rood.game.workshop_screen.sort_open(kind, label, help) end

---Nil while the list is open; then false (left without a choice) or the criterion: the game's sort stat id, 57 By name, 1000 the screen's own row.
---@return integer | false | nil
function rood.game.workshop_screen.sort_poll() end

---Whether the sort list is open.
---@return boolean
function rood.game.workshop_screen.sorting() end

---The number the bag's sort orders that record by under that criterion (highest first).
---@param kind "blade" | "shield" | "armor"
---@param stat integer
---@param raw string
---@return integer
function rood.game.workshop_screen.sort_value(kind, stat, raw) end

---The modern hand-off's layout (the Workshop tab's plugin screen): `x`, `y` are where layout (0, 0) is, in panel pixels; `unit` the panel pixels a layout
---unit is; `w`, `h` the layout's size (960 or 1280 by 720 at 100 % `ui_scale`); `top` the body's top in layout units, below the sub-tab strip;
---`prompts` how many plugin prompts are set. Nil while the hand-off is not drawing (the classic look, or closed). Safe to call from `draw`.
---@return { x: number, y: number, unit: number, w: number, h: number, top: number, prompts: integer } | nil
function rood.game.workshop_screen.frame() end

---The modern footer's prompts, drawn before Triangle's "Exit menu", and the breadcrumb's parts after "Combine". Each prompt is `{button, text}` or
---`{button, button2, text}` (button names as `d.glyph`'s); at most 5, more raise. `crumb` holds at most 3 strings. Strings are cut at 31 bytes.
---nil clears both. Cleared when the screen closes. A click on a prompt calls the screen's `button` as the pad does (of two buttons: the icon
---clicked, the text the second).
---@param list { [integer]: string[] }|nil
---@param crumb? string[]
function rood.game.workshop_screen.prompts(list, crumb) end

---The game's sort criteria of that kind, in its list's order (By name and the screen's own row are not among them). `name` and `help` are the
---Items screen's, as the game words them.
---@param kind "blade" | "shield" | "armor"
---@return { stat: integer, name: string, help: string }[]
function rood.game.workshop_screen.sort_criteria(kind) end

---@class rood.GameEffects
---Core effects a menu action may request. `check` only asks; `run` works only inside an
---action's `run` or a hook's `apply` (elsewhere it raises), but for `save.auto`, which only asks.
rood.game.effect = {}

---@param name rood.EffectName
---@param args rood.EffectArgs
---@return boolean ok
---@return rood.EffectCode code
function rood.game.effect.check(name, args) end

---@param name rood.EffectName
---@param args rood.EffectArgs
---@return boolean ok
---@return rood.EffectCode code
function rood.game.effect.run(name, args) end

-- ---- rood.effects --------------------------------------------------------------------------

---A point in the battle's world, `{x, y, z}` (game units, integers).
---@alias rood.EffectPoint integer[]

---@class rood.EffectPatch
---@field rows integer 2..9
---@field cols integer 2..16
---Rows * cols points, row by row.
---@field points rood.EffectPoint[]
---Join the last column to the first (a ring).
---@field wrap? boolean
---One colour for the patch (no per-row blend, semi-transparent).
---@field flat? boolean
---A colour 0xBBGGRR for every row, or one per row.
---@field rgb? integer | integer[]
---The texel rectangle spread over the cells: u0, width, v0, height.
---@field uv? integer[]
---@field tpage? integer
---@field clut? integer
---Added to the cells' ordering depth (further away when positive).
---@field depth_add? integer

---@class rood.EffectQuad
---@field points rood.EffectPoint[] four corners
---@field rgb? integer
---@field uv? integer[] u0, v0, u1, v1

---@class rood.EffectQuads
---@field quads rood.EffectQuad[] 1..64
---@field tpage? integer
---@field clut? integer
---@field textured? boolean

rood.effects = {}

---Draw a patch of world points in battle, every frame, until it is replaced or removed. Returns false when there is no room (32 in all).
---@param id string
---@param patch rood.EffectPatch
---@return boolean
function rood.effects.patch(id, patch) end

---Draw a list of quads in battle, every frame, until replaced or removed.
---@param id string
---@param quads rood.EffectQuads
---@return boolean
function rood.effects.quads(id, quads) end

---@param id string
function rood.effects.remove(id) end

---Remove all of this plugin's (they also go when it unloads).
function rood.effects.clear() end

---Effective item catalog values, indexed by original item, help, or category ID (starting at zero).
---@param group "names"|"help"|"category_ends"
---@return table<integer, string|integer>|nil
function rood.game.item_catalog(group) end

---Effective material stat modifiers and workshop material masks by catalog field ID.
---@return table<string, integer>|nil
function rood.game.material_catalog() end

---Effective workshop recipe matrix cells and result fields by catalog field ID.
---@return table<string, integer>|nil
function rood.game.workshop_catalog() end

-- ---------------------------------------------------------------- rood.data (Extensions.md "Data layers")

rood.data = {}

---The effective document at `path` (the base and every layer over it) as a read-only table.
---@param path string
---@return table? doc
---@return string? reason nil doc: why (no base)
function rood.data.get(path) end

---The base document alone.
---@param path string
---@return table? doc
---@return string? reason
function rood.data.base(path) end

---A patch from code, owned by the calling plugin: it applies right after that plugin's data/ layer, and goes when the
---plugin unloads (or reloads).
---@param path string
---@param tbl table
---@return boolean
function rood.data.patch(path, tbl) end

---The layers of `path`, lowest first: `{layer, state, reason}`, state "applied" (reason: the file), "skipped" (reason:
---why) or "absent" ("disabled" for a plugin that is off); a plugin's code patches are "dynamic:<id>".
---@param path string
---@return {layer: string, state: string, reason: string?}[]
function rood.data.layers(path) end

-- ---------------------------------------------------------------- rood.follow_camera (Extensions.md "rood.follow_camera")

rood.follow_camera = {}

---The eye view, first person from Ashley's head: `t` = {engaged, up, forward, fov, bob, smoothing, body_lag, pitch_up,
---pitch_down, turn_speed, radius, near, ease_in, ease_out, hide_head, head_depth}; one plugin owns it, released (eased
---back) when that plugin unloads. `false`: released (its owner only).
---@param t table|false
---@return boolean? ok
---@return string? reason nil ok: why (no follow camera)
function rood.follow_camera.eye(t) end

---The eye view's state: {owner, engaged, weight, suspended, held, yaw, pitch, head, feet, eye, target, facing,
---view_from_facing, lens, ...} (RPC camera_eye the same); nil without a follow camera.
---@return table?
function rood.follow_camera.eye_state() end

-- ---------------------------------------------------------------- rood.battle (Extensions.md "Battle targeting")

---An entry of the game's target list (the game decides what is listed and its hit chance).
---@class rood.BattleTarget
---@field index integer 1-based, the list's order
---@field actor? integer the actor slot (nil: not an actor, a chest)
---@field limb? integer the body part (nil: the body)
---@field hit integer the hit chance the screen shows, percent
---@field angle number the signed turn from Ashley's facing to the entry's actor, degrees
---@field distance integer from Ashley to that actor on the floor, world units
---@field enemy boolean a hostile actor

---@class rood.BattleState
---@field count integer
---@field action integer the action's index (1: the weapon's attack)
---@field hidden boolean the selection runs without its screen (action mode)
---@field selected? integer the highlighted entry
---@field direct boolean the action's first list (the one the attack has)

---@class rood.BattleActionMode
---@field on boolean
---@field hold number seconds Circle is held for the usual screen
---@field owner? string the plugin that turned it on

rood.battle = {}

---The open target list (nil while none is).
---@return rood.BattleTarget[]?
function rood.battle.targets() end

---@return rood.BattleState?
function rood.battle.state() end

---Highlight entry i, as the d-pad would.
---@param i integer
---@return boolean
function rood.battle.select(i) end

---Confirm with entry i, as Circle would.
---@param i integer
---@return boolean
function rood.battle.attack(i) end

---Start the weapon attack's selection with its screen hidden at the field's next free frame (event battle.targets with
---hidden = true follows; no attack then: cancelled as Cross would).
---@return boolean
function rood.battle.begin_attack() end

---{hold = seconds} turns action mode on (owned by this plugin, off when it unloads), false off; no argument: the state.
---@param mode? {hold?: number} | false
---@return boolean | rood.BattleActionMode
function rood.battle.action_mode(mode) end
