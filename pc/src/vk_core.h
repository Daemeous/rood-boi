/* Vulkan backend core (ROOD_RENDERER=vulkan; pc/docs/Vulkan_Renderer.md).
 *
 * The device, the frame's command buffer, per-frame upload arenas, images,
 * pipelines and readbacks. Vulkan is loaded at run time through SDL (no link
 * against libvulkan), so every entry point is a function pointer here, named
 * as the API names it. Everything runs on the game thread.
 *
 * Recording model: one command buffer is open between presents; the
 * hardware rasterizer (vk_hw.c), the native lists (vk_render.inc) and the
 * presenter (vk_present.c) record into it in the order the GL path issues
 * its calls. A rendering scope (dynamic rendering) stays open across draws
 * to the same attachments and closes when something else (a copy, an
 * upload, other attachments) comes; scopes and transfers are separated by
 * full memory barriers, so the order of the GL path is the order here. */
#ifndef ROOD_VK_CORE_H
#define ROOD_VK_CORE_H
#define VK_NO_PROTOTYPES
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif
#include "vk_shader_lookup.h" /* VK_SHADER: overrides by name */

#define VK_GLOBAL_FUNCTIONS(X)                                                                                         \
    X(vkCreateInstance)                                                                                                \
    X(vkEnumerateInstanceExtensionProperties)                                                                          \
    X(vkEnumerateInstanceLayerProperties)                                                                              \
    X(vkEnumerateInstanceVersion)
#define VK_INSTANCE_FUNCTIONS(X)                                                                                       \
    X(vkDestroyInstance)                                                                                               \
    X(vkEnumeratePhysicalDevices)                                                                                      \
    X(vkGetPhysicalDeviceProperties)                                                                                   \
    X(vkGetPhysicalDeviceProperties2)                                                                                  \
    X(vkGetPhysicalDeviceFeatures2)                                                                                    \
    X(vkGetPhysicalDeviceQueueFamilyProperties)                                                                        \
    X(vkGetPhysicalDeviceMemoryProperties)                                                                             \
    X(vkGetPhysicalDeviceMemoryProperties2)                                                                            \
    X(vkGetPhysicalDeviceFormatProperties)                                                                             \
    X(vkEnumerateDeviceExtensionProperties)                                                                            \
    X(vkCreateDevice)                                                                                                  \
    X(vkGetDeviceProcAddr)                                                                                             \
    X(vkDestroySurfaceKHR)                                                                                             \
    X(vkGetPhysicalDeviceSurfaceSupportKHR)                                                                            \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                                                                       \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR)                                                                            \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR)
#define VK_DEVICE_FUNCTIONS(X)                                                                                         \
    X(vkDestroyDevice)                                                                                                 \
    X(vkGetDeviceQueue)                                                                                                \
    X(vkDeviceWaitIdle)                                                                                                \
    X(vkQueueSubmit)                                                                                                   \
    X(vkQueueWaitIdle)                                                                                                 \
    X(vkCreateCommandPool)                                                                                             \
    X(vkDestroyCommandPool)                                                                                            \
    X(vkResetCommandPool)                                                                                              \
    X(vkAllocateCommandBuffers)                                                                                        \
    X(vkBeginCommandBuffer)                                                                                            \
    X(vkEndCommandBuffer)                                                                                              \
    X(vkCreateFence)                                                                                                   \
    X(vkDestroyFence)                                                                                                  \
    X(vkWaitForFences)                                                                                                 \
    X(vkResetFences)                                                                                                   \
    X(vkCreateSemaphore)                                                                                               \
    X(vkDestroySemaphore)                                                                                              \
    X(vkCreateBuffer)                                                                                                  \
    X(vkDestroyBuffer)                                                                                                 \
    X(vkGetBufferMemoryRequirements)                                                                                   \
    X(vkBindBufferMemory)                                                                                              \
    X(vkAllocateMemory)                                                                                                \
    X(vkFreeMemory)                                                                                                    \
    X(vkMapMemory)                                                                                                     \
    X(vkUnmapMemory)                                                                                                   \
    X(vkCreateImage)                                                                                                   \
    X(vkDestroyImage)                                                                                                  \
    X(vkGetImageMemoryRequirements)                                                                                    \
    X(vkBindImageMemory)                                                                                               \
    X(vkCreateImageView)                                                                                               \
    X(vkDestroyImageView)                                                                                              \
    X(vkCreateSampler)                                                                                                 \
    X(vkDestroySampler)                                                                                                \
    X(vkCreateShaderModule)                                                                                            \
    X(vkDestroyShaderModule)                                                                                           \
    X(vkCreatePipelineLayout)                                                                                          \
    X(vkDestroyPipelineLayout)                                                                                         \
    X(vkCreatePipelineCache)                                                                                           \
    X(vkDestroyPipelineCache)                                                                                          \
    X(vkGetPipelineCacheData)                                                                                          \
    X(vkCreateGraphicsPipelines)                                                                                       \
    X(vkCreateComputePipelines)                                                                                        \
    X(vkDestroyPipeline)                                                                                               \
    X(vkCreateDescriptorSetLayout)                                                                                     \
    X(vkDestroyDescriptorSetLayout)                                                                                    \
    X(vkCreateDescriptorPool)                                                                                          \
    X(vkDestroyDescriptorPool)                                                                                         \
    X(vkAllocateDescriptorSets)                                                                                        \
    X(vkResetDescriptorPool)                                                                                           \
    X(vkUpdateDescriptorSets)                                                                                          \
    X(vkCreateQueryPool)                                                                                               \
    X(vkDestroyQueryPool)                                                                                              \
    X(vkGetQueryPoolResults)                                                                                           \
    X(vkCmdBeginRendering)                                                                                             \
    X(vkCmdEndRendering)                                                                                               \
    X(vkCmdPipelineBarrier2)                                                                                           \
    X(vkCmdBindPipeline)                                                                                               \
    X(vkCmdBindVertexBuffers)                                                                                          \
    X(vkCmdBindIndexBuffer)                                                                                            \
    X(vkCmdBindDescriptorSets)                                                                                         \
    X(vkCmdDraw)                                                                                                       \
    X(vkCmdDrawIndexed)                                                                                                \
    X(vkCmdDispatch)                                                                                                   \
    X(vkCmdSetViewport)                                                                                                \
    X(vkCmdSetScissor)                                                                                                 \
    X(vkCmdSetDepthTestEnable)                                                                                         \
    X(vkCmdSetDepthWriteEnable)                                                                                        \
    X(vkCmdSetDepthCompareOp)                                                                                          \
    X(vkCmdPushConstants)                                                                                              \
    X(vkCmdClearAttachments)                                                                                           \
    X(vkCmdClearColorImage)                                                                                            \
    X(vkCmdClearDepthStencilImage)                                                                                     \
    X(vkCmdCopyImage)                                                                                                  \
    X(vkCmdBlitImage)                                                                                                  \
    X(vkCmdCopyBuffer)                                                                                                 \
    X(vkCmdCopyBufferToImage)                                                                                          \
    X(vkCmdCopyImageToBuffer)                                                                                          \
    X(vkCmdFillBuffer)                                                                                                 \
    X(vkCmdUpdateBuffer)                                                                                               \
    X(vkCmdResetQueryPool)                                                                                             \
    X(vkCmdWriteTimestamp)
/* Loaded when the device has them (NULL otherwise). */
#define VK_OPTIONAL_DEVICE_FUNCTIONS(X)                                                                                \
    X(vkCmdPushDescriptorSetKHR)                                                                                       \
    X(vkCreateSwapchainKHR)                                                                                            \
    X(vkDestroySwapchainKHR)                                                                                           \
    X(vkGetSwapchainImagesKHR)                                                                                         \
    X(vkAcquireNextImageKHR)                                                                                           \
    X(vkQueuePresentKHR)                                                                                               \
    X(vkWaitForPresentKHR)                                                                                               \
    X(vkGetBufferDeviceAddress)                                                                                        \
    X(vkCreateAccelerationStructureKHR)                                                                                \
    X(vkDestroyAccelerationStructureKHR)                                                                               \
    X(vkGetAccelerationStructureBuildSizesKHR)                                                                         \
    X(vkCmdBuildAccelerationStructuresKHR)                                                                             \
    X(vkGetAccelerationStructureDeviceAddressKHR)

#define VK_DECLARE(name) extern PFN_##name name;
VK_GLOBAL_FUNCTIONS(VK_DECLARE)
VK_INSTANCE_FUNCTIONS(VK_DECLARE)
VK_DEVICE_FUNCTIONS(VK_DECLARE)
VK_OPTIONAL_DEVICE_FUNCTIONS(VK_DECLARE)
#undef VK_DECLARE
extern PFN_vkGetInstanceProcAddr vk_get_instance_proc_addr;

/* ---- the device ---- */

#define VK_FRAMES 2 /* frames in flight */
typedef struct {
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkDevice device;
    VkQueue queue;
    int present_wait; /* VK_KHR_present_id and VK_KHR_present_wait enabled: when a present was seen */
    uint32_t queue_family;
    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceMemoryProperties memory;
    uint32_t api_version;
    int ray_query; /* VK_KHR_ray_query + acceleration structures enabled */
    VkFormat depth_format; /* X8_D24 when it can be sampled and attached, else D32_SFLOAT */
    VkSampler nearest, linear; /* clamp to edge */
    VkSampler mipmapped;       /* trilinear, clamp to edge (a picture shown smaller than it is) */
    int frame; /* slot of the frame being recorded (0..VK_FRAMES-1) */
    uint64_t serial; /* frames submitted so far */
    float timestamp_period;
    VkDeviceSize scratch_alignment; /* acceleration structure build scratch */
    int sample_rate_shading;
    int fragment_stores, storage_ms; /* fragmentStoresAndAtomics, shaderStorageImageMultisample (vk_hw.c's linear session) */
    VkSampleCountFlags msaa_counts; /* multisampled colour + depth, drawn and sampled */
    int sample_locations; /* VK_EXT_sample_locations enabled */
    VkSampleCountFlags sample_location_counts; /* counts that take custom (pixel-centre) locations */
    VkPipelineCache pipeline_cache; /* persisted between runs (vk_core.c); VK_NULL_HANDLE without one */
    /* The device was lost (VK_ERROR_DEVICE_LOST, or a frame that never
     * finished): frames are still recorded but no longer submitted or
     * presented, so the game goes on (and can be saved or quit) without
     * aborting. Restarting the game renders again. */
    int lost;
} vk_context;
extern vk_context vk;
extern int pc_vk_active;

/* Instance and device (no surface yet); 0 on failure (the caller falls back
 * to OpenGL). */
int vk_core_init(const char* const* instance_extensions, uint32_t extension_count);
/* Destroy the device, every object made through vk_core's entry points,
 * `surface` and the instance (an engine reload; the window stays). */
void vk_core_teardown(VkSurfaceKHR surface);
/* Notes a pipeline created with vk.pipeline_cache outside vk_core.c (NRD,
 * the overlay) taking `ns` nanoseconds, so the cache is saved once creation
 * settles. */
void vk_pipeline_cache_note(uint64_t ns, const char* first, const char* second, int blend, int samples); /* first, second: shader names when known */
/* Note that the device was lost (vk.lost; logged once, `where` says which call saw it). */
void vk_device_lost(const char* where);
/* Report a failed call and return the condition. */
int vk_check(VkResult result, const char* what);

/* ---- memory ---- */

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceSize size;
    void* mapped; /* host-visible buffers stay mapped */
    VkDeviceAddress address; /* with VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT */
} vk_buffer;
/* host: host-visible (and coherent), device-local when such memory exists. */
/* host: 0 device-local, 1 CPU-written (upload), 2 CPU-read (readback). */
int vk_buffer_create(vk_buffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int host);
void vk_buffer_destroy(vk_buffer* b);
/* Destroy after the frames that may still use it have finished. */
void vk_buffer_destroy_later(vk_buffer* b);

typedef struct {
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkFormat format;
    VkImageAspectFlags aspect;
    int width, height;
    VkDeviceSize bytes; /* its memory (vk_image_bytes) */
} vk_image;
/* The memory the images hold now, and the most they held since the last `reset` (RPC graphics image_bytes): this program's own, where
 * the card's total is everybody's. An image to be destroyed later is held until it is. */
void vk_image_bytes(uint64_t* held, uint64_t* most, int reset);
int vk_image_create(vk_image* image, int width, int height, VkFormat format, VkImageUsageFlags usage);
/* The same with `samples` per pixel (2, 4, 8: multisampled). */
int vk_image_create_ms(vk_image* image, int width, int height, VkFormat format, VkImageUsageFlags usage, int samples);
/* A 2D array of `layers` images with `mips` levels (sampled and a blit's source and target; GENERAL like the rest), not cleared. */
int vk_image_create_array(vk_image* image, int width, int height, int layers, int mips, VkFormat format);
/* A 3D image (sampled; GENERAL like the rest), not cleared. */
int vk_image_create_3d(vk_image* image, int width, int height, int depth, VkFormat format, VkImageUsageFlags usage);
void vk_image_destroy(vk_image* image);
void vk_image_destroy_later(vk_image* image);

/* ---- per-frame upload arena ----
 * Host-visible memory for data the frame's commands read: vertices,
 * uniforms, palettes, staging for texture uploads. Reused when the frame
 * slot comes round again (its fence has signalled). */
typedef struct {
    VkBuffer buffer;
    VkDeviceSize offset;
    void* data;
    VkDeviceAddress address; /* with ray tracing (buffer device addresses) */
} vk_slice;
vk_slice vk_arena(VkDeviceSize size, VkDeviceSize alignment);

/* ---- command recording ---- */

VkCommandBuffer vk_cmd(void);
/* A full memory barrier (all commands, all writes before -> all access after). */
void vk_barrier(void);
/* Rendering scopes: color attachments (views, count) and an optional depth
 * attachment, over a render area. A scope with the same attachments stays
 * open; otherwise the open one ends, a barrier follows and a new one begins. */
typedef struct {
    VkImageView colors[6]; /* (a view may be VK_NULL_HANDLE: that attachment's writes are dropped) */
    int color_count;
    VkImageView depth;
    int width, height;
} vk_attachments;
void vk_begin_rendering(const vk_attachments* attachments);
/* Called as an open scope is about to end (next NULL) or give way to another scope (next: its attachments), once at a
 * time, before it does: it may record scopes of its own, and leave one open (vk_hw.c's linear session writes its light
 * back to the target there). */
void vk_set_rendering_hook(void (*hook)(const vk_attachments* next));
/* Called as each scope begins, with its attachments (vk_hw.c: a held linear session's target drawn in by another scope). */
void vk_set_begin_hook(void (*hook)(const vk_attachments* attachments));
int vk_checks_on(void); /* ROOD_VK_VALIDATE=1 / ROOD_VK_CHECKS=1: attachments are checked at every pass */
void vk_check_bind(VkPipelineBindPoint point, VkPipeline pipeline, void* caller); /* a pipeline's samples against the open pass's */
void vk_end_rendering(void); /* ends an open scope (and barriers) */
/* ROOD_PERF: a named GPU section starts here and lasts until the next
 * section or the end of the frame (`name` must stay valid: a literal). */
void vk_section(const char* name);
/* Submit what has been recorded and wait for it (readbacks). */
void vk_flush_wait(void);
/* End the frame: submit (waiting on `wait`, signalling `signal` when given)
 * and move to the next frame slot, waiting for its previous use. */
void vk_frame_submit(VkSemaphore wait, VkPipelineStageFlags wait_stage, VkSemaphore signal);
/* Called when a frame slot is reused (its commands finished): readbacks
 * queued with vk_on_frame_done run then. */
typedef void (*vk_frame_callback)(void* context);
void vk_on_frame_done(vk_frame_callback callback, void* context);

/* ---- pipelines ---- */

VkShaderModule vk_shader(const uint32_t* code, size_t bytes);
/* The renderer's own shaders by name (shader hot reload): `name`'s override
 * when one is set (vk_shader_lookup.h), else the embedded `code`.
 * VK_SHADER(scaled_frag) is the module of pc/shaders/vulkan/scaled.frag. */
VkShaderModule vk_shader_named(const char* name, const uint32_t* code, size_t bytes);
#define VK_SHADER(name) vk_shader_named(#name, vk_spv_##name, vk_spv_##name##_size)
/* Shader hot reload: every pipeline made (vk_pipeline, vk_compute_pipeline)
 * from a stage named in `names` is made again from the stages' current code
 * (vk_shader_lookup.h) and bound in its place from now on. Waits for the
 * device; call between frames. Returns how many were replaced, or -1 with
 * `error` set when one could not be made (then none is replaced). */
int vk_pipelines_rebuild(const char* const* names, int count, char* error, int size);
/* Pipelines with a recipe kept, how many of those are replaced now, and the
 * live pipelines and shader modules (counted while recipes are kept). */
void vk_pipelines_hot_counts(int* recipes, int* replaced, int* live_pipelines, int* live_modules);
int vk_is_recording(void); /* a frame's commands are being recorded (not between frames) */
/* A descriptor set layout of push descriptors: one type per binding (stage
 * flags ALL). */
VkDescriptorSetLayout vk_push_layout(const VkDescriptorType* types, int count);
typedef struct {
    VkShaderModule vertex, geometry, fragment;
    VkPipelineLayout layout;
    VkPrimitiveTopology topology;
    const VkVertexInputBindingDescription* binding; /* NULL: no vertex input */
    const VkVertexInputAttributeDescription* attributes;
    int attribute_count;
    int color_count;
    const VkFormat* color_formats;
    VkFormat depth_format; /* VK_FORMAT_UNDEFINED: none */
    /* Per colour attachment write masks (RGBA bits 1,2,4,8), and the blend
     * state shared by all attachments that write (-1: none, else the PS1
     * mode 0-3; 4: alpha "over" for the overlay-style passes). */
    unsigned write_masks[6];
    int blend;
    /* Multisampling: samples per pixel (0/1 single), and with centre set
     * every sample at the pixel centre (VK_EXT_sample_locations, when
     * vk.sample_location_counts has the count): rasterised as if
     * single-sampled, every sample written (2D in multisampled targets). */
    int samples, centre;
    /* The fragment shader runs for every sample, not every pixel (sampleRateShading; multisampled only). */
    int sample_shading;
    /* Depth test/write/compare are dynamic state. */
} vk_pipeline_desc;
VkPipeline vk_pipeline(const vk_pipeline_desc* desc);
/* A pipeline made ahead on a thread of its own: a big shader the driver of a weak GPU compiles for seconds (scaled.frag: 3.3 s
 * on a Ryzen 9000's built-in Radeon, on the first start). What the driver compiled goes into the pipeline cache and the pipeline
 * is thrown away; vk_pipeline with the same description then finds it there in milliseconds. The description is copied; its
 * shader modules must live until vk_pipeline_warm_wait (vk_core_teardown waits for any left). NULL: not started (no pipeline
 * cache, no thread): make the pipeline as before. */
typedef struct vk_pipeline_warm vk_pipeline_warm;
vk_pipeline_warm* vk_pipeline_warm_start(const vk_pipeline_desc* desc);
int vk_pipeline_warm_ready(vk_pipeline_warm* warm); /* the thread is done (never waits); NULL: 1 */
void vk_pipeline_warm_wait(vk_pipeline_warm* warm); /* waits for the thread and frees it; NULL: nothing */
VkPipeline vk_compute_pipeline(VkShaderModule module, VkPipelineLayout layout);

/* Push descriptor writes helpers. */
typedef struct {
    VkWriteDescriptorSet writes[32];
    VkDescriptorImageInfo images[32];
    VkDescriptorBufferInfo buffers[32];
    VkWriteDescriptorSetAccelerationStructureKHR structures[2];
    VkAccelerationStructureKHR structure_handles[2];
    int count, structure_count;
} vk_descriptors;
void vk_descriptors_image(vk_descriptors* d, int binding, VkImageView view, VkSampler sampler);
void vk_descriptors_storage_image(vk_descriptors* d, int binding, VkImageView view);
void vk_descriptors_buffer(vk_descriptors* d, int binding, VkDescriptorType type, VkBuffer buffer, VkDeviceSize offset,
    VkDeviceSize range);
void vk_descriptors_structure(vk_descriptors* d, int binding, VkAccelerationStructureKHR structure);
void vk_descriptors_push(vk_descriptors* d, VkPipelineBindPoint point, VkPipelineLayout layout);

/* ---- readback ---- */

/* Copy a rectangle of an image's aspect to host memory, synchronously. */
int vk_read_image(const vk_image* image, VkImageAspectFlags aspect, int x, int y, int w, int h, void* out,
    size_t texel_bytes);

#ifdef __cplusplus
}
#endif
#endif
