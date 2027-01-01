// The setup screen's state, shared by its two files (ui_setup.cpp: the steps; ui_setup_draw.cpp: the picture). Game thread only; the
// worker thread's part is `Work`.
#pragma once
#include "light_prefabs.h" // prefab::Json
#include "setup_disc.h"
#include "ui/ui_draw_internal.h"
#include "ui/ui_setup.h"
#include <atomic>
#include <map>
#include <string>
#include <vector>

namespace setup {

enum Step { DISC, UNPACK, DISPLAY, STEPS };

struct Option {
    std::string key, help, label;
    std::vector<std::pair<std::string, std::string>> help_values; // value, the sentence while it has that value; others: help
    std::vector<std::pair<std::string, std::string>> names;   // value, as the catalog's row shows it: for a set's value not applied yet
    std::vector<std::pair<std::string, std::string>> choices; // value, name; empty: the catalog's row (ui_settings.h)
};
struct Page {
    std::string id, title;
    std::vector<Option> options;
};
struct Choice {
    std::string id, name, text, text_own; // text_own: when it opens on the player's own settings
};
// pc/assets/ui/setup.json
struct Data {
    std::string title, preselected = "enhanced";
    std::string step_name[STEPS], step_title[STEPS], step_text[STEPS];
    std::map<std::string, std::string> strings, words; // words: "<key>.<value>" detected, in plain words
    std::map<std::string, float> layout;
    std::vector<Choice> choices;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> sets;
    std::vector<Page> pages;
    std::vector<std::pair<int, int>> sizes;
    const char* s(const char* key) const;
    float l(const char* key) const;
};
const Data& data(); // read again when the file changes

struct View {
    Step step = DISC;
    pc_setup_mode mode = SETUP_FIRST_RUN;
    std::string image;       // UTF-8
    bool typing = false;
    std::string typed;
    size_t caret = 0;
    enum Task { NONE, CHECK, WRITE, VERIFY } running = NONE;
    bool checked = false;    // `report` is the image's check
    bool unpacked = false;   // a whole tree is there
    bool failed = false;     // the unpack ended without one
    pc_setup_report report{};
    std::string repair;      // which unpacked file was found wrong, until all are right again
    std::string message;     // the last result in a sentence
    std::string choice;      // original | enhanced | custom
    std::string base;        // with custom: the set its pages show, written with the first option changed or at the end; "": the settings as they are
    bool own = false;        // from Options, and the settings are neither set: custom is the player's own
    int page = 0;
    std::string focus;       // the focused item's id
};
extern View view;
extern std::atomic<unsigned long long> done_bytes, total_bytes;

// What the player can do; each checks that it may.
void choose_file();
void set_image(const std::string& path);
bool can_next();
void next();
void back();
void quit();
void check_again(); // the unpacked files
void poll();        // the worker's and the chooser's results
void select(const std::string& choice); // writes nothing
const std::string& choice_text(const Choice& c);
void begin_typing();
void end_typing(bool keep);

struct Row { // an option as it stands
    std::string label, value, note, help;
    bool enabled = true, toggle = false;
    int index = -1, count = 0;
};
Row row(const Option& o);
bool change(const Option& o, int delta);
bool set_option(const std::string& key, const std::string& value, std::string* why);
std::string detected(const char* key); // lighting_preset, aa: this graphics card's

bool fullscreen();
void set_fullscreen(bool on);
std::pair<int, int> window_size();
void set_window_size(int w, int h);
void step_window_size(int delta);

// The three checks in the order they run (format, release, start-up files): 1 right, 0 wrong, -1 not reached.
void check_states(int out[3]);
std::string detected_words(); // what Enhanced was chosen as for this graphics card, a sentence; "" when the data has no words for it
int seconds_left();           // the unpack's, by its rate so far; -1 while that says nothing yet

void draw(const uidraw::Frame& f, const ui::Theme& t, float dt, uidraw::Pointer& m); // ui_draw.cpp calls it

unsigned pressed(); // PAD_* pressed since the last call, repeats of a held direction included

} // namespace setup
