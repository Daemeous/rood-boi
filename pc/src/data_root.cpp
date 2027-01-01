/* Where the unpacked files of the disc are, or go (data_root.h). */
#include "data_root.h"
#include "content_root.h"
#include "setup_disc.h"
#include <SDL3/SDL.h>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace fs = std::filesystem;

namespace {
std::mutex lock;
std::string found;   /* the resolved root ("": not yet), UTF-8 */
int marked = -1;     /* whether it holds a whole tree; -1: not looked yet */

bool has_tree(const fs::path& folder) { return pc_setup_tree_marked(content::utf8(folder).c_str()) != 0; }

/* A folder this user can make files in, asked by making one: permission bits do not tell on Windows. */
bool writable(const fs::path& folder)
{
    std::error_code ec;
    const fs::path into = fs::is_directory(folder / "data", ec) ? folder / "data" : folder;
    const std::string probe = content::utf8(into / (".rood-boi-write-test-" + std::to_string(SDL_GetTicksNS())));
    SDL_IOStream* f = SDL_IOFromFile(probe.c_str(), "wb");
    if (!f)
        return false;
    SDL_CloseIO(f);
    SDL_RemovePath(probe.c_str());
    return true;
}

fs::path executable_folder()
{
    const char* base = SDL_GetBasePath();
    return base ? fs::u8path(base) : fs::path(".");
}

void resolve()
{
    if (!found.empty())
        return;
    const char* mode = std::getenv("ROOD_ASSETS");
    fs::path root = content::env_path("ROOD_DATA_ROOT");
    if (root.empty() && mode && *mode)
        root = "."; /* a developer's: data/ in the working directory, whatever it holds */
    if (!root.empty()) {
        marked = has_tree(root);
        found = content::utf8(root);
        return;
    }
    /* The game's folder: the one it reads its own files from (the working directory), else the executable's. */
    std::error_code ec;
    const fs::path game = fs::is_directory("pc/assets", ec) ? fs::path(".") : executable_folder(), user = content::user_dir();
    for (const fs::path& folder : { game, executable_folder(), user })
        if (has_tree(folder)) {
            marked = 1;
            found = content::utf8(folder);
            return;
        }
    marked = 0;
    /* (found stays open: where a tree would go is asked only by who writes one) */
}
} // namespace

extern "C" int pc_asset_tree_verified(void)
{
    std::lock_guard<std::mutex> hold(lock);
    if (marked < 0)
        resolve();
    return marked;
}

extern "C" const char* pc_data_root(void)
{
    std::lock_guard<std::mutex> hold(lock);
    resolve();
    if (found.empty()) {
        std::error_code ec;
        const fs::path game = fs::is_directory("pc/assets", ec) ? fs::path(".") : executable_folder();
        found = content::utf8(writable(game) ? game : content::user_dir());
    }
    return found.c_str();
}

extern "C" int pc_folder_writable(const char* utf8)
{
    return writable(fs::u8path(utf8));
}

extern "C" void pc_data_root_reset(void)
{
    std::lock_guard<std::mutex> hold(lock);
    found.clear();
    marked = -1;
}
