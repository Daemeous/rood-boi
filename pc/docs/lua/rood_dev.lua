---@meta
-- Developer tools: rood.dev (tool windows, commands, the developer RPC, dev-mode helpers) and
-- rood.imgui (Dear ImGui by its own names; pc/docs/Extensions.md, "Developer tool windows";
-- pc/src/lua/lua_dev_tools.cpp, lua_api_imgui.cpp, lua_bench.cpp). They need the `dev.tools`
-- capability (in dev mode declaring it is enough); `rood.dev.show`, `clear`, `list` and
-- `rood.dev.bench` exist in dev mode only (`ROOD_RPC` set or `ROOD_DEV=1`).

---@class rood.DevWindow
---@field id string
---@field title string
---Runs every presented frame while the window is open and the overlay shows, between the host's Begin and End.
---@field draw fun()
---The first open state only (it is kept across reloads and runs afterwards).
---@field open? boolean
---While focused the editor's shortcuts (Ctrl+Z, H, ...) stand aside.
---@field keys? boolean
---@field size? number[] `{w, h}`
---The first size in font heights.
---@field size_em? number[]
---`imgui.WindowFlags_*`
---@field flags? integer
---A C++ window's name (`"material_review"`): while this window is registered the C++ one is neither drawn nor listed.
---@field replaces? string
---@field menu? string Default `"Window"`.

---@class rood.DevCommand
---@field id string
---@field title string
---Runs under the plugin's call budget.
---@field run fun()
---@field category? string Default the plugin's id.
---A label only.
---@field shortcut? string

---A HUD element the game or `rood.dev.show` holds (`rood.dev.list`).
---@class rood.DevElement: rood.HudElement
---@field drawn integer
---@field suppressed boolean

---@class rood.BenchEntry
---@field name string
---@field saved string
---@field zone integer
---@field room integer
---@field area string
---@field room_name string
---Kinds of the held `rood.dev.show` moments.
---@field held string[]
---@field valid boolean
---@field why string

---@class rood.Dev
rood.dev = {}

---The gallery: moments to come back to (`ROOD_BENCH`, else `pc/user/bench`).
---@class rood.DevBench
rood.dev.bench = {}

---A tool window in the overlay's Window menu. Returns `"<plugin>/<id>"`; registering the same id
---again replaces it.
---@param spec rood.DevWindow
---@return string id
function rood.dev.window(spec) end

---@param id string
---@param open? boolean
---@return boolean open
function rood.dev.window_open(id, open) end

---@param id string
function rood.dev.remove_window(id) end

---A command in the editor's registry (the command palette lists and runs it). Returns `"<plugin>/<id>"`.
---@param spec rood.DevCommand
---@return string id
function rood.dev.command(spec) end

---@param id string
function rood.dev.remove_command(id) end

---One developer RPC method (`pc/tools/rood_rpc.py`'s) in-process. Refused: `lua`, `quit`, `restart`,
---`reload`, `auth`, `raw` (memory by address), `state_flag`, `record`, `replay`, `input_record`.
---@param method string
---@param params? table
---@return any result
---@return string? error
function rood.dev.rpc(method, params) end

---Dev mode: the game's own spawner for a HUD element (status: `timing`, `variant`; chain: `count`;
---buff: `slot`, `stat`, `value`, `sign`; damage: `value`, `heal` or `sign`, `pool`, `stat`; travel;
---name_window: `index`, `message`), held at `age` until `rood.dev.clear`.
---@param kind rood.HudKind
---@param opts? table
---@return boolean
function rood.dev.show(kind, opts) end

---Dev mode: drop the held moments (of one kind, or all).
---@param kind? rood.HudKind
function rood.dev.clear(kind) end

---Dev mode: the held and drawn elements.
---@return rood.DevElement[]
function rood.dev.list() end

---Dev mode: write the game's save state at the next vsync boundary as `<bench>/<name>.snap` (name:
---a-z, 0-9, `-`, `_`). Returns the path.
---@param name string
---@return string path
function rood.dev.bench.save(name) end

---@return rood.BenchEntry[]
function rood.dev.bench.list() end

---Restart the process resuming an entry. Raises with why when it cannot.
---@param name string
---@return boolean
function rood.dev.bench.load(name) end

---The entry the process resumed, or nil.
---@return string?
function rood.dev.bench.current() end

---@class rood.ImguiIO
---@field KeyCtrl boolean
---@field KeyShift boolean
---@field KeyAlt boolean
---@field KeySuper boolean
---@field WantTextInput boolean
---@field WantCaptureKeyboard boolean
---@field DeltaTime number
---@field Framerate number
---@field DisplaySize number[]
---@field MousePos number[]

---Dear ImGui by its own names, answering only inside the plugin's own draws. Values go in and come
---back Lua's way: `changed, v = imgui.SliderFloat(label, v, min, max)`. Every Begin / Push is
---checked against its End / Pop.
---@class rood.Imgui
rood.imgui = {}


-- ---- functions ----

function rood.imgui.AlignTextToFramePadding() end

---A window. Always pair with `End` (unless the plugin draws inside the host window). `open` gives the close button; returns whether it is visible and whether it is still open.
---@param name string
---@param open? boolean
---@param flags? integer
---@return boolean visible
---@return boolean? open
function rood.imgui.Begin(name, open, flags) end

---A child region; pair with `EndChild` (always, as Dear ImGui).
---@param id string
---@param w? number
---@param h? number
---@param child_flags? integer
---@param window_flags? integer
---@return boolean open
function rood.imgui.BeginChild(id, w, h, child_flags, window_flags) end

---Call `EndCombo` only when it returned true.
---@param label string
---@param preview? string
---@param flags? integer
---@return boolean open
function rood.imgui.BeginCombo(label, preview, flags) end

---A scope: pair with `EndDisabled`.
---@param disabled? boolean
function rood.imgui.BeginDisabled(disabled) end

function rood.imgui.BeginGroup() end

---Call `EndTooltip` only when it returned true.
---@return boolean open
function rood.imgui.BeginItemTooltip() end

---Call `EndListBox` only when it returned true.
---@param label string
---@param w? number
---@param h? number
---@return boolean open
function rood.imgui.BeginListBox(label, w, h) end

---Call `EndMenu` only when it returned true.
---@param label string
---@param enabled? boolean
---@return boolean open
function rood.imgui.BeginMenu(label, enabled) end

---Call `EndMenuBar` only when it returned true.
---@return boolean open
function rood.imgui.BeginMenuBar() end

---Call `EndPopup` only when it returned true.
---@param id string
---@param flags? integer
---@return boolean open
function rood.imgui.BeginPopup(id, flags) end

---A right click on the last item. Call `EndPopup` only when it returned true.
---@param id? string
---@param flags? integer
---@return boolean open
function rood.imgui.BeginPopupContextItem(id, flags) end

---Call `EndTabBar` only when it returned true.
---@param id string
---@param flags? integer
---@return boolean open
function rood.imgui.BeginTabBar(id, flags) end

---Call `EndTabItem` only when selected.
---@param label string
---@param open? boolean
---@param flags? integer
---@return boolean selected
---@return boolean? open
function rood.imgui.BeginTabItem(label, open, flags) end

---1 to 64 columns. Call `EndTable` only when it returned true.
---@param id string
---@param columns integer
---@param flags? integer
---@param w? number
---@param h? number
---@return boolean open
function rood.imgui.BeginTable(id, columns, flags, w, h) end

---Call `EndTooltip` only when it returned true.
---@return boolean open
function rood.imgui.BeginTooltip() end

function rood.imgui.Bullet() end

---@param s string
function rood.imgui.BulletText(s) end

---@param label string
---@param w? number
---@param h? number
---@return boolean clicked
function rood.imgui.Button(label, w, h) end

---@param s string
---@return number w
---@return number h
function rood.imgui.CalcTextSize(s) end

---@param label string
---@param value boolean
---@return boolean changed
---@return boolean value
function rood.imgui.Checkbox(label, value) end

function rood.imgui.CloseCurrentPopup() end

---Nothing to close.
---@param label string
---@param flags? integer
---@return boolean open
function rood.imgui.CollapsingHeader(label, flags) end

---`color` is `{r, g, b}`; a new table comes back.
---@param label string
---@param color number[]
---@param flags? integer
---@return boolean changed
---@return number[] color
function rood.imgui.ColorEdit3(label, color, flags) end

---`color` is `{r, g, b, a}`; a new table comes back.
---@param label string
---@param color number[]
---@param flags? integer
---@return boolean changed
---@return number[] color
function rood.imgui.ColorEdit4(label, color, flags) end

---`index` is 1-based.
---@param label string
---@param index integer
---@param items string[]
---@param height? integer
---@return boolean changed
---@return integer index
function rood.imgui.Combo(label, index, items, height) end

---@param label string
---@param value number
---@param speed? number
---@param min? number
---@param max? number
---@param format? string
---@param flags? integer
---@return boolean changed
---@return number value
function rood.imgui.DragFloat(label, value, speed, min, max, format, flags) end

---`value` is a table of 2 numbers; a new table comes back.
---@param label string
---@param value number[]
---@param speed? number
---@param min? number
---@param max? number
---@param format? string
---@param flags? integer
---@return boolean changed
---@return number[] value
function rood.imgui.DragFloat2(label, value, speed, min, max, format, flags) end

---`value` is a table of 3 numbers; a new table comes back.
---@param label string
---@param value number[]
---@param speed? number
---@param min? number
---@param max? number
---@param format? string
---@param flags? integer
---@return boolean changed
---@return number[] value
function rood.imgui.DragFloat3(label, value, speed, min, max, format, flags) end

---`value` is a table of 4 numbers; a new table comes back.
---@param label string
---@param value number[]
---@param speed? number
---@param min? number
---@param max? number
---@param format? string
---@param flags? integer
---@return boolean changed
---@return number[] value
function rood.imgui.DragFloat4(label, value, speed, min, max, format, flags) end

---@param label string
---@param value integer
---@param speed? number
---@param min? integer
---@param max? integer
---@param format? string
---@param flags? integer
---@return boolean changed
---@return integer value
function rood.imgui.DragInt(label, value, speed, min, max, format, flags) end

---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param x3 number
---@param y3 number
---@param color number[]
---@param thickness? number
function rood.imgui.DrawList_AddBezierCubic(x0, y0, x1, y1, x2, y2, x3, y3, color, thickness) end

---@param x number
---@param y number
---@param radius number
---@param color number[]
---@param segments? integer
---@param thickness? number
function rood.imgui.DrawList_AddCircle(x, y, radius, color, segments, thickness) end

---@param x number
---@param y number
---@param radius number
---@param color number[]
---@param segments? integer
function rood.imgui.DrawList_AddCircleFilled(x, y, radius, color, segments) end

---The window's draw list, screen coordinates, `color` `{r, g, b[, a]}`.
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param color number[]
---@param thickness? number
function rood.imgui.DrawList_AddLine(x0, y0, x1, y1, color, thickness) end

---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param color number[]
---@param rounding? number
---@param thickness? number
function rood.imgui.DrawList_AddRect(x0, y0, x1, y1, color, rounding, thickness) end

---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param color number[]
---@param rounding? number
function rood.imgui.DrawList_AddRectFilled(x0, y0, x1, y1, color, rounding) end

---@param x number
---@param y number
---@param color number[]
---@param text string
function rood.imgui.DrawList_AddText(x, y, color, text) end

---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param color number[]
function rood.imgui.DrawList_AddTriangleFilled(x0, y0, x1, y1, x2, y2, color) end

---@param w number
---@param h number
function rood.imgui.Dummy(w, h) end

---End a window begun with `Begin`.
function rood.imgui.End() end

function rood.imgui.EndChild() end

function rood.imgui.EndCombo() end

function rood.imgui.EndDisabled() end

function rood.imgui.EndGroup() end

function rood.imgui.EndListBox() end

function rood.imgui.EndMenu() end

function rood.imgui.EndMenuBar() end

function rood.imgui.EndPopup() end

function rood.imgui.EndTabBar() end

function rood.imgui.EndTabItem() end

function rood.imgui.EndTable() end

function rood.imgui.EndTooltip() end

---@return number w
---@return number h
function rood.imgui.GetContentRegionAvail() end

---@return number x
---@return number y
function rood.imgui.GetCursorPos() end

---@return number x
---@return number y
function rood.imgui.GetCursorScreenPos() end

---@return number size
function rood.imgui.GetFontSize() end

---@return number height
function rood.imgui.GetFrameHeight() end

---A read-only copy.
---@return rood.ImguiIO io
function rood.imgui.GetIO() end

---@return number x
---@return number y
function rood.imgui.GetItemRectMax() end

---@return number x
---@return number y
function rood.imgui.GetItemRectMin() end

---@param button? integer
---@param threshold? number
---@return number dx
---@return number dy
function rood.imgui.GetMouseDragDelta(button, threshold) end

---@return number x
---@return number y
function rood.imgui.GetMousePos() end

---@return number wheel
function rood.imgui.GetMouseWheel() end

---@return number y
function rood.imgui.GetScrollY() end

---`col` is `imgui.Col_*`; `{r, g, b, a}`.
---@param col integer
---@return number[] color
function rood.imgui.GetStyleColorVec4(col) end

---@return number height
function rood.imgui.GetTextLineHeightWithSpacing() end

---@return number seconds
function rood.imgui.GetTime() end

---@return number x
---@return number y
function rood.imgui.GetWindowPos() end

---@return number w
---@return number h
function rood.imgui.GetWindowSize() end

---The window has the keyboard: focused, nothing being typed, no right mouse held, the camera not flying.
---@return boolean has
function rood.imgui.HasKeys() end

---@param width? number
function rood.imgui.Indent(width) end

---@param label string
---@param value number
---@param step? number
---@param fast? number
---@param format? string
---@param flags? integer
---@return boolean changed
---@return number value
function rood.imgui.InputFloat(label, value, step, fast, format, flags) end

---@param label string
---@param value integer
---@param step? integer
---@param fast? integer
---@param flags? integer
---@return boolean changed
---@return integer value
function rood.imgui.InputInt(label, value, step, fast, flags) end

---@param label string
---@param text string
---@param flags? integer
---@return boolean changed
---@return string text
function rood.imgui.InputText(label, text, flags) end

---@param label string
---@param text string
---@param w? number
---@param h? number
---@param flags? integer
---@return boolean changed
---@return string text
function rood.imgui.InputTextMultiline(label, text, w, h, flags) end

---An item: `IsItemHovered`, `IsItemActive`, `IsItemClicked` apply.
---@param id string
---@param w number
---@param h number
---@param flags? integer
---@return boolean pressed
function rood.imgui.InvisibleButton(id, w, h, flags) end

---@return boolean active
function rood.imgui.IsAnyItemActive() end

---@return boolean active
function rood.imgui.IsItemActive() end

---@param button? integer
---@return boolean clicked
function rood.imgui.IsItemClicked(button) end

---@return boolean done
function rood.imgui.IsItemDeactivatedAfterEdit() end

---@return boolean edited
function rood.imgui.IsItemEdited() end

---@param flags? integer
---@return boolean hovered
function rood.imgui.IsItemHovered(flags) end

---A tree node's arrow.
---@return boolean toggled
function rood.imgui.IsItemToggledOpen() end

---Answers only while the window has the keyboard.
---@param key integer | string
---@return boolean down
function rood.imgui.IsKeyDown(key) end

---A key: `imgui.Key_*` or its name (`"A"`, `"Enter"`, `"F1"`). Answers only while the window has the keyboard.
---@param key integer | string
---@param allow_repeat? boolean
---@return boolean pressed
function rood.imgui.IsKeyPressed(key, allow_repeat) end

---Answers only while the window has the keyboard.
---@param key integer | string
---@return boolean released
function rood.imgui.IsKeyReleased(key) end

---@param button? integer
---@param allow_repeat? boolean
---@return boolean clicked
function rood.imgui.IsMouseClicked(button, allow_repeat) end

---@param button? integer
---@return boolean clicked
function rood.imgui.IsMouseDoubleClicked(button) end

---`imgui.MouseButton_*`.
---@param button? integer
---@return boolean down
function rood.imgui.IsMouseDown(button) end

---@param button? integer
---@param threshold? number
---@return boolean dragging
function rood.imgui.IsMouseDragging(button, threshold) end

---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param clip? boolean
---@return boolean hovering
function rood.imgui.IsMouseHoveringRect(x0, y0, x1, y1, clip) end

---@param button? integer
---@return boolean released
function rood.imgui.IsMouseReleased(button) end

---@param flags? integer
---@return boolean focused
function rood.imgui.IsWindowFocused(flags) end

---@param flags? integer
---@return boolean hovered
function rood.imgui.IsWindowHovered(flags) end

---@param label string
---@param s string
function rood.imgui.LabelText(label, s) end

---Draw only the rows in view: `ListClipper_Step` until it returns false.
---@param count integer
---@param row_height? number
function rood.imgui.ListClipper_Begin(count, row_height) end

---1-based, inclusive.
---@return boolean more
---@return integer? first
---@return integer? last
function rood.imgui.ListClipper_Step() end

---@param label string
---@param shortcut? string
---@param selected? boolean
---@param enabled? boolean
---@return boolean clicked
---@return boolean selected
function rood.imgui.MenuItem(label, shortcut, selected, enabled) end

function rood.imgui.NewLine() end

---@param id string
---@param flags? integer
function rood.imgui.OpenPopup(id, flags) end

---@param label string
---@param values number[]
---@param overlay? string
---@param min? number
---@param max? number
---@param w? number
---@param h? number
function rood.imgui.PlotHistogram(label, values, overlay, min, max, w, h) end

---@param label string
---@param values number[]
---@param overlay? string
---@param min? number
---@param max? number
---@param w? number
---@param h? number
function rood.imgui.PlotLines(label, values, overlay, min, max, w, h) end

function rood.imgui.PopClipRect() end

function rood.imgui.PopID() end

function rood.imgui.PopItemWidth() end

---@param count? integer
function rood.imgui.PopStyleColor(count) end

---@param count? integer
function rood.imgui.PopStyleVar(count) end

---@param fraction number
---@param w? number
---@param h? number
---@param overlay? string
function rood.imgui.ProgressBar(fraction, w, h, overlay) end

---A scope: pair with `PopClipRect`.
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param intersect? boolean
function rood.imgui.PushClipRect(x0, y0, x1, y1, intersect) end

---A scope: pair with `PopID`.
---@param id string | integer
function rood.imgui.PushID(id) end

---A scope: pair with `PopItemWidth`.
---@param w number
function rood.imgui.PushItemWidth(w) end

---`col` is `imgui.Col_*`; `{r, g, b[, a]}`. Pair with `PopStyleColor`.
---@param col integer
---@param color number[]
function rood.imgui.PushStyleColor(col, color) end

---`var` is `imgui.StyleVar_*`; a number, or `{x, y}` for the two-valued ones. Pair with `PopStyleVar`.
---@param var integer
---@param value number | number[]
function rood.imgui.PushStyleVar(var, value) end

---@param label string
---@param active boolean
---@return boolean clicked
function rood.imgui.RadioButton(label, active) end

---@param button? integer
function rood.imgui.ResetMouseDragDelta(button) end

---@param offset? number
---@param spacing? number
function rood.imgui.SameLine(offset, spacing) end

---@param label string
---@param selected? boolean
---@param flags? integer
---@param w? number
---@param h? number
---@return boolean clicked
function rood.imgui.Selectable(label, selected, flags, w, h) end

function rood.imgui.Separator() end

---@param s string
function rood.imgui.SeparatorText(s) end

---@param s string
function rood.imgui.SetClipboardText(s) end

---@param x number
---@param y number
function rood.imgui.SetCursorPos(x, y) end

---@param x number
---@param y number
function rood.imgui.SetCursorScreenPos(x, y) end

function rood.imgui.SetItemDefaultFocus() end

---@param s string
function rood.imgui.SetItemTooltip(s) end

---@param offset? integer
function rood.imgui.SetKeyboardFocusHere(offset) end

function rood.imgui.SetNextItemAllowOverlap() end

---@param open boolean
---@param cond? integer
function rood.imgui.SetNextItemOpen(open, cond) end

---@param w number
function rood.imgui.SetNextItemWidth(w) end

---Position of the next window (`imgui.Cond_*`).
---@param x number
---@param y number
---@param cond? integer
function rood.imgui.SetNextWindowPos(x, y, cond) end

---Size of the next window (`imgui.Cond_*`).
---@param w number
---@param h number
---@param cond? integer
function rood.imgui.SetNextWindowSize(w, h, cond) end

---Default 0.5.
---@param ratio? number
function rood.imgui.SetScrollHereY(ratio) end

---@param y number
function rood.imgui.SetScrollY(y) end

---@param s string
function rood.imgui.SetTooltip(s) end

---@param label string
---@param value number
---@param min number
---@param max number
---@param format? string
---@param flags? integer
---@return boolean changed
---@return number value
function rood.imgui.SliderFloat(label, value, min, max, format, flags) end

---@param label string
---@param value integer
---@param min integer
---@param max integer
---@param format? string
---@param flags? integer
---@return boolean changed
---@return integer value
function rood.imgui.SliderInt(label, value, min, max, format, flags) end

---@param label string
---@return boolean clicked
function rood.imgui.SmallButton(label) end

function rood.imgui.Spacing() end

function rood.imgui.TableHeadersRow() end

---@return boolean visible
function rood.imgui.TableNextColumn() end

---@param flags? integer
---@param min_height? number
function rood.imgui.TableNextRow(flags, min_height) end

---0-based, as Dear ImGui.
---@param column integer
---@return boolean visible
function rood.imgui.TableSetColumnIndex(column) end

---@param label string
---@param flags? integer
---@param width? number
function rood.imgui.TableSetupColumn(label, flags, width) end

---@param columns integer
---@param rows integer
function rood.imgui.TableSetupScrollFreeze(columns, rows) end

---Text is never a format string (use `string.format`).
---@param s string
function rood.imgui.Text(s) end

---`color` is `{r, g, b, a}` (0..1).
---@param color number[]
---@param s string
function rood.imgui.TextColored(color, s) end

---@param s string
function rood.imgui.TextDisabled(s) end

---Same as `Text`.
---@param s string
function rood.imgui.TextUnformatted(s) end

---@param s string
function rood.imgui.TextWrapped(s) end

---Call `TreePop` when it returned true (unless `TreeNodeFlags_NoTreePushOnOpen`).
---@param label string
---@param flags? integer
---@return boolean open
function rood.imgui.TreeNode(label, flags) end

---Same as `TreeNode`.
---@param label string
---@param flags? integer
---@return boolean open
function rood.imgui.TreeNodeEx(label, flags) end

function rood.imgui.TreePop() end

---@param width? number
function rood.imgui.Unindent(width) end

-- ---- constants (Dear ImGui's own enums: ImGuiWindowFlags_Foo is imgui.WindowFlags_Foo) ----

rood.imgui.ChildFlags_AlwaysUseWindowPadding = 2
rood.imgui.ChildFlags_AutoResizeX = 16
rood.imgui.ChildFlags_AutoResizeY = 32
rood.imgui.ChildFlags_Borders = 1
rood.imgui.ChildFlags_FrameStyle = 128
rood.imgui.ChildFlags_None = 0
rood.imgui.ChildFlags_ResizeX = 4
rood.imgui.ChildFlags_ResizeY = 8

rood.imgui.Col_Border = 5
rood.imgui.Col_BorderShadow = 6
rood.imgui.Col_Button = 22
rood.imgui.Col_ButtonActive = 24
rood.imgui.Col_ButtonHovered = 23
rood.imgui.Col_CheckMark = 18
rood.imgui.Col_CheckboxSelectedBg = 19
rood.imgui.Col_ChildBg = 3
rood.imgui.Col_DockingEmptyBg = 43
rood.imgui.Col_DockingPreview = 42
rood.imgui.Col_DragDropTarget = 56
rood.imgui.Col_DragDropTargetBg = 57
rood.imgui.Col_FrameBg = 7
rood.imgui.Col_FrameBgActive = 9
rood.imgui.Col_FrameBgHovered = 8
rood.imgui.Col_Header = 25
rood.imgui.Col_HeaderActive = 27
rood.imgui.Col_HeaderHovered = 26
rood.imgui.Col_InputTextCursor = 34
rood.imgui.Col_MenuBarBg = 13
rood.imgui.Col_ModalWindowDimBg = 62
rood.imgui.Col_NavCursor = 59
rood.imgui.Col_NavWindowingDimBg = 61
rood.imgui.Col_NavWindowingHighlight = 60
rood.imgui.Col_PlotHistogram = 46
rood.imgui.Col_PlotHistogramHovered = 47
rood.imgui.Col_PlotLines = 44
rood.imgui.Col_PlotLinesHovered = 45
rood.imgui.Col_PopupBg = 4
rood.imgui.Col_ResizeGrip = 31
rood.imgui.Col_ResizeGripActive = 33
rood.imgui.Col_ResizeGripHovered = 32
rood.imgui.Col_ScrollbarBg = 14
rood.imgui.Col_ScrollbarGrab = 15
rood.imgui.Col_ScrollbarGrabActive = 17
rood.imgui.Col_ScrollbarGrabHovered = 16
rood.imgui.Col_Separator = 28
rood.imgui.Col_SeparatorActive = 30
rood.imgui.Col_SeparatorHovered = 29
rood.imgui.Col_SliderGrab = 20
rood.imgui.Col_SliderGrabActive = 21
rood.imgui.Col_Tab = 36
rood.imgui.Col_TabDimmed = 39
rood.imgui.Col_TabDimmedSelected = 40
rood.imgui.Col_TabDimmedSelectedOverline = 41
rood.imgui.Col_TabHovered = 35
rood.imgui.Col_TabSelected = 37
rood.imgui.Col_TabSelectedOverline = 38
rood.imgui.Col_TableBorderLight = 50
rood.imgui.Col_TableBorderStrong = 49
rood.imgui.Col_TableHeaderBg = 48
rood.imgui.Col_TableRowBg = 51
rood.imgui.Col_TableRowBgAlt = 52
rood.imgui.Col_Text = 0
rood.imgui.Col_TextDisabled = 1
rood.imgui.Col_TextLink = 53
rood.imgui.Col_TextSelectedBg = 54
rood.imgui.Col_TitleBg = 10
rood.imgui.Col_TitleBgActive = 11
rood.imgui.Col_TitleBgCollapsed = 12
rood.imgui.Col_TreeLines = 55
rood.imgui.Col_UnsavedMarker = 58
rood.imgui.Col_WindowBg = 2

rood.imgui.ColorEditFlags_AlphaBar = 262144
rood.imgui.ColorEditFlags_DisplayHSV = 2097152
rood.imgui.ColorEditFlags_DisplayHex = 4194304
rood.imgui.ColorEditFlags_DisplayRGB = 1048576
rood.imgui.ColorEditFlags_Float = 16777216
rood.imgui.ColorEditFlags_HDR = 524288
rood.imgui.ColorEditFlags_NoAlpha = 2
rood.imgui.ColorEditFlags_NoInputs = 32
rood.imgui.ColorEditFlags_NoLabel = 128
rood.imgui.ColorEditFlags_NoOptions = 8
rood.imgui.ColorEditFlags_NoPicker = 4
rood.imgui.ColorEditFlags_NoSmallPreview = 16
rood.imgui.ColorEditFlags_NoTooltip = 64
rood.imgui.ColorEditFlags_None = 0

rood.imgui.ComboFlags_HeightLarge = 8
rood.imgui.ComboFlags_HeightLargest = 16
rood.imgui.ComboFlags_HeightRegular = 4
rood.imgui.ComboFlags_HeightSmall = 2
rood.imgui.ComboFlags_NoArrowButton = 32
rood.imgui.ComboFlags_NoPreview = 64
rood.imgui.ComboFlags_None = 0
rood.imgui.ComboFlags_PopupAlignLeft = 1

rood.imgui.Cond_Always = 1
rood.imgui.Cond_Appearing = 8
rood.imgui.Cond_FirstUseEver = 4
rood.imgui.Cond_None = 0
rood.imgui.Cond_Once = 2

rood.imgui.FocusedFlags_AnyWindow = 4
rood.imgui.FocusedFlags_ChildWindows = 1
rood.imgui.FocusedFlags_None = 0
rood.imgui.FocusedFlags_RootAndChildWindows = 3
rood.imgui.FocusedFlags_RootWindow = 2

rood.imgui.HoveredFlags_AllowWhenBlockedByActiveItem = 128
rood.imgui.HoveredFlags_AllowWhenDisabled = 1024
rood.imgui.HoveredFlags_AnyWindow = 4
rood.imgui.HoveredFlags_ChildWindows = 1
rood.imgui.HoveredFlags_DelayNormal = 65536
rood.imgui.HoveredFlags_DelayShort = 32768
rood.imgui.HoveredFlags_ForTooltip = 4096
rood.imgui.HoveredFlags_None = 0
rood.imgui.HoveredFlags_RootWindow = 2
rood.imgui.HoveredFlags_Stationary = 8192

rood.imgui.InputTextFlags_AllowTabInput = 32
rood.imgui.InputTextFlags_AutoSelectAll = 4096
rood.imgui.InputTextFlags_CharsDecimal = 1
rood.imgui.InputTextFlags_CharsHexadecimal = 2
rood.imgui.InputTextFlags_CharsNoBlank = 16
rood.imgui.InputTextFlags_CharsUppercase = 8
rood.imgui.InputTextFlags_CtrlEnterForNewLine = 256
rood.imgui.InputTextFlags_EnterReturnsTrue = 64
rood.imgui.InputTextFlags_EscapeClearsAll = 128
rood.imgui.InputTextFlags_NoUndoRedo = 65536
rood.imgui.InputTextFlags_None = 0
rood.imgui.InputTextFlags_Password = 1024
rood.imgui.InputTextFlags_ReadOnly = 512

rood.imgui.Key_0 = 536
rood.imgui.Key_1 = 537
rood.imgui.Key_2 = 538
rood.imgui.Key_3 = 539
rood.imgui.Key_4 = 540
rood.imgui.Key_5 = 541
rood.imgui.Key_6 = 542
rood.imgui.Key_7 = 543
rood.imgui.Key_8 = 544
rood.imgui.Key_9 = 545
rood.imgui.Key_A = 546
rood.imgui.Key_Apostrophe = 596
rood.imgui.Key_AppBack = 629
rood.imgui.Key_AppForward = 630
rood.imgui.Key_B = 547
rood.imgui.Key_Backslash = 604
rood.imgui.Key_Backspace = 523
rood.imgui.Key_C = 548
rood.imgui.Key_CapsLock = 607
rood.imgui.Key_Comma = 597
rood.imgui.Key_D = 549
rood.imgui.Key_Delete = 522
rood.imgui.Key_DownArrow = 516
rood.imgui.Key_E = 550
rood.imgui.Key_End = 520
rood.imgui.Key_Enter = 525
rood.imgui.Key_Equal = 602
rood.imgui.Key_Escape = 526
rood.imgui.Key_F = 551
rood.imgui.Key_F1 = 572
rood.imgui.Key_F10 = 581
rood.imgui.Key_F11 = 582
rood.imgui.Key_F12 = 583
rood.imgui.Key_F13 = 584
rood.imgui.Key_F14 = 585
rood.imgui.Key_F15 = 586
rood.imgui.Key_F16 = 587
rood.imgui.Key_F17 = 588
rood.imgui.Key_F18 = 589
rood.imgui.Key_F19 = 590
rood.imgui.Key_F2 = 573
rood.imgui.Key_F20 = 591
rood.imgui.Key_F21 = 592
rood.imgui.Key_F22 = 593
rood.imgui.Key_F23 = 594
rood.imgui.Key_F24 = 595
rood.imgui.Key_F3 = 574
rood.imgui.Key_F4 = 575
rood.imgui.Key_F5 = 576
rood.imgui.Key_F6 = 577
rood.imgui.Key_F7 = 578
rood.imgui.Key_F8 = 579
rood.imgui.Key_F9 = 580
rood.imgui.Key_G = 552
rood.imgui.Key_GamepadBack = 633
rood.imgui.Key_GamepadDpadDown = 641
rood.imgui.Key_GamepadDpadLeft = 638
rood.imgui.Key_GamepadDpadRight = 639
rood.imgui.Key_GamepadDpadUp = 640
rood.imgui.Key_GamepadFaceDown = 637
rood.imgui.Key_GamepadFaceLeft = 634
rood.imgui.Key_GamepadFaceRight = 635
rood.imgui.Key_GamepadFaceUp = 636
rood.imgui.Key_GamepadL1 = 642
rood.imgui.Key_GamepadL2 = 644
rood.imgui.Key_GamepadL3 = 646
rood.imgui.Key_GamepadLStickDown = 651
rood.imgui.Key_GamepadLStickLeft = 648
rood.imgui.Key_GamepadLStickRight = 649
rood.imgui.Key_GamepadLStickUp = 650
rood.imgui.Key_GamepadR1 = 643
rood.imgui.Key_GamepadR2 = 645
rood.imgui.Key_GamepadR3 = 647
rood.imgui.Key_GamepadRStickDown = 655
rood.imgui.Key_GamepadRStickLeft = 652
rood.imgui.Key_GamepadRStickRight = 653
rood.imgui.Key_GamepadRStickUp = 654
rood.imgui.Key_GamepadStart = 632
rood.imgui.Key_GraveAccent = 606
rood.imgui.Key_H = 553
rood.imgui.Key_Home = 519
rood.imgui.Key_I = 554
rood.imgui.Key_Insert = 521
rood.imgui.Key_J = 555
rood.imgui.Key_K = 556
rood.imgui.Key_Keypad0 = 612
rood.imgui.Key_Keypad1 = 613
rood.imgui.Key_Keypad2 = 614
rood.imgui.Key_Keypad3 = 615
rood.imgui.Key_Keypad4 = 616
rood.imgui.Key_Keypad5 = 617
rood.imgui.Key_Keypad6 = 618
rood.imgui.Key_Keypad7 = 619
rood.imgui.Key_Keypad8 = 620
rood.imgui.Key_Keypad9 = 621
rood.imgui.Key_KeypadAdd = 626
rood.imgui.Key_KeypadDecimal = 622
rood.imgui.Key_KeypadDivide = 623
rood.imgui.Key_KeypadEnter = 627
rood.imgui.Key_KeypadEqual = 628
rood.imgui.Key_KeypadMultiply = 624
rood.imgui.Key_KeypadSubtract = 625
rood.imgui.Key_L = 557
rood.imgui.Key_LeftAlt = 529
rood.imgui.Key_LeftArrow = 513
rood.imgui.Key_LeftBracket = 603
rood.imgui.Key_LeftCtrl = 527
rood.imgui.Key_LeftShift = 528
rood.imgui.Key_LeftSuper = 530
rood.imgui.Key_M = 558
rood.imgui.Key_Menu = 535
rood.imgui.Key_Minus = 598
rood.imgui.Key_ModAlt = 665
rood.imgui.Key_ModCtrl = 663
rood.imgui.Key_ModShift = 664
rood.imgui.Key_ModSuper = 666
rood.imgui.Key_MouseLeft = 656
rood.imgui.Key_MouseMiddle = 658
rood.imgui.Key_MouseRight = 657
rood.imgui.Key_MouseWheelX = 661
rood.imgui.Key_MouseWheelY = 662
rood.imgui.Key_MouseX1 = 659
rood.imgui.Key_MouseX2 = 660
rood.imgui.Key_N = 559
rood.imgui.Key_NumLock = 609
rood.imgui.Key_O = 560
rood.imgui.Key_Oem102 = 631
rood.imgui.Key_P = 561
rood.imgui.Key_PageDown = 518
rood.imgui.Key_PageUp = 517
rood.imgui.Key_Pause = 611
rood.imgui.Key_Period = 599
rood.imgui.Key_PrintScreen = 610
rood.imgui.Key_Q = 562
rood.imgui.Key_R = 563
rood.imgui.Key_RightAlt = 533
rood.imgui.Key_RightArrow = 514
rood.imgui.Key_RightBracket = 605
rood.imgui.Key_RightCtrl = 531
rood.imgui.Key_RightShift = 532
rood.imgui.Key_RightSuper = 534
rood.imgui.Key_S = 564
rood.imgui.Key_ScrollLock = 608
rood.imgui.Key_Semicolon = 601
rood.imgui.Key_Slash = 600
rood.imgui.Key_Space = 524
rood.imgui.Key_T = 565
rood.imgui.Key_Tab = 512
rood.imgui.Key_U = 566
rood.imgui.Key_UpArrow = 515
rood.imgui.Key_V = 567
rood.imgui.Key_W = 568
rood.imgui.Key_X = 569
rood.imgui.Key_Y = 570
rood.imgui.Key_Z = 571

rood.imgui.MouseButton_Left = 0
rood.imgui.MouseButton_Middle = 2
rood.imgui.MouseButton_Right = 1

rood.imgui.PopupFlags_MouseButtonRight = 8
rood.imgui.PopupFlags_None = 0

rood.imgui.SelectableFlags_AllowDoubleClick = 4
rood.imgui.SelectableFlags_AllowOverlap = 16
rood.imgui.SelectableFlags_Disabled = 8
rood.imgui.SelectableFlags_NoAutoClosePopups = 1
rood.imgui.SelectableFlags_None = 0
rood.imgui.SelectableFlags_SpanAllColumns = 2

rood.imgui.SliderFlags_AlwaysClamp = 1536
rood.imgui.SliderFlags_Logarithmic = 32
rood.imgui.SliderFlags_NoInput = 128
rood.imgui.SliderFlags_NoRoundToFormat = 64
rood.imgui.SliderFlags_None = 0

rood.imgui.StyleVar_Alpha = 0
rood.imgui.StyleVar_ButtonTextAlign = 38
rood.imgui.StyleVar_CellPadding = 17
rood.imgui.StyleVar_ChildRounding = 7
rood.imgui.StyleVar_DisabledAlpha = 1
rood.imgui.StyleVar_FrameBorderSize = 13
rood.imgui.StyleVar_FramePadding = 11
rood.imgui.StyleVar_FrameRounding = 12
rood.imgui.StyleVar_GrabMinSize = 21
rood.imgui.StyleVar_IndentSpacing = 16
rood.imgui.StyleVar_ItemInnerSpacing = 15
rood.imgui.StyleVar_ItemSpacing = 14
rood.imgui.StyleVar_SelectableTextAlign = 39
rood.imgui.StyleVar_TabRounding = 25
rood.imgui.StyleVar_WindowMinSize = 5
rood.imgui.StyleVar_WindowPadding = 2
rood.imgui.StyleVar_WindowRounding = 3

rood.imgui.TabBarFlags_AutoSelectNewTabs = 2
rood.imgui.TabBarFlags_FittingPolicyScroll = 512
rood.imgui.TabBarFlags_None = 0
rood.imgui.TabBarFlags_Reorderable = 1

rood.imgui.TabItemFlags_NoCloseWithMiddleMouseButton = 4
rood.imgui.TabItemFlags_None = 0
rood.imgui.TabItemFlags_SetSelected = 2
rood.imgui.TabItemFlags_UnsavedDocument = 1

rood.imgui.TableColumnFlags_DefaultHide = 2
rood.imgui.TableColumnFlags_DefaultSort = 4
rood.imgui.TableColumnFlags_NoHide = 128
rood.imgui.TableColumnFlags_NoResize = 32
rood.imgui.TableColumnFlags_NoSort = 512
rood.imgui.TableColumnFlags_None = 0
rood.imgui.TableColumnFlags_WidthFixed = 16
rood.imgui.TableColumnFlags_WidthStretch = 8

rood.imgui.TableFlags_Borders = 1920
rood.imgui.TableFlags_BordersH = 384
rood.imgui.TableFlags_BordersInner = 640
rood.imgui.TableFlags_BordersInnerH = 128
rood.imgui.TableFlags_BordersInnerV = 512
rood.imgui.TableFlags_BordersOuter = 1280
rood.imgui.TableFlags_BordersOuterH = 256
rood.imgui.TableFlags_BordersOuterV = 1024
rood.imgui.TableFlags_BordersV = 1536
rood.imgui.TableFlags_Hideable = 4
rood.imgui.TableFlags_NoHostExtendX = 65536
rood.imgui.TableFlags_None = 0
rood.imgui.TableFlags_PadOuterX = 2097152
rood.imgui.TableFlags_Reorderable = 2
rood.imgui.TableFlags_Resizable = 1
rood.imgui.TableFlags_RowBg = 64
rood.imgui.TableFlags_ScrollX = 16777216
rood.imgui.TableFlags_ScrollY = 33554432
rood.imgui.TableFlags_SizingFixedFit = 8192
rood.imgui.TableFlags_SizingFixedSame = 16384
rood.imgui.TableFlags_SizingStretchProp = 24576
rood.imgui.TableFlags_SizingStretchSame = 32768
rood.imgui.TableFlags_Sortable = 8

rood.imgui.TableRowFlags_Headers = 1
rood.imgui.TableRowFlags_None = 0

rood.imgui.TreeNodeFlags_Bullet = 512
rood.imgui.TreeNodeFlags_CollapsingHeader = 26
rood.imgui.TreeNodeFlags_DefaultOpen = 32
rood.imgui.TreeNodeFlags_Framed = 2
rood.imgui.TreeNodeFlags_Leaf = 256
rood.imgui.TreeNodeFlags_NoTreePushOnOpen = 8
rood.imgui.TreeNodeFlags_None = 0
rood.imgui.TreeNodeFlags_OpenOnArrow = 128
rood.imgui.TreeNodeFlags_OpenOnDoubleClick = 64
rood.imgui.TreeNodeFlags_Selected = 1
rood.imgui.TreeNodeFlags_SpanAvailWidth = 2048
rood.imgui.TreeNodeFlags_SpanFullWidth = 4096

rood.imgui.WindowFlags_AlwaysAutoResize = 64
rood.imgui.WindowFlags_AlwaysVerticalScrollbar = 16384
rood.imgui.WindowFlags_HorizontalScrollbar = 2048
rood.imgui.WindowFlags_MenuBar = 1024
rood.imgui.WindowFlags_NoBackground = 128
rood.imgui.WindowFlags_NoBringToFrontOnFocus = 8192
rood.imgui.WindowFlags_NoCollapse = 32
rood.imgui.WindowFlags_NoDecoration = 43
rood.imgui.WindowFlags_NoFocusOnAppearing = 4096
rood.imgui.WindowFlags_NoInputs = 197120
rood.imgui.WindowFlags_NoMouseInputs = 512
rood.imgui.WindowFlags_NoMove = 4
rood.imgui.WindowFlags_NoNav = 196608
rood.imgui.WindowFlags_NoNavInputs = 65536
rood.imgui.WindowFlags_NoResize = 2
rood.imgui.WindowFlags_NoSavedSettings = 256
rood.imgui.WindowFlags_NoScrollWithMouse = 16
rood.imgui.WindowFlags_NoScrollbar = 8
rood.imgui.WindowFlags_NoTitleBar = 1
rood.imgui.WindowFlags_None = 0
