// The setup screen's steps (ui_setup.h): the image's check and the unpack on a worker thread, the sets and the options through the settings,
// the pad, the RPC. The picture is ui_setup_draw.cpp's.
#include "ui/ui_setup_state.h"
#include "antialias.h"
#include "content_root.h"
#include "data_root.h"
#include "draw_items.h"
#include "host_thread.h"
#include "lighting_quality.h"
#include "pad_input.h"
#include "platform.h"
#include "ui/ui_settings.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>

using prefab::Json;

extern "C" {
#include "asset_catalog.h"
#include "frames.h"
extern int pc_window_enabled;
extern int pc_player_started; // player_start.cpp
extern char pc_setup_image[]; // project_settings.cpp: settings setup_image
void pc_settings_apply(const char* text);
int pc_settings_line(const char* key, char* out, int size);
void pc_settings_touched(const char* key);
void pc_settings_save(void);
void pc_setup_quit(void); // dev_rpc.c: the program ends, no auto-snapshot (there is no game yet)
int pc_window_mode_get(void);
void pc_window_mode_set(int mode);
void pc_window_remember_set(int on);
void pc_window_size_set(int w, int h); // boot_window.c
void pc_window_screen_size(int* w, int* h);
unsigned pc_window_buttons(void);

void pc_display_env(int frame, const int area[4]);
void pc_vram_clear(int x, int y, int w, int h, int r, int g, int b);
void pc_frame_kept_close(void);
void pc_hwc_vsync_boundary(void) __attribute__((weak));
void pc_tick(void); // the host's vsync: the window's events, the RPC, the picture (the game's own, pc_vblank_wait, needs the game's stack)
}

namespace setup {

View view;
std::atomic<unsigned long long> done_bytes{0}, total_bytes{0};
static std::atomic<unsigned long long> start_bytes{0}, start_ms{0};

namespace {
bool active = false, finished = false;

// ---- the data ----
Data loaded;
long long loaded_time = -1;
Uint64 looked_ms = 0;

const char* data_path()
{
    const char* path = std::getenv("ROOD_UI_SETUP");
    return path && *path ? path : "pc/assets/ui/setup.json";
}
std::string text_of(const Json* j, const char* key)
{
    const Json* v = j ? j->get(key) : nullptr;
    return v && v->type == Json::String ? v->string : std::string();
}
bool parse(const char* text, Data& d, std::string* error)
{
    Json root;
    if (!prefab::json_parse(text, root, error))
        return false;
    d.title = text_of(&root, "title");
    d.preselected = text_of(&root, "preselected");
    if (const Json* steps = root.get("steps"))
        for (size_t i = 0; i < steps->items.size() && i < STEPS; ++i)
            d.step_name[i] = text_of(&steps->items[i], "name"), d.step_title[i] = text_of(&steps->items[i], "title"),
            d.step_text[i] = text_of(&steps->items[i], "text");
    if (const Json* strings = root.get("strings"))
        for (const auto& m : strings->members)
            d.strings[m.first] = m.second.string;
    if (const Json* words = root.get("detected_words"))
        for (const auto& m : words->members)
            d.words[m.first] = m.second.string;
    if (const Json* layout = root.get("layout"))
        for (const auto& m : layout->members)
            d.layout[m.first] = (float)m.second.number;
    if (const Json* choices = root.get("choices"))
        for (const Json& c : choices->items)
            d.choices.push_back({text_of(&c, "id"), text_of(&c, "name"), text_of(&c, "text"), text_of(&c, "text_own")});
    if (const Json* sets = root.get("sets"))
        for (const auto& set : sets->members)
            for (const auto& m : set.second.members)
                d.sets[set.first].push_back({m.first, m.second.string});
    if (const Json* pages = root.get("custom"))
        for (const Json& p : pages->items) {
            Page page{text_of(&p, "id"), text_of(&p, "title"), {}};
            if (const Json* options = p.get("options"))
                for (const Json& o : options->items) {
                    Option option{text_of(&o, "key"), text_of(&o, "help"), text_of(&o, "label"), {}, {}, {}};
                    if (const Json* help = o.get("help_values"))
                        for (const auto& m : help->members)
                            option.help_values.push_back({m.first, m.second.string});
                    if (const Json* names = o.get("names"))
                        for (const auto& m : names->members)
                            option.names.push_back({m.first, m.second.string});
                    if (const Json* choices = o.get("choices"))
                        for (const Json& c : choices->items)
                            option.choices.push_back({text_of(&c, "value"), text_of(&c, "name")});
                    page.options.push_back(option);
                }
            d.pages.push_back(page);
        }
    if (const Json* sizes = root.get("window_sizes"))
        for (const Json& s : sizes->items)
            if (s.items.size() == 2)
                d.sizes.push_back({(int)s.items[0].number, (int)s.items[1].number});
    if (d.sets.empty() || d.pages.empty()) {
        *error = "no sets or no custom pages";
        return false;
    }
    return true;
}

// ---- the worker: one task at a time ----
struct Work {
    SDL_Thread* thread = nullptr;
    std::string image, root;
    View::Task task = View::NONE;
    volatile int cancel = 0;
    std::atomic<bool> ended{false};
    pc_setup_report report{};
} work;
std::string queued_image; // chosen while a check ran
bool image_queued = false;

void progress(void*, unsigned long long done, unsigned long long total, const char*)
{
    if (!total_bytes) // (the first report: what was already there)
        start_bytes = done, start_ms = SDL_GetTicks();
    total_bytes = total, done_bytes = done;
}
int SDLCALL work_main(void*)
{
    pc_thread_name("setup");
    if (work.task == View::CHECK)
        pc_setup_check(work.image.c_str(), &work.report);
    else if (work.task == View::VERIFY)
        pc_setup_verify(work.root.c_str(), progress, nullptr, &work.cancel, &work.report);
    else
        pc_setup_unpack(work.image.c_str(), work.root.c_str(), progress, nullptr, &work.cancel, &work.report);
    work.ended = true;
    return 0;
}
void start(View::Task task)
{
    work.image = view.image, work.root = pc_data_root();
    work.task = view.running = task;
    work.cancel = 0, work.ended = false, work.report = {};
    done_bytes = total_bytes = 0;
    work.thread = SDL_CreateThread(work_main, "setup", nullptr);
    if (!work.thread)
        work_main(nullptr); // (here, then: the screen stands still meanwhile)
}
void start_check()
{
    view.checked = view.failed = false;
    view.message.clear();
    if (!view.image.empty())
        start(View::CHECK);
}
void save() { pc_settings_save(); }
void find_image()
{
    const char* named = std::getenv("ROOD_DISC");
    for (const char* path : {named ? named : "", (const char*)pc_setup_image, "disks/SLUS-01040.bin"})
        if (*path && SDL_GetPathInfo(path, nullptr)) {
            view.image = path;
            break;
        }
    start_check();
}

void work_poll()
{
    if (view.running == View::NONE || !work.ended)
        return;
    SDL_WaitThread(work.thread, nullptr);
    work.thread = nullptr;
    View::Task task = view.running;
    view.running = View::NONE;
    view.report = work.report;
    view.message = pc_setup_message(&work.report);
    bool ok = work.report.result == PC_SETUP_OK;
    if (task == View::VERIFY) {
        if (work.report.result == PC_SETUP_BAD_FILE) {
            view.unpacked = false;
            view.repair = view.message;
            pc_data_root_reset();
            find_image();
        } else if (!ok)
            view.message.clear();
    } else if (task == View::CHECK) {
        view.checked = true;
        if (ok) {
            SDL_strlcpy(pc_setup_image, view.image.c_str(), 512);
            save();
            if (view.focus == "choose" || view.focus == "path" || view.focus.empty())
                view.focus = "next";
        } else if (view.focus == "next")
            view.focus = "choose";
    } else {
        view.unpacked = ok;
        if (ok)
            view.repair.clear();
        view.failed = !ok;
        view.focus = ok ? "next" : "retry";
        if (work.report.result == PC_SETUP_CANCELLED)
            view.step = DISC, view.failed = false, view.message.clear(), view.report = {}, view.focus = "next";
        else if (work.report.result == PC_SETUP_NO_FILE)
            view.step = DISC, view.checked = true; // the image went away: the first step says so
    }
    if (image_queued) {
        image_queued = false;
        view.image = queued_image;
        start_check();
    }
}

// ---- the file chooser (its answer comes on any thread) ----
std::mutex chosen_lock;
std::string chosen;
bool has_chosen = false;
void SDLCALL chosen_file(void*, const char* const* files, int)
{
    if (!files) {
        std::fprintf(stderr, "[setup] no file chooser: %s\n", SDL_GetError());
        return;
    }
    if (!files[0])
        return;
    std::lock_guard<std::mutex> hold(chosen_lock);
    chosen = files[0], has_chosen = true;
}
void chooser_open(void*)
{
    static char name[64];
    SDL_strlcpy(name, data().s("filter"), sizeof name);
    static const SDL_DialogFileFilter filters[] = {{name, "bin;cue"}};
    pc_window_state st;
    pc_host_window_state(&st);
    SDL_ShowOpenFileDialog(chosen_file, nullptr, SDL_GetWindowFromID(st.window_id), filters, 1, nullptr, false);
}

// ---- the pad ----
unsigned held = 0, fresh = 0, swallow = 0;
Uint64 repeat_at = 0;

// ---- settings ----
std::string line_value(const std::string& key)
{
    char line[1024];
    if (!pc_settings_line(key.c_str(), line, sizeof line))
        return "";
    const char* space = std::strchr(line, ' ');
    return space ? space + 1 : "";
}
bool same_value(const std::string& a, const std::string& b)
{
    if (a == b)
        return true;
    char *ea, *eb;
    double x = std::strtod(a.c_str(), &ea), y = std::strtod(b.c_str(), &eb);
    return !a.empty() && !b.empty() && !*ea && !*eb && std::fabs(x - y) < 1e-4;
}
std::string wanted(const std::string& key, const std::string& value) { return value == "detect" ? detected(key.c_str()) : value; }

void apply_set(const std::string& id)
{
    auto set = data().sets.find(id);
    if (set == data().sets.end())
        return;
    std::string preset, rest;
    for (const auto& kv : set->second) {
        pc_settings_touched(kv.first.c_str()); // the player's now, whatever the environment set
        (kv.first == "lighting_preset" ? preset : rest) += kv.first + " " + wanted(kv.first, kv.second) + "\n";
    }
    pc_settings_apply((preset + rest).c_str());
    save();
}
// The value Custom shows: the set it starts from until that is written, else the setting's.
std::string shown_value(const std::string& key)
{
    auto set = view.choice == "custom" ? data().sets.find(view.base) : data().sets.end();
    if (set != data().sets.end())
        for (const auto& kv : set->second)
            if (kv.first == key)
                return wanted(key, kv.second);
    return line_value(key);
}
void look_at_settings() { view.own = view.mode == SETUP_FROM_OPTIONS && !std::strcmp(pc_setup_look(), "custom"); }
void write_base()
{
    if (!view.base.empty())
        apply_set(view.base);
    view.base.clear();
}
const Option* find_option(const std::string& key)
{
    for (const Page& p : data().pages)
        for (const Option& o : p.options)
            if (o.key == key)
                return &o;
    return nullptr;
}
bool image_ok() { return view.checked && view.report.result == PC_SETUP_OK && view.running == View::NONE; }

void open(pc_setup_mode mode)
{
    view = View();
    view.mode = mode;
    view.unpacked = pc_asset_tree_verified();
    view.choice = mode == SETUP_FIRST_RUN ? data().preselected : pc_setup_look();
    look_at_settings();
    active = true, finished = false;
    fresh = 0; // (a button held as it opens is not a press here)
    view.focus = "next";
    if (!view.unpacked) {
        find_image();
        if (view.image.empty())
            view.focus = "choose";
    }
}
void finish()
{
    if (view.choice != "custom")
        apply_set(view.choice);
    else
        write_base();
    save();
    active = false, finished = true;
    if (view.mode == SETUP_FIRST_RUN) {
        pc_unsetenv("ROOD_DISC"); // (it named nothing the game could read; this run plays from the tree)
        pc_asset_source_reset();
    } else
        pc_data_root_reset();
}
} // namespace

void poll()
{
    work_poll();
    std::lock_guard<std::mutex> hold(chosen_lock);
    if (has_chosen) {
        has_chosen = false;
        set_image(chosen);
    }
}
void check_again()
{
    if (view.unpacked && view.running == View::NONE)
        start(View::VERIFY);
}

const char* Data::s(const char* key) const
{
    auto it = strings.find(key);
    return it == strings.end() ? key : it->second.c_str();
}
float Data::l(const char* key) const
{
    auto it = layout.find(key);
    return it == layout.end() ? 0.0f : it->second;
}
const Data& data()
{
    Uint64 now = SDL_GetTicks();
    if (loaded_time >= 0 && now - looked_ms < 500)
        return loaded;
    looked_ms = now;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(data_path(), &info)) {
        if (loaded_time < 0)
            std::fprintf(stderr, "[setup] %s is missing\n", data_path());
        loaded_time = 0;
        return loaded;
    }
    if (info.modify_time == loaded_time)
        return loaded;
    loaded_time = info.modify_time;
    char* text = (char*)SDL_LoadFile(data_path(), nullptr);
    Data d;
    std::string error;
    if (text && parse(text, d, &error))
        loaded = std::move(d);
    else
        std::fprintf(stderr, "[setup] %s: %s\n", data_path(), error.c_str());
    SDL_free(text);
    return loaded;
}

void choose_file()
{
    if (view.step == DISC && view.running != View::WRITE)
        pc_host_window_call(chooser_open, nullptr);
}
void set_image(const std::string& path)
{
    std::string p = path;
    // (a path pasted from a file manager: quoted, or a file:// address)
    while (!p.empty() && (p.back() == ' ' || p.back() == '\n' || p.back() == '\r' || p.back() == '"' || p.back() == '\''))
        p.pop_back();
    size_t from = p.find_first_not_of(" \"'");
    p = from == std::string::npos ? "" : p.substr(from);
    if (view.step != DISC || view.running == View::WRITE)
        return;
    if (view.running == View::CHECK) {
        queued_image = p, image_queued = true;
        return;
    }
    view.image = p;
    start_check();
}
bool can_next()
{
    switch (view.step) {
    case DISC: return image_ok() || (view.unpacked && view.running == View::NONE);
    case UNPACK: return view.unpacked && view.running == View::NONE;
    default: return true;
    }
}
void next()
{
    if (!can_next())
        return;
    if (view.step == DISC) {
        view.step = UNPACK, view.failed = false;
        view.focus = "cancel";
        if (view.unpacked) {
            view.focus = "next";
            if (view.mode == SETUP_FROM_OPTIONS)
                view.step = DISPLAY; // (nothing to unpack)
        } else
            start(View::WRITE);
    } else if (view.step == UNPACK) {
        view.step = DISPLAY;
        view.focus = "next";
    } else
        finish();
}
void back()
{
    if (view.running == View::WRITE || view.running == View::VERIFY) {
        work.cancel = 1;
        return;
    }
    if (view.step == DISPLAY)
        view.step = view.mode == SETUP_FROM_OPTIONS ? DISC : UNPACK, view.focus = "next";
    else if (view.step == UNPACK)
        view.step = DISC, view.failed = false, view.focus = "next";
    else if (view.mode == SETUP_FROM_OPTIONS)
        quit(); // (back to the menu)
}
void quit()
{
    work.cancel = 1;
    if (work.thread)
        SDL_WaitThread(work.thread, nullptr);
    work.thread = nullptr;
    view.running = View::NONE;
    if (view.mode == SETUP_FROM_OPTIONS) {
        pc_data_root_reset();
        active = false;
    } else
        pc_setup_quit();
}
void select(const std::string& choice)
{
    if (choice == view.choice)
        return;
    look_at_settings();
    // Custom starts from the set that was chosen before it, so its options show what that set is; from Options, a player's own settings come
    // before any set that was only looked at.
    view.base = choice != "custom" || view.own || view.choice == pc_setup_look() ? "" : view.choice;
    view.choice = choice;
}
const std::string& choice_text(const Choice& c) { return view.own && !c.text_own.empty() ? c.text_own : c.text; }
void begin_typing() { view.typing = true, view.typed = view.image, view.caret = view.typed.size(); }
void end_typing(bool keep)
{
    view.typing = false;
    if (keep)
        set_image(view.typed);
}

std::string detected(const char* key)
{
    const char *preset = nullptr, *aa = nullptr;
    pc_lighting_detected(&preset, &aa);
    return !std::strcmp(key, "aa") ? aa : preset;
}
Row row(const Option& o)
{
    Row r;
    r.label = o.label, r.help = o.help;
    if (!o.help_values.empty()) {
        const std::string now = shown_value(o.key);
        for (const auto& h : o.help_values)
            if (same_value(h.first, now))
                r.help = h.second;
    }
    if (!o.choices.empty()) {
        std::string now = shown_value(o.key), best = detected(o.key.c_str());
        r.count = (int)o.choices.size();
        r.value = now;
        for (int i = 0; i < r.count; ++i)
            if (same_value(o.choices[(size_t)i].first, now))
                r.index = i, r.value = o.choices[(size_t)i].second;
        if (o.key == "aa" && now == best)
            r.note = data().s("recommended");
        return r;
    }
    int i = pc_ui_settings_catalog_index(o.key.c_str());
    pc_ui_setting_row c;
    if (i < 0 || !pc_ui_settings_catalog_row(i, &c)) {
        r.enabled = false;
        return r;
    }
    if (r.label.empty())
        r.label = c.label;
    r.value = c.value, r.enabled = c.enabled != 0, r.index = c.index, r.count = c.count, r.toggle = c.kind == PC_UI_SET_TOGGLE;
    if (!view.base.empty()) { // (the catalog's row has the setting's value: the set's, by its name)
        const std::string now = shown_value(o.key);
        const char* name = nullptr;
        char* end = nullptr;
        long i_now = std::strtol(now.c_str(), &end, 10);
        bool listed = c.kind == PC_UI_SET_TOGGLE || c.kind == PC_UI_SET_CHOICE;
        if (!same_value(now, line_value(o.key))) {
            r.index = -1, r.value = now;
            if (listed && !now.empty() && !*end && pc_ui_settings_catalog_choice(i, (int)i_now, &name, nullptr) && name)
                r.index = (int)i_now, r.value = name;
            for (const auto& n : o.names)
                if (same_value(n.first, now))
                    r.value = n.second;
        }
    }
    if (!r.enabled || c.reason[0])
        r.note = c.reason;
    else if (o.key == "lighting_preset" && shown_value(o.key) == detected("lighting_preset"))
        r.note = data().s("recommended");
    return r;
}
bool change(const Option& o, int delta)
{
    if (o.choices.empty()) {
        int i = pc_ui_settings_catalog_index(o.key.c_str());
        pc_ui_setting_row c;
        if (i < 0 || !pc_ui_settings_catalog_row(i, &c) || !c.enabled)
            return false;
        if (!view.base.empty() && c.kind == PC_UI_SET_SLIDER) { // at its end: no change, so nothing to write
            const std::string now = shown_value(o.key);
            double v = now == "auto" ? c.max : std::strtod(now.c_str(), nullptr);
            if (delta < 0 ? v <= c.min : v >= c.max)
                return false;
        }
        write_base();
        bool changed = pc_ui_settings_catalog_change(i, delta);
        look_at_settings();
        return changed;
    }
    Row r = row(o);
    int to = r.index < 0 ? 0 : (r.index + delta + r.count) % r.count;
    return set_option(o.key, o.choices[(size_t)to].first, nullptr);
}
bool set_option(const std::string& key, const std::string& value, std::string* why)
{
    auto refuse = [&](const char* reason) {
        if (why)
            *why = reason;
        return false;
    };
    if (view.choice != "custom")
        return refuse("options are Custom's: look {choice: custom} first");
    if (!find_option(key))
        return refuse("not an option of the Custom pages");
    if (value.find('\n') != std::string::npos)
        return refuse("one value");
    if (!view.base.empty() && same_value(shown_value(key), value))
        return true;
    std::string before = line_value(key);
    pc_settings_touched(key.c_str());
    pc_settings_apply((key + " " + value).c_str());
    if (!same_value(line_value(key), value)) {
        pc_settings_apply((key + " " + before).c_str());
        return refuse("not a value of this option");
    }
    if (!view.base.empty()) {
        write_base();
        pc_settings_apply((key + " " + value).c_str());
    }
    look_at_settings();
    save();
    return true;
}

bool fullscreen() { return pc_window_mode_get() != 0; }
void set_fullscreen(bool on)
{
    pc_settings_touched("window_mode");
    pc_window_mode_set(on ? 1 : 0); // borderless: the display keeps its own mode, so nothing can go black
    pc_ui_settings_touch();
}
std::pair<int, int> window_size()
{
    pc_window_state st;
    pc_host_window_state(&st);
    return {st.w, st.h};
}
void set_window_size(int w, int h)
{
    pc_window_remember_set(1); // (else the next start would open at its own size)
    pc_window_size_set(w, h);
    pc_ui_settings_touch();
}
void step_window_size(int delta)
{
    int sw = 0, sh = 0;
    pc_window_screen_size(&sw, &sh);
    std::vector<std::pair<int, int>> sizes;
    for (auto s : data().sizes)
        if (!sw || (s.first <= sw && s.second <= sh))
            sizes.push_back(s);
    if (sizes.empty())
        return;
    auto now = window_size();
    int at = 0;
    long best = -1;
    for (int i = 0; i < (int)sizes.size(); ++i) {
        long d = std::labs((long)sizes[(size_t)i].first - now.first) + std::labs((long)sizes[(size_t)i].second - now.second);
        if (best < 0 || d < best)
            best = d, at = i;
    }
    int to = std::clamp(best ? at : at + delta, 0, (int)sizes.size() - 1); // (a size not listed: the nearest that is)
    set_window_size(sizes[(size_t)to].first, sizes[(size_t)to].second);
}

void check_states(int out[3])
{
    out[0] = out[1] = out[2] = -1;
    switch (view.report.result) {
    case PC_SETUP_NO_FILE: break;
    case PC_SETUP_ISO:
    case PC_SETUP_NOT_RAW: out[0] = 0; break;
    case PC_SETUP_WRONG_RELEASE: out[0] = 1, out[1] = 0; break;
    case PC_SETUP_STARTUP_MISMATCH: out[0] = out[1] = 1, out[2] = 0; break;
    default: out[0] = out[1] = out[2] = 1; break;
    }
}
int seconds_left()
{
    unsigned long long total = total_bytes, done = done_bytes, from = start_bytes, ms = SDL_GetTicks() - start_ms;
    if (view.running != View::WRITE || !total || ms < 2000 || done <= from || done - from < total / 20)
        return -1;
    return (int)std::ceil((double)(total - done) / (double)(done - from) * (double)ms / 1000.0);
}
std::string detected_words()
{
    std::string line;
    for (const char* key : {"lighting_preset", "aa"}) {
        auto words = data().words.find(std::string(key) + "." + detected(key));
        if (words != data().words.end())
            line += (line.empty() ? "" : ", ") + words->second;
    }
    return line.empty() ? line : std::string(data().s("detected")) + ": " + line + ".";
}

unsigned pressed()
{
    unsigned out = fresh;
    fresh = 0;
    return out;
}

} // namespace setup

using namespace setup;

extern "C" int pc_setup_active(void) { return active; }
extern "C" int pc_setup_typing(void) { return active && view.typing; }

extern "C" unsigned pc_setup_buttons(unsigned now)
{
    if (!active) {
        held = now;
        swallow &= now;
        return now & ~swallow;
    }
    swallow = now;
    const unsigned directions = PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT;
    Uint64 ms = SDL_GetTicks();
    unsigned down = now & ~held;
    if (down)
        repeat_at = ms + 400;
    else if ((now & directions) && ms >= repeat_at)
        down = now & directions, repeat_at = ms + 90;
    fresh |= down;
    held = now;
    return 0;
}

extern "C" int pc_setup_key(int key, int down, int repeat, int ctrl, int armed)
{
    if (!view.typing) {
        if (down && !repeat && key == SDLK_ESCAPE)
            back();
        // (the editor's keys do nothing here; the rest are the pad's, boot_window.c)
        return key == SDLK_ESCAPE || (key >= (int)SDLK_F1 && key <= (int)SDLK_F10);
    }
    if (!down)
        return 0; // (the press that opened the field is let go in the game's keys too)
    if (!armed)
        return 1;
    std::string& s = view.typed;
    size_t& at = view.caret;
    auto before = [&](size_t i) {
        do
            --i;
        while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80);
        return i;
    };
    auto after = [&](size_t i) {
        do
            ++i;
        while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80);
        return i;
    };
    if (ctrl && key == SDLK_V) {
        size_t n = pc_host_clipboard(nullptr, 0);
        std::string paste(n + 1, '\0');
        pc_host_clipboard(&paste[0], n + 1);
        pc_setup_text(paste.c_str());
    } else if (key == SDLK_BACKSPACE && at > 0) {
        size_t from = before(at);
        s.erase(from, at - from), at = from;
    } else if (key == SDLK_DELETE && at < s.size())
        s.erase(at, after(at) - at);
    else if (key == SDLK_LEFT && at > 0)
        at = before(at);
    else if (key == SDLK_RIGHT && at < s.size())
        at = after(at);
    else if (key == SDLK_HOME)
        at = 0;
    else if (key == SDLK_END)
        at = s.size();
    else if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_ESCAPE))
        end_typing(key != SDLK_ESCAPE);
    return 1;
}
extern "C" void pc_setup_text(const char* text)
{
    std::string clean;
    for (const char* c = text; *c; ++c)
        if ((unsigned char)*c >= 0x20)
            clean += *c;
    if (!view.typing || view.typed.size() + clean.size() > 500)
        return;
    view.typed.insert(view.caret, clean);
    view.caret += clean.size();
}

extern "C" const char* pc_setup_look(void)
{
    for (const auto& set : data().sets) {
        bool all = true;
        for (const auto& kv : set.second)
            if (!same_value(line_value(kv.first), wanted(kv.first, kv.second))) {
                all = false;
                break;
            }
        if (all)
            return set.first.c_str();
    }
    return "custom";
}

extern "C" int pc_setup_needed(void)
{
    const char *forced = std::getenv("ROOD_SETUP"), *assets = std::getenv("ROOD_ASSETS"), *test = std::getenv("ROOD_TEST"),
               *headless = std::getenv("ROOD_HEADLESS"), *disc = std::getenv("ROOD_DISC");
    bool ask = forced && *forced == '1';
    if (!pc_window_enabled || (forced && *forced == '0') || (assets && *assets))
        return 0;
    if (!ask && ((test && *test && *test != '0') || (headless && *headless)))
        return 0;
    if (ask)
        return 1;
    if (pc_asset_tree_verified())
        return 0;
    if (!pc_player_started)
        return !pc_asset_source_present();
    pc_setup_report r;
    return !(disc && *disc && pc_setup_check(disc, &r) == PC_SETUP_OK);
}

extern "C" void pc_setup_open(void)
{
    if (!active)
        open(SETUP_FROM_OPTIONS);
}

extern "C" void pc_setup_run(void)
{
    std::fprintf(stderr, "[setup] no unpacked game files: the setup screen\n");
    open(SETUP_FIRST_RUN);
    int buffer = 0;
    const int area[4] = {0, 0, 320, 224};
    while (!finished) {
        buffer ^= 1;
        int frame = buffer ? PC_FRAME_1 : PC_FRAME_0, r[4];
        pc_frame_begin();
        pc_frames_place(frame, area, r);
        pc_display_env(frame, area);
        pc_vram_clear(r[0], r[1], r[2], r[3], 0, 0, 0);
        pc_frame_draw();
        pc_window_buttons(); // (it hands them to pc_setup_buttons)
        poll();
        if (finished)
            break;
        pc_frame_kept_close();
        if (pc_hwc_vsync_boundary)
            pc_hwc_vsync_boundary();
        pc_tick();
    }
    std::fprintf(stderr, "[setup] done: the game starts from %s/data\n", pc_data_root());
}

// ---- RPC ----
namespace {
std::string quote(const std::string& s) { return prefab::json_quote(s); }
std::string state_json()
{
    static const char* const steps[] = {"disc", "unpack", "display"};
    std::string j = "{\"active\":" + std::string(active ? "true" : "false");
    j += ",\"mode\":\"" + std::string(view.mode == SETUP_FROM_OPTIONS ? "from_options" : "first_run") + "\"";
    j += ",\"step\":\"" + std::string(steps[view.step]) + "\",\"image\":" + quote(view.image) + ",\"focus\":" + quote(view.focus);
    j += ",\"running\":\"" + std::string(view.running == View::CHECK ? "check" : view.running == View::WRITE ? "unpack" : view.running == View::VERIFY ? "verify" : "") + "\"";
    j += ",\"can_next\":" + std::string(can_next() ? "true" : "false") + ",\"unpacked\":" + (view.unpacked ? "true" : "false");
    j += ",\"checks\":[";
    if (view.checked) {
        int ok[3];
        check_states(ok);
        const char* names[3] = {"check_format", "check_release", "check_startup"};
        for (int i = 0; i < 3; ++i)
            j += std::string(i ? "," : "") + "{\"ok\":" + (ok[i] > 0 ? "true" : ok[i] ? "null" : "false") + ",\"text\":" + quote(data().s(names[i])) + "}";
    }
    j += "],\"files\":" + std::to_string(view.unpacked ? pc_setup_tree_files() : 0) + ",\"repair\":" + quote(view.repair);
    j += ",\"progress\":{\"done\":" + std::to_string(done_bytes) + ",\"total\":" + std::to_string(total_bytes) + "}";
    j += ",\"result\":\"" + std::string(view.checked || view.unpacked || view.failed ? pc_setup_result_name(view.report.result) : "") + "\"";
    j += ",\"message\":" + quote(view.message);
    auto size = window_size();
    j += ",\"window\":{\"fullscreen\":" + std::string(fullscreen() ? "true" : "false") + ",\"width\":" + std::to_string(size.first)
        + ",\"height\":" + std::to_string(size.second) + "}";
    std::string text;
    for (const Choice& c : data().choices)
        if (c.id == view.choice)
            text = choice_text(c);
    j += ",\"text\":" + quote(text) + ",\"choice\":" + quote(view.choice) + ",\"look\":" + quote(pc_setup_look());
    if (view.step == DISPLAY || view.mode == SETUP_FROM_OPTIONS) {
        j += ",\"detected\":{\"lighting_preset\":" + quote(detected("lighting_preset")) + ",\"aa\":" + quote(detected("aa")) + ",\"words\":" + quote(detected_words()) + "},\"pages\":[";
        bool first_page = true;
        for (const Page& p : data().pages) {
            j += (first_page ? "{\"id\":" : ",{\"id\":") + quote(p.id) + ",\"title\":" + quote(p.title) + ",\"options\":[";
            first_page = false;
            bool first = true;
            for (const Option& o : p.options) {
                Row r = row(o);
                j += (first ? "{\"key\":" : ",{\"key\":") + quote(o.key) + ",\"label\":" + quote(r.label) + ",\"help\":" + quote(r.help)
                    + ",\"value\":" + quote(shown_value(o.key)) + ",\"shown\":" + quote(r.value) + ",\"enabled\":" + (r.enabled ? "true" : "false")
                    + ",\"reason\":" + quote(r.enabled ? "" : r.note) + "}";
                first = false;
            }
            j += "]}";
        }
        j += "]";
    }
    return j + "}";
}
} // namespace

extern "C" int pc_setup_rpc(const char* params, char* out, int size)
{
    Json p;
    std::string error;
    auto fail = [&](const std::string& why) {
        SDL_strlcpy(out, why.c_str(), (size_t)size);
        return -1;
    };
    if (!prefab::json_parse(params, p, &error))
        return fail(error);
    std::string action = text_of(&p, "action");
    if (action.empty())
        action = "state";
    if (action == "open") {
        pc_setup_open();
        action = "state";
    }
    if (action != "state" && !active)
        return fail("the setup screen is not open");
    auto number = [&](const char* key, int other) {
        const Json* v = p.get(key);
        return !v ? other : v->type == Json::Bool ? (int)v->boolean : (int)v->number;
    };
    if (action == "image")
        set_image(text_of(&p, "path"));
    else if (action == "next" || action == "finish") {
        if (!can_next() || (action == "finish" && view.step != DISPLAY))
            return fail("this step is not done");
        next();
    } else if (action == "check_again")
        check_again();
    else if (action == "back" || action == "cancel")
        back();
    else if (action == "display") {
        if (p.get("fullscreen"))
            set_fullscreen(number("fullscreen", 0) != 0);
        int w = number("width", 0), h = number("height", 0);
        if (w >= 320 && h >= 240)
            set_window_size(w, h);
    } else if (action == "look") {
        std::string choice = text_of(&p, "choice");
        bool known = false;
        for (const Choice& c : data().choices)
            known |= c.id == choice;
        if (!known)
            return fail("choice: original, enhanced or custom");
        select(choice);
    } else if (action == "apply") {
        if (view.choice != "custom")
            apply_set(view.choice);
    } else if (action == "option") {
        std::string why;
        if (!set_option(text_of(&p, "key"), text_of(&p, "value"), &why))
            return fail(why);
    } else if (action == "page") {
        for (size_t i = 0; i < data().pages.size(); ++i)
            if (data().pages[i].id == text_of(&p, "id"))
                view.page = (int)i;
    } else if (action != "state")
        return fail("action: state, open, check_again, image, next, back, cancel, display, look, apply, option, page or finish");
    std::string j = state_json();
    if ((int)j.size() >= size)
        return fail("the state does not fit");
    std::memcpy(out, j.c_str(), j.size() + 1);
    return (int)j.size();
}
