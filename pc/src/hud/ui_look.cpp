#include "hud/ui_look.h"
#include <stdio.h>
#include <map>
#include <memory>
#include <string>

const prefab::Json* pc_ui_look(const char* name)
{
    static std::map<std::string, std::unique_ptr<prefab::Json>> cache;
    auto it = cache.find(name);
    if (it != cache.end())
        return it->second.get();
    std::unique_ptr<prefab::Json> parsed;
    std::string path = std::string("pc/assets/ui/classic_") + name + ".json";
    if (FILE* f = fopen(path.c_str(), "rb")) {
        std::string text;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            text.append(buf, n);
        fclose(f);
        auto j = std::make_unique<prefab::Json>();
        std::string error;
        if (prefab::json_parse(text.c_str(), *j, &error))
            parsed = std::move(j);
        else
            fprintf(stderr, "classic_%s.json: %s\n", name, error.c_str());
    }
    return (cache[name] = std::move(parsed)).get();
}
