/* The extension system's entry points for the game (pc/src/lua;
 * pc/docs/Extensions.md "Where Lua runs"). Every call is on the game thread. */
#ifndef ROOD_LUA_RUNTIME_H
#define ROOD_LUA_RUNTIME_H
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif

char* pc_user_plugin_file(const char* relative); /* first matching user folder; free the returned path */
void pc_lua_init(void);       /* main(), after the settings load: finds and loads the plugins */
void pc_lua_shutdown(void);   /* atexit, and before an engine reload: writes what plugins stored, stops the plugin threads; runs no Lua; once */
void pc_lua_settings_stop(void); /* before a restart from a snapshot: plugin settings written, their writer stopped */
void pc_lua_tick(void);       /* pc_tick: once per game vsync while the game runs */
void pc_lua_frame(double dt); /* pc_overlay_frame: once per built overlay frame (the Vulkan presenter builds one per game field and draws it for each image; the GL one per image), the ImGui frame open */
void pc_lua_reload_all(void); /* every plugin loads again at the next safe point (the Option pages' action) */
/* RPC method lua (dev_rpc.c): the params object's text; the reply's JSON in out
 * (its length), or < 0 with the error's text in out. */
int pc_lua_rpc(const char* params, char* out, int size);
/* A core event to every plugin (payload: JSON, or NULL); returns how many handlers ran. */
int pc_lua_emit_json(const char* event, const char* json);
/* settings.cfg (project_settings.cpp): plugins_elevated, plugin_enabled, plugin_order,
 * plugin_grant, plugin_budget_ms, ... begin/end bracket a whole file's load. */
void pc_lua_settings_begin(void);
int pc_lua_settings_parse(const char* key, const char* rest); /* 1: a plugin line */
void pc_lua_settings_end(void);
void pc_lua_settings_write(FILE* f);
/* The dev overlay's Lua console (lua_console.cpp). */
void pc_lua_console_menu_item(void);
void pc_lua_console_window(void);
/* Developer tool windows in Lua (lua_dev_tools.cpp): the Window menu's entries, the open windows
 * (while the overlay shows), and whether one with keys = true has the keyboard (the editor's
 * shortcuts stand aside). */
void pc_lua_dev_menu_items(void);
void pc_lua_dev_windows(void);
int pc_lua_dev_keys(void);
/* A C++ tool window a Lua window may replace (rood.dev.window{replaces}): registered with its open flag;
 * replaced: a Lua window does it now (the C++ one is neither drawn nor in the menu). */
void pc_lua_dev_replaceable(const char* name, bool* open);
int pc_lua_dev_replaced(const char* name);

#ifdef __cplusplus
}
#endif
#endif
