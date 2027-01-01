// Developer overlay on Vulkan: Dear ImGui's upstream Vulkan backend
// (imgui_impl_vulkan, MIT) drawing into the presenter's window image with
// dynamic rendering. dev_overlay.cpp builds the UI as on OpenGL.
#ifndef IMGUI_IMPL_VULKAN_NO_PROTOTYPES
#define IMGUI_IMPL_VULKAN_NO_PROTOTYPES /* as build_boot.py compiles imgui_impl_vulkan.cpp */
#endif
#include "vk_core.h"
#include "ui/ui_present_fade.h"
#include "imgui.h"
#include "backends/imgui_impl_vulkan.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <unordered_map>
#include <vector>

static bool ready;

static PFN_vkVoidFunction load(const char* name, void*)
{
    /* What reaches a queue goes through vk_core's (vk_show_lock): the queue may be another thread's too. */
    if (!strcmp(name, "vkQueueSubmit"))
        return (PFN_vkVoidFunction)vkQueueSubmit;
    if (!strcmp(name, "vkQueueWaitIdle"))
        return (PFN_vkVoidFunction)vkQueueWaitIdle;
    if (!strcmp(name, "vkDeviceWaitIdle"))
        return (PFN_vkVoidFunction)vkDeviceWaitIdle;
    /* Instance-level entry points (physical device, surface) come from the
     * instance: asking the device for them is invalid usage. */
    bool instance_level = !strncmp(name, "vkGetPhysicalDevice", 19) || !strncmp(name, "vkEnumeratePhysicalDevices", 26)
                       || !strcmp(name, "vkDestroySurfaceKHR");
    PFN_vkVoidFunction f = !instance_level && vkGetDeviceProcAddr ? vkGetDeviceProcAddr(vk.device, name) : nullptr;
    return f ? f : vk_get_instance_proc_addr(vk.instance, name);
}

extern "C" int pc_vk_overlay_init(void)
{
    if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_3, load)) {
        fprintf(stderr, "[overlay] Vulkan backend functions unavailable\n");
        return 0;
    }
    static const VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    ImGui_ImplVulkan_InitInfo info = {};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = vk.instance;
    info.PhysicalDevice = vk.gpu;
    info.Device = vk.device;
    info.QueueFamily = vk.queue_family;
    info.Queue = vk.queue;
    info.PipelineCache = vk.pipeline_cache; /* persisted between runs (vk_core.c) */
    info.DescriptorPoolSize = 64;
    info.MinImageCount = 2;
    info.ImageCount = VK_FRAMES + 1;
    info.UseDynamicRendering = true;
    info.PipelineInfoMain.PipelineRenderingCreateInfo = {};
    info.PipelineInfoMain.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
    if (!ImGui_ImplVulkan_Init(&info)) {
        fprintf(stderr, "[overlay] ImGui Vulkan backend failed\n");
        return 0;
    }
    ready = true;
    return 1;
}

/* The UI's textures (T1 R4e-4). ImGui's own list (the font atlas, the glyph and button textures the UI registers) belongs to the game
 * thread: the context writes its pixels and statuses while it builds the UI. The backend's textures are the renderer's: at the snapshot
 * the game thread turns every pending create, update and destroy into an operation that carries its pixels, and answers the context as the
 * backend would (the status becomes OK, the texture id the stable handle below), and the draw commands name their texture by that handle
 * instead of pointing at the context's object. The renderer applies the operations in order before it draws, on texture objects of its
 * own (the shadows), which the backend creates, uploads and destroys by its own protocol; each draw command's handle becomes the
 * shadow's descriptor set as it is drawn. */
struct TextureOp {
    enum Kind { Create, Update, Destroy } kind;
    int uid, width, height, bytes_per_pixel;
    ImTextureFormat format;
    ImTextureRect rect; /* an update's rows (a create carries the whole texture) */
    std::vector<unsigned char> pixels;
};
static std::vector<TextureOp> texture_ops; /* made at snapshots, applied when an overlay is drawn */
static std::unordered_map<int, ImTextureData*> shadows;
static ImVector<ImTextureData*> shadow_list;
/* The texture a draw command named, by handle, in each snapshot list (parallel to its CmdBuffer). */
static std::vector<std::vector<int>> command_textures;

/* The handle each context texture goes by. ImTextureData::UniqueID is the font atlas's own count ("unique per atlas"): every texture
 * the application registers (the library's thumbnails, the prompt glyphs, the UI text) has 0 there, so keying by it made them
 * one texture, the last created. A handle is made at the create and kept to the destroy. */
static std::unordered_map<const ImTextureData*, int> texture_handles;
static int texture_handle_next = 1;
static int texture_handle(const ImTextureData* tex)
{
    auto found = texture_handles.find(tex);
    return found != texture_handles.end() ? found->second : 0;
}

static void texture_ops_collect(ImDrawData* data)
{
    if (!data->Textures)
        return;
    for (ImTextureData* tex : *data->Textures) {
        if (tex->Status == ImTextureStatus_OK || tex->Status == ImTextureStatus_Destroyed)
            continue;
        TextureOp op;
        op.uid = tex->Status == ImTextureStatus_WantCreate ? (texture_handles[tex] = texture_handle_next++) : texture_handle(tex);
        if (!op.uid)
            continue; /* (an update or destroy of a texture never created here) */
        op.width = tex->Width, op.height = tex->Height, op.format = tex->Format;
        op.bytes_per_pixel = tex->BytesPerPixel, op.rect = tex->UpdateRect;
        if (tex->Status == ImTextureStatus_WantCreate) {
            op.kind = TextureOp::Create;
            op.pixels.assign((const unsigned char*)tex->Pixels, (const unsigned char*)tex->Pixels + tex->GetSizeInBytes());
            tex->SetTexID((ImTextureID)(uintptr_t)op.uid);
            tex->SetStatus(ImTextureStatus_OK);
        } else if (tex->Status == ImTextureStatus_WantUpdates) {
            op.kind = TextureOp::Update;
            for (int y = 0; y < op.rect.h; y++) {
                const unsigned char* row = (const unsigned char*)tex->GetPixelsAt(op.rect.x, op.rect.y + y);
                op.pixels.insert(op.pixels.end(), row, row + (size_t)op.rect.w * op.bytes_per_pixel);
            }
            tex->SetStatus(ImTextureStatus_OK);
        } else { /* WantDestroy */
            op.kind = TextureOp::Destroy;
            tex->SetTexID(ImTextureID_Invalid);
            tex->SetStatus(ImTextureStatus_Destroyed);
            texture_handles.erase(tex);
        }
        texture_ops.push_back(std::move(op));
    }
}

/* The renderer's, before the draw: the operations queued since the last one, on the shadows. */
static void texture_ops_apply(void)
{
    for (TextureOp& op : texture_ops) {
        if (op.kind == TextureOp::Create) {
            ImTextureData* shadow = IM_NEW(ImTextureData)();
            shadow->Create(op.format, op.width, op.height);
            memcpy(shadow->Pixels, op.pixels.data(), op.pixels.size());
            shadow->SetStatus(ImTextureStatus_WantCreate);
            shadows[op.uid] = shadow;
            shadow_list.push_back(shadow);
            continue;
        }
        auto found = shadows.find(op.uid);
        if (found == shadows.end())
            continue;
        ImTextureData* shadow = found->second;
        if (op.kind == TextureOp::Update) {
            for (int y = 0; y < op.rect.h; y++)
                memcpy(shadow->GetPixelsAt(op.rect.x, op.rect.y + y), op.pixels.data() + (size_t)y * op.rect.w * op.bytes_per_pixel,
                    (size_t)op.rect.w * op.bytes_per_pixel);
            shadow->UpdateRect = op.rect;
            if (shadow->Status != ImTextureStatus_WantCreate) /* (a create not yet uploaded takes the pixels whole) */
                shadow->SetStatus(ImTextureStatus_WantUpdates);
        } else {
            shadow->SetStatus(ImTextureStatus_WantDestroy); /* (the backend destroys it once no frame in flight can use it) */
            shadow->UnusedFrames = 0;
        }
    }
    texture_ops.clear();
    for (ImTextureData* shadow : shadow_list) {
        if (shadow->Status == ImTextureStatus_WantDestroy)
            ++shadow->UnusedFrames;
        ImGui_ImplVulkan_UpdateTexture(shadow); /* (what RenderDrawData does for its list, now: the descriptor sets are needed below) */
    }
}
static void texture_shadows_reap(void)
{
    for (int i = shadow_list.Size - 1; i >= 0; i--) {
        ImTextureData* shadow = shadow_list[i];
        if (shadow->Status != ImTextureStatus_Destroyed)
            continue;
        for (auto it = shadows.begin(); it != shadows.end(); ++it)
            if (it->second == shadow) {
                shadows.erase(it);
                break;
            }
        shadow_list.erase(shadow_list.Data + i);
        IM_DELETE(shadow);
    }
}
static void texture_shadows_destroy(void)
{
    for (ImTextureData* shadow : shadow_list) {
        shadow->SetStatus(ImTextureStatus_WantDestroy);
        shadow->UnusedFrames = 1 << 20;
        ImGui_ImplVulkan_UpdateTexture(shadow);
        IM_DELETE(shadow);
    }
    shadow_list.clear();
    shadows.clear();
    texture_ops.clear();
}

static void phases_clear(void);
static void snapshot_free(void);
/* Before an engine reload (dev_overlay.cpp): the backend's own objects, while the device lives. */
extern "C" void pc_vk_overlay_shutdown(void)
{
    if (ready)
        vkDeviceWaitIdle(vk.device);
    phases_clear(); /* (the lists cloned for the images between two builds, and the last snapshot's) */
    snapshot_free();
    if (!ready)
        return;
    texture_shadows_destroy();
    ImGui_ImplVulkan_Shutdown();
    ready = false;
}

extern "C" void pc_vk_overlay_new_frame(void)
{
    if (ready)
        ImGui_ImplVulkan_NewFrame();
}

/* The UI built for this present (T1 R4c): the game thread builds it (pc_overlay_build, from the present's header fill: the panels read
 * and edit live game state) and hands the renderer a copy of the draw data (ImDrawList::CloneOutput; the texture update list stays
 * the context's), so the presenter reads nothing of the UI's own state. */
namespace {
struct FadeTarget {
    bool active = false;
    float level = 0, duration = 0, initial = 0;
};
struct FadeRange {
    uidraw::PresentFade id;
    const ImDrawList* source;
    int first, end;
    bool inverse;
};
struct FadeRun {
    uidraw::PresentFade id;
    ImDrawList* list;
    int first;
    bool inverse;
    std::vector<unsigned> colors;
};

/* What a snapshot's images move themselves (the fades' alphas, a list's scroll), on that snapshot's clones. */
struct Motion {
    std::array<FadeTarget, uidraw::PresentFadeCount> fades;
    std::vector<FadeRun> ranges;
    uidraw::ScrollSnapshot scroll{};
    ImDrawList* scroll_list = nullptr;
    std::vector<float> scroll_y;
};

std::array<FadeTarget, uidraw::PresentFadeCount> ui_pending_fades;
std::vector<FadeRange> ui_pending_ranges;
std::array<float, uidraw::PresentFadeCount> ui_fade_opacity;
std::array<bool, uidraw::PresentFadeCount> ui_fade_active;
uidraw::ScrollSnapshot ui_pending_scroll{};
float ui_scroll_position;
bool ui_scroll_active;
Motion full_motion; /* the full build's */

/* The modern menus at the display's rate (dev_overlay.cpp pc_overlay_build): after the full build the game thread
 * draws the menus again (pc_ui_draw_phase) k / phase_count of a game field on, k = 1 .. phase_count - 1, visual only; each of those
 * pictures takes the place of the menus' list (snapshot list phase_slot) for the images nearest its time. */
struct Phase {
    ImDrawList* list = nullptr;
    std::vector<int> textures;
    Motion motion;
};
std::vector<Phase> phases; /* phases[k - 1]: k / phase_count of the field */
int phase_count = 1, phase_slot = -1, phase_used = 0;
ImVector<ImTextureData*>* phase_textures; /* the context's texture list (a phase's draw can add glyphs to the atlas) */
}

/* The pending fades and scroll become m's (bound to clones by motion_bind). */
static void motion_take(Motion& m)
{
    m.scroll = ui_pending_scroll;
    ui_pending_scroll = {};
    m.scroll_list = nullptr;
    m.scroll_y.clear();
    m.fades = ui_pending_fades;
    ui_pending_fades = {};
    m.ranges.clear();
}
/* The scroll and fade vertices recorded on `list`, on its clone. */
static void motion_bind(Motion& m, const std::vector<FadeRange>& ranges, const ImDrawList* list, ImDrawList* clone)
{
    if (m.scroll.list == list) {
        m.scroll_list = clone;
        m.scroll_y.reserve(m.scroll.end - m.scroll.first);
        for (int i = m.scroll.first; i < m.scroll.end; i++)
            m.scroll_y.push_back(clone->VtxBuffer[i].pos.y);
    }
    for (const FadeRange& range : ranges) {
        if (range.source != list)
            continue;
        auto& run = m.ranges.emplace_back(FadeRun{range.id, clone, range.first, range.inverse, {}});
        run.colors.reserve(range.end - range.first);
        for (int i = range.first; i < range.end; ++i)
            run.colors.push_back(clone->VtxBuffer[i].col);
    }
}

void uidraw::vk_fade_target(PresentFade id, float level, float duration, float initial)
{
    ui_pending_fades[id] = { true, level, duration, initial };
}

void uidraw::vk_fade_vertices(PresentFade id, const ImDrawList* list, int first, int end, bool inverse)
{
    if (first < end)
        ui_pending_ranges.push_back({id, list, first, end, inverse});
}

void uidraw::vk_scroll_vertices(const ScrollSnapshot& scroll)
{
    ui_pending_scroll = scroll;
}

extern "C" double pc_window_ui_present_delta(void) __attribute__((weak));

/* The fades' levels move on by the image's time toward `motion`'s targets; then its ranges are painted. */
static void ui_apply_motion(const Motion& motion)
{
    using Clock = std::chrono::steady_clock;
    static auto last = Clock::now();
    auto now = Clock::now();
    double simulated = pc_window_ui_present_delta ? pc_window_ui_present_delta() : 0;
    float dt = simulated > 0 ? (float)simulated : std::chrono::duration<float>(now - last).count();
    last = now;
    for (int i = 0; i < uidraw::PresentFadeCount; ++i) {
        const FadeTarget& target = motion.fades[i];
        if (target.active) {
            float& alpha = ui_fade_opacity[i];
            if (!ui_fade_active[i])
                alpha = target.initial;
            float step = target.duration > 0 ? dt / target.duration : 1.0f;
            alpha += std::clamp(target.level - alpha, -step, step);
        }
        ui_fade_active[i] = target.active;
    }
    for (const FadeRun& range : motion.ranges) {
        float alpha = ui_fade_opacity[range.id];
        if (range.inverse)
            alpha = 1.0f - alpha;
        for (int i = 0; i < (int)range.colors.size(); ++i) {
            unsigned c = range.colors[i];
            unsigned a = (unsigned)(((c & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT) * alpha + 0.5f);
            range.list->VtxBuffer[range.first + i].col = (c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        }
    }
    if (motion.scroll_list) {
        const uidraw::ScrollSnapshot& scroll = motion.scroll;
        if (!ui_scroll_active || scroll.snap || scroll.duration <= 0) {
            ui_scroll_position = scroll.target_line;
        } else {
            float blend = 1.0f - std::exp(-3 * dt / scroll.duration);
            ui_scroll_position += (scroll.target_line - ui_scroll_position) * blend;
            if (std::fabs(scroll.target_line - ui_scroll_position) < 0.002f)
                ui_scroll_position = scroll.target_line;
        }
        float shift = (scroll.drawn_line - ui_scroll_position) * scroll.line_height;
        for (int i = 0; i < (int)motion.scroll_y.size(); i++)
            motion.scroll_list->VtxBuffer[scroll.first + i].pos.y = motion.scroll_y[i] + shift;
    }
    ui_scroll_active = motion.scroll_list != nullptr;
}

/* A list's clone for the renderer: its commands name their texture by handle (`textures`, parallel to the clone's CmdBuffer). */
static ImDrawList* clone_for_renderer(const ImDrawList* list, std::vector<int>& textures)
{
    ImDrawList* clone = list->CloneOutput(); /* (not AddDrawList: it checks the writer's pointers, a clone has none) */
    textures.clear();
    for (ImDrawCmd& cmd : clone->CmdBuffer) {
        int uid = cmd.TexRef._TexData ? texture_handle(cmd.TexRef._TexData) : 0;
        textures.push_back(uid);
        cmd.TexRef._TexData = nullptr; /* (the draw reads the renderer's texture, never the context's object) */
        cmd.TexRef._TexID = ImTextureID_Invalid;
    }
    return clone;
}

static void phases_clear(void)
{
    for (Phase& phase : phases)
        if (phase.list)
            IM_DELETE(phase.list), phase.list = nullptr;
    phase_count = 1, phase_slot = -1, phase_used = 0;
}

static ImDrawData snapshot;
static void* snapshot_viewport_binding;
static bool snapshot_ready;
static std::vector<const ImDrawList*> snapshot_sources; /* the context's list each snapshot list is a clone of */
static void snapshot_free(void)
{
    for (ImDrawList* list : snapshot.CmdLists)
        IM_DELETE(list);
    snapshot.Clear();
    snapshot_ready = false;
    snapshot_sources.clear();
}
extern "C" void pc_vk_overlay_snapshot(void)
{
    snapshot_free();
    phases_clear();
    motion_take(full_motion);
    auto ranges = std::move(ui_pending_ranges);
    ui_pending_ranges.clear();
    if (!ready || !ImGui::GetCurrentContext())
        return;
    ImDrawData* data = ImGui::GetDrawData();
    if (!data || !data->Valid)
        return;
    snapshot.Valid = true;
    snapshot.FrameCount = data->FrameCount;
    snapshot.TotalIdxCount = data->TotalIdxCount, snapshot.TotalVtxCount = data->TotalVtxCount;
    snapshot.DisplayPos = data->DisplayPos, snapshot.DisplaySize = data->DisplaySize, snapshot.FramebufferScale = data->FramebufferScale;
    /* The backend needs only its renderer-owned viewport data during the draw. */
    snapshot_viewport_binding = data->OwnerViewport->RendererUserData;
    texture_ops_collect(data);
    phase_textures = data->Textures;
    snapshot.Textures = &shadow_list; /* (the renderer's textures, not the context's) */
    command_textures.clear();
    for (const ImDrawList* list : data->CmdLists) {
        command_textures.emplace_back();
        ImDrawList* clone = clone_for_renderer(list, command_textures.back());
        snapshot.CmdLists.push_back(clone);
        snapshot_sources.push_back(list);
        motion_bind(full_motion, ranges, list, clone);
    }
    snapshot_ready = true;
}

/* After the full snapshot: `count` pictures a field, the menus' list `menus` among the snapshot's (none: only the
 * full build's picture). */
extern "C" void pc_vk_overlay_phases_begin(const void* menus, int count)
{
    phases_clear();
    if (!snapshot_ready || !menus || count < 2)
        return;
    for (int i = 0; i < (int)snapshot_sources.size(); i++)
        if (snapshot_sources[i] == menus)
            phase_slot = i;
    if (phase_slot < 0)
        return; /* (nothing drawn: the list was empty) */
    phase_count = count;
    if ((int)phases.size() < count - 1)
        phases.resize(count - 1);
}

/* The menus' list just drawn again for picture k (1 .. count - 1). */
extern "C" void pc_vk_overlay_snapshot_phase(const void* menus, int k)
{
    auto ranges = std::move(ui_pending_ranges);
    ui_pending_ranges.clear();
    if (phase_slot < 0 || k < 1 || k >= phase_count || k != phase_used + 1) {
        ui_pending_scroll = {}, ui_pending_fades = {};
        return;
    }
    if (phase_textures)
        for (ImTextureData* tex : *phase_textures)
            if (tex->Status != ImTextureStatus_OK && tex->Status != ImTextureStatus_Destroyed) {
                ImDrawData textures;
                textures.Textures = phase_textures;
                texture_ops_collect(&textures); /* (glyphs the draw baked: queued with the full build's) */
                break;
            }
    Phase& phase = phases[k - 1];
    const ImDrawList* list = (const ImDrawList*)menus;
    phase.list = clone_for_renderer(list, phase.textures);
    motion_take(phase.motion);
    motion_bind(phase.motion, ranges, list, phase.list);
    phase_used = k;
}

extern "C" float pc_frame_phase(void) __attribute__((weak)); /* present_header.c: the phase of the image being drawn */
extern "C" float pc_window_ui_pinned_phase(void) __attribute__((weak)); /* boot_window.c: pinned, the image's own phase (-1 not) */

/* The UI built for this present (pc_vk_overlay_snapshot), inside a rendering scope on the window image. */
extern "C" void pc_vk_overlay_render(VkCommandBuffer cmd)
{
    if (!ready || !snapshot_ready)
        return;
    ImDrawData* data = &snapshot;
    /* The menus' picture nearest this image's time (k / phase_count of the field: the full build's is 0). */
    auto nearest = [](float at) -> Phase* {
        int k = (int)std::lround(at * (float)phase_count);
        k = k < 0 ? 0 : k > phase_used ? phase_used : k;
        return k > 0 && phases[k - 1].list ? &phases[k - 1] : nullptr;
    };
    Phase* phase = nullptr;
    if (phase_used > 0 && phase_slot >= 0 && phase_slot < data->CmdLists.Size) {
        /* (pinned to a game frame's tick, the game's picture is at phase 0; the menus keep the image's own phase, their step the only clock
         * where no game frame is due: inside a frame's interval the presenter holds the tick's whole picture, vk_present.c) */
        const float pinned = pc_window_ui_pinned_phase ? pc_window_ui_pinned_phase() : -1.0f;
        phase = nearest(pinned >= 0 ? pinned : pc_frame_phase ? pc_frame_phase() : 0.0f);
    }
    if (phase) {
        ImDrawList* full = data->CmdLists[phase_slot];
        data->TotalVtxCount += phase->list->VtxBuffer.Size - full->VtxBuffer.Size;
        data->TotalIdxCount += phase->list->IdxBuffer.Size - full->IdxBuffer.Size;
        std::swap(data->CmdLists[phase_slot], phase->list);
        std::swap(command_textures[phase_slot], phase->textures);
    }
    ui_apply_motion(phase ? phase->motion : full_motion);
    texture_ops_apply();
    for (int l = 0; l < data->CmdLists.Size; l++)
        for (int c = 0; c < data->CmdLists[l]->CmdBuffer.Size; c++) {
            int uid = command_textures[l][c];
            auto found = uid ? shadows.find(uid) : shadows.end();
            data->CmdLists[l]->CmdBuffer[c].TexRef._TexID = found != shadows.end() ? found->second->TexID : ImTextureID_Invalid;
        }
    VkViewport viewport = { 0, 0, data->DisplaySize.x, data->DisplaySize.y, 0, 1 };
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    ImGuiViewport viewport_binding;
    viewport_binding.RendererUserData = snapshot_viewport_binding;
    data->OwnerViewport = &viewport_binding;
    ImGui_ImplVulkan_RenderDrawData(data, cmd);
    data->OwnerViewport = nullptr;
    viewport_binding.RendererUserData = nullptr;
    if (phase) {
        std::swap(data->CmdLists[phase_slot], phase->list);
        std::swap(command_textures[phase_slot], phase->textures);
        ImDrawList* full = data->CmdLists[phase_slot];
        data->TotalVtxCount -= phase->list->VtxBuffer.Size - full->VtxBuffer.Size;
        data->TotalIdxCount -= phase->list->IdxBuffer.Size - full->IdxBuffer.Size;
    }
    texture_shadows_reap();
}
