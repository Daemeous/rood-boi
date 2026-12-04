---@meta
-- The base library a plugin sees (pc/src/lua/lua_sandbox.cpp). .luarc.json turns the language
-- server's own base library off, so that what the sandbox removes (`dofile`, `loadfile`, `warn`,
-- and the `io`, `os`, `debug` and `package` libraries) is undefined here instead of silently
-- accepted. The coroutine, table, string, math and utf8 libraries are the language server's own;
-- `string.dump` is removed by the sandbox and is not flagged (the server cannot remove one field).
--
-- Not names of `rood`: pc/tests/lua_stub_test.py reads only `rood.*` lines.

---The plugin's own global table (the sandbox's `_G`).
---@class _G
_G = {}

_VERSION = "Lua 5.4"

---@generic T
---@param v? T
---@param message? any
---@param ... any
---@return T
---@return any ...
function assert(v, message, ...) end

---Only these options: the sandbox refuses the others (`count`, `collect`, `step`, `isrunning`).
---@param opt? "collect" | "count" | "step" | "isrunning"
---@param arg? integer
---@return any
function collectgarbage(opt, arg) end

---@param message any
---@param level? integer
function error(message, level) end

---@param object any
---@return table?
function getmetatable(object) end

---@generic T: table, V
---@param t T
---@return fun(table: V[], i?: integer): integer, V
---@return T
---@return integer
function ipairs(t) end

---Text only (a string, or a function returning pieces): the sandbox has no binary chunks.
---@param chunk string | fun(): string?
---@param chunkname? string
---@param mode? "t"
---@param env? table
---@return function? chunk
---@return string? error
function load(chunk, chunkname, mode, env) end

---@generic K, V
---@param table table<K, V>
---@param index? K
---@return K?
---@return V?
function next(table, index) end

---@generic T: table, K, V
---@param t T
---@return fun(table: table<K, V>, index?: K): K, V
---@return T
---@return nil
function pairs(t) end

---@param f function
---@param ... any
---@return boolean success
---@return any ...
function pcall(f, ...) end

---Writes to the game's log.
---@param ... any
function print(...) end

---@param v1 any
---@param v2 any
---@return boolean
function rawequal(v1, v2) end

---@param table table
---@param index any
---@return any
function rawget(table, index) end

---@param v table | string
---@return integer
function rawlen(v) end

---@generic T: table
---@param table T
---@param index any
---@param value any
---@return T
function rawset(table, index, value) end

---`require("a.b")` loads `a/b.lua` from the plugin's own folder (no hidden files, at most 8 folders deep).
---@param modname string
---@return any
---@return any loaderdata
function require(modname) end

---@param index integer | "#"
---@param ... any
---@return any ...
function select(index, ...) end

---Refuses a `__gc` field (a finalizer would run outside the budget: use `rood.on("unload", ...)` or `<close>`).
---@generic T
---@param table T
---@param metatable? table
---@return T
function setmetatable(table, metatable) end

---@param e any
---@param base? integer
---@return number?
function tonumber(e, base) end

---@param v any
---@return string
function tostring(v) end

---@param v any
---@return "nil" | "number" | "string" | "boolean" | "table" | "function" | "thread" | "userdata"
function type(v) end

---@param f function
---@param msgh function
---@param ... any
---@return boolean success
---@return any ...
function xpcall(f, msgh, ...) end
