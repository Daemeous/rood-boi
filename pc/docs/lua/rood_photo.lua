---@meta
-- The photo mode foundation (pc/docs/Extensions.md, "Photo mode foundation"; pc/src/lua/lua_api_photo.cpp
-- and lua_photo_*.cpp). Each table or function exists only when the plugin declares its capability
-- and the player (or the shipped status) grants it.

---@class rood.GamePauseOptions
---What is heard while held: `stop` (the default), `keep` or `duck`.
---@field audio? "stop" | "keep" | "duck"
---With `duck`: 0..1 of the master volume (default 0.35).
---@field duck? number

---`game.pause`: hold the game at the next vsync boundary. Returns true, or nil and why (loading, a
---room transition, memory card I/O).
---@param opts? rood.GamePauseOptions
---@return true | nil ok
---@return string? why
function rood.game.pause(opts) end

---`game.pause`: give this plugin's hold back (the game runs when no plugin holds it).
function rood.game.resume() end

-- ---- rood.camera (`camera`) ------------------------------------------------------------------

---A point as `{x, y, z}` or `{x = , y = , z = }`.
---@alias rood.Position number[] | rood.Vec3

---@class rood.CameraPose
---@field position rood.Vec3
---@field target rood.Vec3
---@field yaw number Degrees.
---@field pitch number -89..89.
---@field roll number -180..180.
---@field fov number 5..120, vertical.
---@field collision boolean

---@class rood.CameraSet
---@field position? rood.Position
---A target without yaw / pitch turns the camera to it.
---@field target? rood.Position
---@field yaw? number
---@field pitch? number
---@field roll? number
---@field fov? number
---Keeps the eye in front of the room's solid surfaces between the target and it.
---@field collision? boolean

---The editor's live free camera, borrowed for the plugin's time (world units, y down, degrees).
---@class rood.Camera
rood.camera = {}

---Starts at the game's camera, the orbit's target on Ashley's middle. Needs the game paused.
---@return true | nil ok
---@return string? why
function rood.camera.begin() end

---Release the borrowed camera and redraw the held moment with the game's.
function rood.camera.finish() end

---This plugin has the camera.
---@return boolean
function rood.camera.active() end

---Nil unless begun by this plugin.
---@return rood.CameraPose?
function rood.camera.get() end

---@param pose rood.CameraSet
function rood.camera.set(pose) end

---About the target, the distance times `zoom`.
---@param yaw number
---@param pitch number
---@param zoom? number
function rood.camera.orbit(yaw, pitch, zoom) end

---In view space; the target moves along.
---@param right number
---@param up number
---@param forward number
function rood.camera.move(right, up, forward) end

-- ---- rood.post (`post`) ----------------------------------------------------------------------

---@alias rood.PostValue boolean | number | string | number[]

---@class rood.PostField
---@field key string
---@field kind "bool" | "float" | "enum" | "color" | "vec4" | "text"
---@field group string
---@field label string
---@field tip string
---@field components? integer
---@field min? number
---@field max? number
---@field log? boolean
---@field integer? boolean
---@field default? rood.PostValue
---@field choices? string[]
---@field labels? string[]

---The post profile's live values by key (this plugin's overrides sit over every other layer, never saved).
---@class rood.Post
rood.post = {}

---@return rood.PostField[]
function rood.post.list() end

---What the stack resolves now.
---@param key string
---@return rood.PostValue
function rood.post.get(key) end

---This plugin's override: numbers clamped to the field's range, names checked; applies at once.
---@param key string
---@param value rood.PostValue
---@return true | nil ok
---@return string? why
function rood.post.set(key, value) end

---This plugin's overrides gone (one, or all).
---@param key? string
function rood.post.reset(key) end

---The keys it set and their text.
---@return table<string, string>
function rood.post.overrides() end

-- ---- rood.ui (`ui.hide`) ---------------------------------------------------------------------

---@class rood.UiHide
---@field hud? boolean
---@field game2d? boolean
---@field overlay? boolean
---@field actors? "ashley" | "others" | "all" | "none"
---@field savepoints? boolean

---@class rood.UiHidden
---Every plugin's together.
---@field hud? boolean
---@field game2d? boolean
---@field overlay? boolean
---@field actors? "ashley" | "others" | "all"
---@field savepoints? boolean
---@field hud_words? boolean
---@field hud_timer? boolean
---@field actors_held? boolean

---@class rood.Ui
rood.ui = {}

---Hide layers (no table: the HUD, the game's 2D and the overlay). While held, a change is drawn by a render.
---@param what? rood.UiHide
function rood.ui.hide(what) end

---Show this plugin's hidden layers again.
function rood.ui.show() end

---@return rood.UiHidden
function rood.ui.hidden() end

-- ---- rood.capture (`capture`) ----------------------------------------------------------------

---@class rood.CaptureOptions
---@field scale? integer 2..4 are not supported yet (a third result says so).
---Only inside a folder the plugin's `fs.write` grant names.
---@field path? string
---@field done? fun(result: rood.PhotoCaptureResult)

---@class rood.Capture
rood.capture = {}

---The folder photos go to (`pc/user/photos`, `ROOD_PHOTOS`).
---@type string
rood.capture.folder = ""

---Save the next picture presented once the frozen moment is drawn (post applied, read back before
---the overlay) as a PNG. Returns the path, an id, and a note when something is not supported.
---@param opts? rood.CaptureOptions
---@return string path
---@return integer id
---@return string? note
function rood.capture.photo(opts) end

---@param id integer
---@return rood.PhotoCaptureResult?
function rood.capture.status(id) end

-- ---- rood.input (`input.capture`) ------------------------------------------------------------

---@class rood.InputStick
---@field x number -1..1, down +y.
---@field y number

---@class rood.InputState
---The buttons held: `{cross = true, ...}`.
---@field held table<string, boolean>
---@field left rood.InputStick
---@field right rood.InputStick
---@field l2 number 0..1 (-1 bound to buttons).
---@field r2 number

---@class rood.InputEvent: rood.InputState
---@field type "button" | "key" | "analog" | "released"
---A button's PS1 name (`cross`, `circle`, `start`, `up`, ...) or a key's settings name.
---@field name? string
---@field down? boolean
---`pad`, `keyboard` or `rpc`.
---@field device? "pad" | "keyboard" | "rpc"
---@field dt? number With `analog`.
---@field reason? string With `released`.

---@class rood.Input
rood.input = {}

---Take the keyboard, gamepad and RPC input from the game (one plugin at a time). Escape or Start
---gives it back (a `released` event). Returns true, or nil and why.
---@param fn fun(e: rood.InputEvent)
---@return true | nil ok
---@return string? why
function rood.input.capture(fn) end

function rood.input.release() end

---@return boolean
function rood.input.captured() end

---@return rood.InputState
function rood.input.state() end
