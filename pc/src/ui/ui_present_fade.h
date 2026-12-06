#pragma once

#include "imgui.h"
#ifdef ROOD_VULKAN
#include "vk_hooks.h"
#endif

namespace uidraw {

enum PresentFade { ConfirmFade, MapChromeFade, DataLoadFade, ManualTopFade, ManualBottomFade, PresentFadeCount };

struct ScrollSnapshot {
    const ImDrawList* list;
    int first, end;
    float drawn_line, target_line, line_height, duration;
    bool snap;
};

#ifdef ROOD_VULKAN
void vk_fade_target(PresentFade id, float level, float duration, float initial);
void vk_fade_vertices(PresentFade id, const ImDrawList* list, int first, int end, bool inverse);
void vk_scroll_vertices(const ScrollSnapshot& scroll);
#endif

// OpenGL builds the overlay on every present. Vulkan builds it with the
// game field and applies the fade to its recorded vertices at presentation.
inline bool fade_in_presenter(PresentFade id, float level, float duration, float initial)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        vk_fade_target(id, level, duration, initial);
        return true;
    }
#endif
    return false;
}

inline bool scroll_in_presenter()
{
#ifdef ROOD_VULKAN
    return pc_vk_on();
#else
    return false;
#endif
}

inline void scroll_vertices(const ScrollSnapshot& scroll)
{
#ifdef ROOD_VULKAN
    vk_scroll_vertices(scroll);
#endif
}

inline void fade_vertices(PresentFade id, const ImDrawList* list, int first, int end, bool inverse = false)
{
#ifdef ROOD_VULKAN
    vk_fade_vertices(id, list, first, end, inverse);
#endif
}

} // namespace uidraw
