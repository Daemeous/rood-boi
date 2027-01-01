/* A start without a launcher (player_start.h). */
#include "player_start.h"
#include "content_root.h"
#include "data_root.h"
#include "platform.h" /* pc_setenv */
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>

namespace fs = std::filesystem;

namespace {
bool holds_game(const fs::path& folder)
{
    std::error_code ec;
    return fs::is_directory(folder / "pc" / "assets", ec);
}

void set_if_unset(const char* name, const fs::path& value)
{
    const char* now = std::getenv(name);
    if (!now || !*now)
        pc_setenv(name, content::utf8(value).c_str());
}
} // namespace

extern "C" void pc_home_folder(void)
{
    if (holds_game("."))
        return;
    const char* base = SDL_GetBasePath();
    if (!base)
        return;
    std::error_code ec;
    fs::path folder = fs::u8path(base).lexically_normal();
    if (!folder.has_filename())
        folder = folder.parent_path(); /* (SDL's ends in a separator) */
    for (; !holds_game(folder); folder = folder.parent_path())
        if (folder == folder.parent_path())
            return; /* nowhere: the reads fail as they did, each naming its file */
    for (const char* name : { "ROOD_DISC", "ROOD_DATA_ROOT", "ROOD_SETTINGS", "ROOD_OUT", "ROOD_CONTENT", "ROOD_SAVE_DIR", "ROOD_STATES_DIR",
             "ROOD_CARD1", "ROOD_CARD2", "ROOD_PLUGINS", "ROOD_LIGHTS", "ROOD_PHOTOS", "ROOD_SNAPSHOT" }) {
        const fs::path value = content::env_path(name);
        if (!value.empty() && value.is_relative())
            pc_setenv(name, content::utf8(fs::absolute(value, ec)).c_str());
    }
    fs::current_path(folder, ec);
    std::fprintf(stderr, "[start] the game's files are in %s%s\n", content::utf8(folder).c_str(), ec ? ", which cannot be entered" : "");
}

extern "C" int pc_player_started;
int pc_player_started = 0;

extern "C" int pc_player_start(int argc)
{
    const char* test = std::getenv("ROOD_TEST");
    if (argc != 1 || (test && *test && *test != '0'))
        return 0;
    pc_player_started = 1;
    std::error_code ec;
    const fs::path mine = fs::path("pc") / "user", user = content::user_dir();
    fs::create_directories(mine, ec);
    if (pc_folder_writable("pc/user")) {
        set_if_unset("ROOD_SETTINGS", "pc/user/settings.cfg");
        return 1;
    }
    fs::create_directories(user, ec);
    set_if_unset("ROOD_SETTINGS", user / "settings.cfg");
    set_if_unset("ROOD_SAVE_DIR", user / "saves");
    set_if_unset("ROOD_STATES_DIR", user / "states");
    set_if_unset("ROOD_PHOTOS", user / "photos");
    set_if_unset("ROOD_OUT", user / "cache");
    fs::create_directories(user / "cache", ec);
    std::fprintf(stderr, "[start] nothing can be written in the game's folder: settings and saves are in %s\n", content::utf8(user).c_str());
    return 1;
}
