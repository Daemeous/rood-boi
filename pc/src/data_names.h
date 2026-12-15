/* Names for the game's content numbers (pc/docs/plans/2026-12-15-event-scripts-as-data-design.md, D2): documents and
 * patches say `<namespace>/<kind>.<name>` ("vs/flag.story-step") and the resolver turns that into the number the game
 * uses, and back. `vs` is base content: the committed tables pc/assets/names/vs/<kind>.json (our own ids, never game
 * text). Each enabled plugin declares its own in <plugin>/data/names/<kind>.json, namespace = the plugin's id.
 *
 * A name part that starts with a digit is a numeric fallback, valid forever and only in `vs`:
 *   vs/flag.0x82, vs/item.26          the number (0x hex or decimal);
 *   vs/room.9-5                       zone 9, room 5 (value (zone << 8) | room);
 *   vs/actor.model-0x83 / slot-2      top nibble 0 (a model id) / 1 (a slot), as vs_event_resolveScriptActorReference
 *                                     (so actor names never start with model- or slot-);
 *   vs/actor.0x2003                   any other actor reference as is.
 * Short names ("flag.story-step") resolve in the writer's namespace, then `vs`, then a unique match across the others. */
#ifndef ROOD_DATA_NAMES_H
#define ROOD_DATA_NAMES_H

#include "event_codec.h"

#include <map>
#include <string>
#include <vector>

namespace names {

class Resolver {
public:
    /* Reads the vs tables, then each enabled plugin's data/names/<kind>.json (data::layers()). False when a vs table is
     * unreadable or invalid; a bad plugin table is skipped and listed in warnings(). */
    bool load(std::string* error);
    bool to_number(const std::string& kind, const std::string& name, const std::string& writer_ns, long long* out,
                   std::string* error) const;
    /* The vs table's name for the value, else its fallback; always "vs/...". */
    std::string to_name(const std::string& kind, long long value) const;
    const std::vector<std::string>& warnings() const { return warnings_; }
    /* Where the vs tables are (default pc/assets/names/vs, from the working folder). */
    void set_vs_dir(const std::string& dir) { vs_dir_ = dir; }

private:
    std::string vs_dir_ = "pc/assets/names/vs";
    std::map<std::string, std::map<std::string, std::map<std::string, long long>>> names_; /* kind -> ns -> name */
    std::map<std::string, std::map<long long, std::string>> vs_by_value_;                 /* kind -> value -> name */
    std::vector<std::string> warnings_;
};

/* The codec's NameFns over `r` (which must outlive them). Negative values stay numbers (a name never starts with
 * '-'), and so do room arguments: an instruction's room holds only the slot in the zone its zone argument names.
 * Numbers are always accepted back. `writer_ns` is the namespace short names resolve in first. */
evt::NameFns make_name_fns(const Resolver& r, const std::string& writer_ns = std::string());

} // namespace names

#endif
