/* Save states: the whole game state at a vsync, written to a file and
 * resumed in a new process (ROOD_SNAPSHOT=path at launch; RPC snapshot).
 *
 * The game is native C, so its state is not one emulator struct:
 *  - guest memory: RAM (0x80000000), scratchpad, the I/O page;
 *  - the native statics of the game's own units (src/ and the pc/src units
 *    built like them, the SDK layer, the CPU rasterizer, GTE, CD
 *    drive, MDEC, XA): build_boot.py moves their .data/.bss into the sections
 *    rood_state_data / rood_state_bss; the overlays' statics are their
 *    rood_ovl_* sections (overlay_modules.c);
 *  - the texture memory (CHUNK_TEXMEM, state_cells.h): the game's 1024 x 512
 *    texel array is not one of the saved statics; a state holds it as 64 x 16
 *    cells (the texture provider's grid, empty cells absent) and a load hands
 *    it back to its owner (pc_texmem_state_restore), so the file does not
 *    depend on that array existing;
 *  - the software SPU (audio_spu.cpp: the sound driver reads envelopes back);
 *  - the interactive fog's fields (fog_sim.cpp: host state that follows the game);
 *  - the game's call stack: the game runs on a stack at a fixed address
 *    (boot_runtime.c) and hands control to the host once per vsync through
 *    pc_vsync_boundary (boot_sdk.c's pc_vblank_wait calls it instead of
 *    pc_tick). The boundary records the game's callee-saved registers and
 *    stack pointer. A snapshot from the field's RPC phase saves those
 *    registers, the game portion of the stack and its stack canary.
 *    A restore reinstates that cut and services the restored field before
 *    entering the game's saved return address.
 * Host state (window, renderer, lights, editor, settings, RPC, input) is not
 * saved: the new process starts its own, and caches derived from the game
 * (the hardware VRAM target, native room/actor data) rebuild from the
 * restored game state (pc_hw_resync and each subsystem's own change checks).
 * The memory card files are the launcher's (ROOD_CARD1/2): a snapshot is
 * valid with the card contents it was made with (pc/tests/snapshots.py keys
 * its cache on them). The original run's log is replayed into the new one.
 *
 * Across rebuilds (64 bits): the link pins the game's code, read-only data
 * and state at a fixed address after the engine (pc/tools/snapshot_layout.py),
 * so a snapshot holds no engine address and an engine-only rebuild still
 * resumes it. Its keys (snapshot_key.c) are the game's code before linking
 * and the state layout; a snapshot whose keys differ is refused, saying
 * which. A build without them (32 bits) resumes only snapshots of the same
 * binary (a hash of its code), as does Windows (64 bits: no pinned layout
 * there yet). Linux and Windows on x86; elsewhere the RPC reports it
 * unavailable.
 *
 * Windows (x64): the boundary also saves rdi, rsi and xmm6-xmm15 (callee-saved
 * there); the game stack is fixed at the same address as on Linux
 * (boot_runtime.c); the state sections are the grouped .data$rood.state.m
 * between the zero-length markers below (build_boot.py); MinGW builds no
 * stack protector, so there is no canary; the log is not carried over.
 *
 * pc_snapshot_load_now (the player's Load state, savestate_slots.c) resumes a
 * file in this process instead: the in-process rewind's way (state_rewind.c),
 * from the file's contents.
 *
 * ROOD_SNAPSHOT=path resumes, or exits with the reason (tests);
 * ROOD_RESUME=path (1: the auto-snapshot) resumes when the file is valid for
 * this build and otherwise boots normally (pc/run-game.sh --resume), running.
 * The auto-snapshot is ROOD_AUTOSNAP (default pc/build/resume/last.snap):
 * written on a clean quit when ROOD_AUTOSNAP is set, and by RPC snapshot
 * {action:"autosave"} and RPC restart (dev_rpc.c). */
#define _GNU_SOURCE
#include "psx_types.h"
#include "overlay_module.h"
#include "platform.h" /* pc_replace_file */
#include "snapshot_context.h"
#include "movie.h"
#include "state_cells.h"
#include "state_diff.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

extern unsigned pc_vsync_count(void);
extern void pc_tick(void); /* boot_runtime.c */
extern void pc_game_field_stack_check(void); /* boot_runtime.c */
extern void pc_field_begin(void);
extern void pc_field_rpc(void);
extern void pc_field_reload(void);
extern void pc_field_prepare(void);
extern void pc_field_charge_skip(void);
extern void pc_field_plugins(void);
extern void pc_field_fog(void);
extern void pc_field_media(void); /* boot_runtime.c */
extern void pc_field_present(void); /* boot_runtime.c */
extern void pc_window_poll_events(void); /* boot_window.c */
extern void pc_window_pace_field(void); /* boot_window.c */
extern void pc_window_sample_pad(void); /* boot_window.c */

#if !(defined(__i386__) || defined(__x86_64__)) || (defined(_WIN32) && !defined(__x86_64__))
void pc_vsync_boundary(void)
{
    pc_tick();
    pc_window_sample_pad();
}
int pc_state_ranges(pc_state_range* out, int max) { (void)out; (void)max; return 0; }
int pc_snapshot_available(void) { return 0; }
int pc_snapshot_point(const char* path, char* error, int size)
{
    (void)path;
    snprintf(error, (size_t)size, "save states need x86 (Linux or 64-bit Windows)");
    return -1;
}
int pc_snapshot_load_now(const char* path, char* error, int size)
{
    return pc_snapshot_point(path, error, size);
}
void pc_snapshot_resume_if_requested(void) { }
int pc_snapshot_hash(char* out, int size)
{
    snprintf(out, (size_t)size, "{}");
    return 0;
}
int pc_snapshot_ranges(char* out, int size, int dump, const char* path)
{
    snprintf(out, (size_t)size, "{}");
    return 0;
}
const char* pc_snapshot_autosave_path(void) { return NULL; }
int pc_snapshot_check(const char* path, char* why, int size)
{
    (void)path;
    snprintf(why, (size_t)size, "save states need x86 (Linux or 64-bit Windows)");
    return 0;
}
void pc_snapshot_restart(const char* path, int paused)
{
    (void)path;
    (void)paused;
}
#else

/* ---- register context (snapshot_context.h) ---- */
/* The game side of the current vsync's boundary: its callee-saved registers,
 * the stack pointer at the call (pointing at the return address) and that
 * return address (into pc_vblank_wait). The normal and restored fields both
 * yield at the end of the existing host work, before sampling input. */
snap_context pc_snap_boundary;
void pc_vsync_boundary(void);
/* Load the registers of `c` and jump to `fn` with the stack pointer at the
 * boundary's: fn runs as if the game had just called it there. */
__attribute__((noreturn)) void pc_snap_enter(const snap_context* c, void (*fn)(void));
#ifdef _WIN32
/* Windows x64 (Microsoft ABI): c in rcx, fn in rdx. The caller's register
 * home area (32 bytes above the return address) is the game's frame, saved
 * with its stack. */
__asm__(".text\n"
        ".globl pc_vsync_boundary\n"
        ".def pc_vsync_boundary; .scl 2; .type 32; .endef\n"
        "pc_vsync_boundary:\n"
        "    leaq pc_snap_boundary(%rip), %rax\n"
        "    movq %rbx, 0(%rax)\n"
        "    movq %rbp, 8(%rax)\n"
        "    movq %rdi, 16(%rax)\n"
        "    movq %rsi, 24(%rax)\n"
        "    movq %r12, 32(%rax)\n"
        "    movq %r13, 40(%rax)\n"
        "    movq %r14, 48(%rax)\n"
        "    movq %r15, 56(%rax)\n"
        "    movq %rsp, 64(%rax)\n"
        "    movq (%rsp), %rdx\n"
        "    movq %rdx, 72(%rax)\n"
        "    stmxcsr 80(%rax)\n"
        "    fnstcw 84(%rax)\n"
        "    movdqu %xmm6, 96(%rax)\n"
        "    movdqu %xmm7, 112(%rax)\n"
        "    movdqu %xmm8, 128(%rax)\n"
        "    movdqu %xmm9, 144(%rax)\n"
        "    movdqu %xmm10, 160(%rax)\n"
        "    movdqu %xmm11, 176(%rax)\n"
        "    movdqu %xmm12, 192(%rax)\n"
        "    movdqu %xmm13, 208(%rax)\n"
        "    movdqu %xmm14, 224(%rax)\n"
        "    movdqu %xmm15, 240(%rax)\n"
        "    jmp pc_game_field_yield_after_tick\n"
        ".globl pc_snap_enter\n"
        ".def pc_snap_enter; .scl 2; .type 32; .endef\n"
        "pc_snap_enter:\n"
        "    ldmxcsr 80(%rcx)\n"
        "    fldcw 84(%rcx)\n"
        "    movdqu 96(%rcx), %xmm6\n"
        "    movdqu 112(%rcx), %xmm7\n"
        "    movdqu 128(%rcx), %xmm8\n"
        "    movdqu 144(%rcx), %xmm9\n"
        "    movdqu 160(%rcx), %xmm10\n"
        "    movdqu 176(%rcx), %xmm11\n"
        "    movdqu 192(%rcx), %xmm12\n"
        "    movdqu 208(%rcx), %xmm13\n"
        "    movdqu 224(%rcx), %xmm14\n"
        "    movdqu 240(%rcx), %xmm15\n"
        "    movq 0(%rcx), %rbx\n"
        "    movq 8(%rcx), %rbp\n"
        "    movq 16(%rcx), %rdi\n"
        "    movq 24(%rcx), %rsi\n"
        "    movq 32(%rcx), %r12\n"
        "    movq 40(%rcx), %r13\n"
        "    movq 48(%rcx), %r14\n"
        "    movq 56(%rcx), %r15\n"
        "    movq 64(%rcx), %rsp\n"
        "    jmpq *%rdx\n");
_Static_assert(__builtin_offsetof(snap_context, mxcsr) == 80 && __builtin_offsetof(snap_context, xmm) == 96,
    "the boundary's offsets");
/* MinGW-w64 builds no stack protector (no canary to carry). */
static uintptr_t read_canary(void) { return 0; }
static void write_canary(uintptr_t v) { (void)v; }
#elif defined(__x86_64__)
__asm__(".text\n"
        ".globl pc_vsync_boundary\n"
        ".type pc_vsync_boundary, @function\n"
        "pc_vsync_boundary:\n"
        "    leaq pc_snap_boundary(%rip), %rax\n"
        "    movq %rbx, 0(%rax)\n"
        "    movq %rbp, 8(%rax)\n"
        "    movq %r12, 16(%rax)\n"
        "    movq %r13, 24(%rax)\n"
        "    movq %r14, 32(%rax)\n"
        "    movq %r15, 40(%rax)\n"
        "    movq %rsp, 48(%rax)\n"
        "    movq (%rsp), %rdx\n"
        "    movq %rdx, 56(%rax)\n"
        "    stmxcsr 64(%rax)\n"
        "    fnstcw 68(%rax)\n"
        "    jmp pc_game_field_yield_after_tick\n"
        ".size pc_vsync_boundary, .-pc_vsync_boundary\n"
        ".globl pc_snap_enter\n"
        ".type pc_snap_enter, @function\n"
        "pc_snap_enter:\n"
        "    ldmxcsr 64(%rdi)\n"
        "    fldcw 68(%rdi)\n"
        "    movq 0(%rdi), %rbx\n"
        "    movq 8(%rdi), %rbp\n"
        "    movq 16(%rdi), %r12\n"
        "    movq 24(%rdi), %r13\n"
        "    movq 32(%rdi), %r14\n"
        "    movq 40(%rdi), %r15\n"
        "    movq 48(%rdi), %rsp\n"
        "    jmpq *%rsi\n"
        ".size pc_snap_enter, .-pc_snap_enter\n");
static uintptr_t read_canary(void)
{
    uintptr_t v;
    __asm__ volatile("movq %%fs:0x28, %0" : "=r"(v));
    return v;
}
static void write_canary(uintptr_t v) { __asm__ volatile("movq %0, %%fs:0x28" : : "r"(v) : "memory"); }
#else
__asm__(".text\n"
        ".globl pc_vsync_boundary\n"
        ".type pc_vsync_boundary, @function\n"
        "pc_vsync_boundary:\n"
        "    movl %ebx, pc_snap_boundary+0\n"
        "    movl %esi, pc_snap_boundary+4\n"
        "    movl %edi, pc_snap_boundary+8\n"
        "    movl %ebp, pc_snap_boundary+12\n"
        "    movl %esp, pc_snap_boundary+16\n"
        "    movl (%esp), %eax\n"
        "    movl %eax, pc_snap_boundary+20\n"
        "    stmxcsr pc_snap_boundary+32\n"
        "    fnstcw pc_snap_boundary+36\n"
        "    jmp pc_game_field_yield_after_tick\n"
        ".size pc_vsync_boundary, .-pc_vsync_boundary\n"
        ".globl pc_snap_enter\n"
        ".type pc_snap_enter, @function\n"
        "pc_snap_enter:\n"
        "    movl 4(%esp), %edx\n"
        "    movl 8(%esp), %ecx\n"
        "    ldmxcsr 32(%edx)\n"
        "    fldcw 36(%edx)\n"
        "    movl 0(%edx), %ebx\n"
        "    movl 4(%edx), %esi\n"
        "    movl 8(%edx), %edi\n"
        "    movl 12(%edx), %ebp\n"
        "    movl 16(%edx), %esp\n"
        "    jmp *%ecx\n"
        ".size pc_snap_enter, .-pc_snap_enter\n");
static uintptr_t read_canary(void)
{
    uintptr_t v;
    __asm__ volatile("movl %%gs:0x14, %0" : "=r"(v));
    return v;
}
static void write_canary(uintptr_t v) { __asm__ volatile("movl %0, %%gs:0x14" : : "r"(v) : "memory"); }
#endif

/* Call fn with the stack pointer at `top` (aligned down); fn does not return
 * (state_rewind.c's restore and the in-process load run there). */
__attribute__((noreturn)) void pc_snap_call_on_stack(void* top, void (*fn)(void));
#ifdef _WIN32
__asm__(".text\n.globl pc_snap_call_on_stack\n.def pc_snap_call_on_stack; .scl 2; .type 32; .endef\n"
        "pc_snap_call_on_stack:\n movq %rcx,%rsp\n andq $-16,%rsp\n subq $32,%rsp\n callq *%rdx\n ud2\n");
#elif defined(__x86_64__)
__asm__(".text\n.globl pc_snap_call_on_stack\n.type pc_snap_call_on_stack,@function\n"
        "pc_snap_call_on_stack:\n movq %rdi,%rsp\n andq $-16,%rsp\n callq *%rsi\n ud2\n"
        ".size pc_snap_call_on_stack,.-pc_snap_call_on_stack\n");
#else
__asm__(".text\n.globl pc_snap_call_on_stack\n.type pc_snap_call_on_stack,@function\n"
        "pc_snap_call_on_stack:\n movl 4(%esp),%eax\n movl 8(%esp),%ecx\n"
        " movl %eax,%esp\n andl $-16,%esp\n calll *%ecx\n ud2\n"
        ".size pc_snap_call_on_stack,.-pc_snap_call_on_stack\n");
#endif

/* ---- what is saved ---- */
#ifdef _WIN32
/* PE has no __start_/__stop_ section symbols: ld sorts the grouped .data$
 * sections by name, so these zero-length markers bracket the state units'
 * statics (build_boot.py renames them all .data$rood.state.m; MinGW's GCC
 * puts zero-initialised statics in .data$ too, so there is no state .bss). */
__attribute__((section(".data$rood.state.a"))) char __start_rood_state_data[0];
__attribute__((section(".data$rood.state.z"))) char __stop_rood_state_data[0];
static char* const __start_rood_state_bss = NULL;
static char* const __stop_rood_state_bss = NULL;
/* The code a snapshot must match: the image's .text (no pinned layout). */
extern char __ImageBase[];
static const char* text_range(size_t* size)
{
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)__ImageBase;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(__ImageBase + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++)
        if (!memcmp(s->Name, ".text", 6)) {
            *size = s->Misc.VirtualSize;
            return __ImageBase + s->VirtualAddress;
        }
    *size = 0;
    return __ImageBase;
}
#else
extern char __start_rood_state_data[] __attribute__((weak)), __stop_rood_state_data[] __attribute__((weak));
extern char __start_rood_state_bss[] __attribute__((weak)), __stop_rood_state_bss[] __attribute__((weak));
extern char __executable_start[], etext[];
static const char* text_range(size_t* size)
{
    *size = (size_t)(etext - __executable_start);
    return __executable_start;
}
#endif
/* snapshot_key.c (build_boot.py, 64 bits): the game's code and state layout. */
extern const unsigned long long pc_snapshot_code_key __attribute__((weak));
extern const unsigned long long pc_snapshot_layout_key __attribute__((weak));
#pragma weak pc_overlay_modules /* absent in builds without the overlays (the studio host) */
#pragma weak pc_overlay_modules_count
extern char* pc_game_stack(size_t* size); /* boot_runtime.c */
extern void pc_game_stack_entered(void);  /* boot_runtime.c: Windows' stack bounds for it */
extern void pc_input_rewound(void) __attribute__((weak)); /* input_record.c */
extern int pc_game_snapshot_safe(void) __attribute__((weak));
extern void pc_engine_capture_field_frames(void) __attribute__((weak));

/* The host return point and stack guard belong to this process, even after
 * the saved game context, stack and guard have been restored. */
static void* host_field_return[5];
static void* host_restore_return[5];
static uintptr_t host_canary, game_canary;
static uint32_t host_mxcsr;
static uint16_t host_fpu_cw;
enum field_stage { GAME_RUNNING, FIELD_SUSPENDED, GAME_FINISHED };
static enum field_stage field_stage;
static int field_fresh;
static int owned_frames_safe;
static int field_on_host;

#ifdef _WIN32
extern void pc_host_stack_remember(void);
extern void pc_host_stack_entered(void);
#endif

void pc_snapshot_resume_if_requested(void);

static __attribute__((noreturn)) void return_to_host(void** target)
{
    field_on_host = 1;
    write_canary(host_canary);
    __asm__ volatile("ldmxcsr %0" : : "m"(host_mxcsr));
    __asm__ volatile("fldcw %0" : : "m"(host_fpu_cw));
#ifdef _WIN32
    pc_host_stack_entered();
#endif
    __builtin_longjmp(target, 1);
}

void pc_snapshot_game_finished(void)
{
    field_stage = GAME_FINISHED;
    return_to_host(host_field_return);
}

static __attribute__((noreturn)) void capture_field(void)
{
    if (pc_engine_capture_field_frames)
        pc_engine_capture_field_frames();
    owned_frames_safe = !pc_game_snapshot_safe || pc_game_snapshot_safe();
    game_canary = read_canary();
    field_stage = FIELD_SUSPENDED;
    return_to_host(host_field_return);
}

__attribute__((used, noreturn)) void pc_game_field_yield_after_tick(void)
{
    pc_game_field_stack_check();
    field_fresh = 1;
    capture_field();
}

/* A valid cut belongs to this field, including after a restore and during
 * requests reached from the reload service. */
int pc_snapshot_field_live(void)
{
    if (field_stage != FIELD_SUSPENDED)
        return 0;
    size_t size;
    const char* stack = pc_game_stack(&size);
    uintptr_t sp = CTX_SP(&pc_snap_boundary);
    return stack && sp >= (uintptr_t)stack && sp <= (uintptr_t)stack + size - sizeof(uintptr_t)
        && *(const uintptr_t*)sp == CTX_IP(&pc_snap_boundary);
}

int pc_snapshot_field_owned_safe(void)
{
    if (field_on_host)
        return owned_frames_safe;
    return !pc_game_snapshot_safe || pc_game_snapshot_safe();
}

/* pc_snap_enter jumps to this with the saved game's stack pointer and its
 * return address in place. */
static void return_to_game(void) { }

/* Enter the game until it completes one field or leaves its program. */
static int advance_game_field(void (*start)(void), void (*resume)(void))
{
    if (__builtin_setjmp(host_field_return) == 0) {
        field_stage = GAME_RUNNING;
        field_on_host = 0;
        if (start) {
            start();
            return 0;
        }
        pc_game_stack_entered();
        write_canary(game_canary);
        pc_snap_enter(&pc_snap_boundary, resume);
    }
    return field_stage != GAME_FINISHED;
}

void pc_snapshot_run_fields(void (*start_game)(void))
{
#ifdef _WIN32
    pc_host_stack_remember();
#endif
    host_canary = read_canary();
    __asm__ volatile("stmxcsr %0" : "=m"(host_mxcsr));
    __asm__ volatile("fnstcw %0" : "=m"(host_fpu_cw));
    if (__builtin_setjmp(host_restore_return) == 0) {
        pc_snapshot_resume_if_requested();
        if (!advance_game_field(start_game, NULL))
            return;
    } else if (!advance_game_field(NULL, capture_field)) {
        return;
    }

    do {
        if (field_fresh)
            pc_field_begin();
        pc_field_rpc();
        pc_field_reload();
        pc_field_prepare();
        pc_field_fog();
        pc_field_plugins();
        pc_field_charge_skip();
        pc_window_poll_events();
        pc_window_pace_field();
        pc_field_media();
        pc_field_present();
        pc_window_sample_pad();
    } while (advance_game_field(NULL, return_to_game));
}

/* Rewind and save-file restore replace the suspended game. Abandon the
 * active host services and restart the restored field at its RPC point. */
void pc_snap_resume_field(const snap_context* context)
{
    pc_snap_boundary = *context;
    field_fresh = 0;
    return_to_host(host_restore_return);
}
extern uint64_t pc_vram_transfer_digest(uint64_t seed); /* boot_runtime.c: the texture memory less the cells a primitive drew in (T5-6) */
/* Subsystems with state outside those ranges (weak: absent in some builds). */
extern void pc_sound_lock(void) __attribute__((weak)), pc_sound_unlock(void) __attribute__((weak)); /* audio_output.c */
extern int pc_spu_state_size(void) __attribute__((weak));
extern void pc_spu_state_save(void* out) __attribute__((weak));
extern int pc_spu_state_load(const void* in, int size) __attribute__((weak));
/* fog_sim.cpp: the interactive fog's fields (host state, but it follows the
 * game: a resumed run's fog continues where the saved one was). */
extern int pc_fog_state_size(void) __attribute__((weak));
extern void pc_fog_state_save(void* out) __attribute__((weak));
extern int pc_fog_state_load(const void* in, int size) __attribute__((weak));
extern void pc_stream_release(void) __attribute__((weak));    /* xa_audio.c: refresh stream resources after a load */
extern const uint16_t* pc_texmem_state_view(void) __attribute__((weak));          /* boot_runtime.c: the game's texture memory, to save */
extern void pc_texmem_state_restore(const uint16_t* image) __attribute__((weak)); /* boot_runtime.c: put a saved one back (the renderer's follows by the resync) */
extern void pc_hwc_resync(void) __attribute__((weak));
extern void pc_hwc_resync_texmem(const uint16_t* image, const uint8_t* picture) __attribute__((weak)); /* hw_cmd.c: the same from a state's texture memory */
extern void pc_hwc_resync_picture(const uint8_t* picture) __attribute__((weak));     /* gpu_hw.c: the target from native VRAM */
extern void pc_hw_forget_timeline(void) __attribute__((weak)); /* gpu_hw.c: what the host held for the frame the game was in */
extern void pc_scene_forget_camera(void) __attribute__((weak)); /* scene_capture.c */
extern void pc_gte_clear_projection_log(void) __attribute__((weak));
extern void pc_photo_state_replaced(void) __attribute__((weak));
extern void pc_rpc_restored(void) __attribute__((weak));  /* dev_rpc.c: listen, paused */
extern void pc_rpc_set_paused(int value) __attribute__((weak));

#include "snapshot_loot.h"
#include "snapshot_events.h"
#include "snapshot_catalog.h"
#include "snapshot_actor.h"

extern vs_main_HeapHeader heapA __attribute__((weak));
extern vs_main_HeapHeader heapB __attribute__((weak));
extern int _inGame __attribute__((weak));
struct vs_battle_lootListNode;
extern struct vs_battle_lootListNode* _lootListHead __attribute__((weak));
extern struct vs_battle_lootListNode* vs_menu_frameworkLootLists __attribute__((weak));
extern snapshot_event_handler _opcodeFunctionTable[SNAPSHOT_EVENT_OPCODES] __attribute__((weak));
extern vs_main_CdQueueSlot _cdQueue[VS_CD_QUEUE_COUNT] __attribute__((weak));
extern const int pc_asset_count __attribute__((weak));
extern const char* pc_asset_path(int) __attribute__((weak));
struct vs_battle_actor;
extern struct vs_battle_actor* vs_battle_actors[SNAPSHOT_ACTOR_SLOTS] __attribute__((weak));
extern struct vs_battle_actor* vs_battle_characterState __attribute__((weak));
extern const snapshot_actor_layout pc_snapshot_actor_layout __attribute__((weak));

static const char* module_name(int row)
{
    return pc_overlay_modules[row].name;
}

typedef struct {
    char* start;
    size_t size;
    const char* name;
    const char* section; /* overlay data and bss have the same module name */
} range;
#define MAX_RANGES 160
static int ranges(range* out)
{
    int n = 0;
    /* the game heap's arena: its used size is the original's (vs_main_initHeap's), rounded to a page */
    out[n++] = (range) { (char*)(uintptr_t)ROOD_HEAP_BASE, (ROOD_HEAP_SIZE + 0xFFFu) & ~0xFFFu, "heap", "" };
    /* the port arena (decoded file objects, S6), all of it */
    out[n++] = (range) { (char*)(uintptr_t)ROOD_PORT_BASE, ROOD_PORT_SIZE, "port", "" };
    if (__start_rood_state_data)
        out[n++] = (range) { __start_rood_state_data, (size_t)(__stop_rood_state_data - __start_rood_state_data), "state_data", "" };
    if (__start_rood_state_bss)
        out[n++] = (range) { __start_rood_state_bss, (size_t)(__stop_rood_state_bss - __start_rood_state_bss), "state_bss", "" };
    if (&pc_overlay_modules_count)
        for (int i = 0; i < pc_overlay_modules_count && n + 2 <= MAX_RANGES; i++) {
            const struct pc_overlay_module* o = &pc_overlay_modules[i];
            int seen = 0; /* byte-identical overlay copies share one region */
            for (int j = 0; j < i; j++)
                seen |= pc_overlay_modules[j].data_start == o->data_start;
            if (seen)
                continue;
            if (o->data_end > o->data_start)
                out[n++] = (range) { o->data_start, (size_t)(o->data_end - o->data_start), o->name, ".data" };
            if (o->bss_end > o->bss_start)
                out[n++] = (range) { o->bss_start, (size_t)(o->bss_end - o->bss_start), o->name, ".bss" };
        }
    return n;
}

enum {
    LINK_HEAP, LINK_HEAP_HEAD, LINK_EMPTY_HEAD, LINK_IN_GAME, LINK_LOOT_HEAD, LINK_LOOT_MENU,
    LINK_EVENT_OPCODES, LINK_CD_QUEUE, LINK_ACTOR_ROSTER, LINK_PLAYER,
    LINK_COUNT
};

typedef struct {
    int region;
    size_t offset;
} link_location;

static void link_locations(const range* ranges, int count, link_location* out)
{
    const struct {
        uintptr_t address;
        size_t size;
    } fields[LINK_COUNT] = {
        [LINK_HEAP] = { ROOD_HEAP_BASE, ROOD_HEAP_SIZE },
        [LINK_HEAP_HEAD] = { (uintptr_t)&heapA, sizeof(heapA) },
        [LINK_EMPTY_HEAD] = { (uintptr_t)&heapB, sizeof(heapB) },
        [LINK_IN_GAME] = { (uintptr_t)&_inGame, sizeof(_inGame) },
        [LINK_LOOT_HEAD] = { (uintptr_t)&_lootListHead, sizeof(_lootListHead) },
        [LINK_LOOT_MENU] = { (uintptr_t)&vs_menu_frameworkLootLists, sizeof(vs_menu_frameworkLootLists) },
        [LINK_EVENT_OPCODES] = { (uintptr_t)_opcodeFunctionTable, sizeof(_opcodeFunctionTable) },
        [LINK_CD_QUEUE] = { (uintptr_t)_cdQueue, sizeof(_cdQueue) },
        [LINK_ACTOR_ROSTER] = { (uintptr_t)vs_battle_actors, sizeof(vs_battle_actors) },
        [LINK_PLAYER] = { (uintptr_t)&vs_battle_characterState, sizeof(vs_battle_characterState) },
    };
    for (int f = 0; f < LINK_COUNT; f++) {
        out[f] = (link_location) { .region = -1 };
        if (!fields[f].address)
            continue;
        for (int i = 0; i < count; i++) {
            uintptr_t start = (uintptr_t)ranges[i].start;
            if (fields[f].address < start || fields[f].size > ranges[i].size)
                continue;
            uintptr_t offset = fields[f].address - start;
            if (offset <= ranges[i].size - fields[f].size) {
                out[f] = (link_location) { i, offset };
                break;
            }
        }
    }
}

extern const snapshot_loot_layout pc_snapshot_loot_layout __attribute__((weak));

static int allocator_links(char** fields, int encode)
{
    size_t units = ROOD_HEAP_SIZE / VS_HEAP_UNIT - 1;
    return snapshot_heap_list(fields[LINK_HEAP], fields[LINK_HEAP_HEAD], units,
               ROOD_HEAP_BASE, (uintptr_t)&heapA, encode)
        && snapshot_heap_list(fields[LINK_HEAP], fields[LINK_EMPTY_HEAD], 0,
               ROOD_HEAP_BASE, (uintptr_t)&heapB, encode);
}

static const char* heap_objects(char** fields, int encode)
{
    int active = 0;
    if (fields[LINK_IN_GAME])
        memcpy(&active, fields[LINK_IN_GAME], sizeof active);
    if (&_lootListHead && &vs_menu_frameworkLootLists && &pc_snapshot_loot_layout) {
        if (!fields[LINK_LOOT_HEAD] || !fields[LINK_LOOT_MENU] || !fields[LINK_IN_GAME])
            return "missing battle loot roots";
        if (!snapshot_loot_list(fields[LINK_HEAP], fields[LINK_HEAP_HEAD],
                fields[LINK_LOOT_HEAD], fields[LINK_LOOT_MENU], ROOD_HEAP_BASE,
                pc_snapshot_loot_layout, active, encode))
            return "invalid battle loot links";
    }
    if (vs_battle_actors && &vs_battle_characterState && &pc_snapshot_actor_layout) {
        if (!fields[LINK_ACTOR_ROSTER] || !fields[LINK_PLAYER] || !fields[LINK_IN_GAME])
            return "missing battle actor roots";
        if (!snapshot_actor_links(fields[LINK_HEAP], fields[LINK_HEAP_HEAD],
                fields[LINK_ACTOR_ROSTER], fields[LINK_PLAYER], ROOD_HEAP_BASE,
                pc_snapshot_actor_layout, active, encode))
            return "invalid battle actor links";
    }
    return NULL;
}

static const char* memory_links(char** images, const link_location* locations, int encode)
{
    char* fields[LINK_COUNT] = { 0 };
    for (int i = 0; i < LINK_COUNT; i++)
        if (locations[i].region >= 0)
            fields[i] = images[locations[i].region] + locations[i].offset;

    if (_cdQueue) {
        if (!fields[LINK_CD_QUEUE] || !&pc_asset_count || !pc_asset_path || !&pc_overlay_modules_count)
            return "missing asset catalog or disc queue";
        snapshot_catalog assets = { pc_asset_count, pc_asset_path };
        snapshot_catalog modules = { pc_overlay_modules_count, module_name };
        if (!snapshot_queue_catalog(fields[LINK_CD_QUEUE], assets, modules, encode))
            return "invalid disc queue asset or module ID";
    }
    if (_opcodeFunctionTable && (!fields[LINK_EVENT_OPCODES] ||
        !snapshot_event_opcodes(fields[LINK_EVENT_OPCODES], _opcodeFunctionTable, encode)))
        return "invalid battle event opcode link";
    if (!&heapA || !&heapB)
        return NULL;
    if (!fields[LINK_HEAP] || !fields[LINK_HEAP_HEAD] || !fields[LINK_EMPTY_HEAD])
        return "missing heap allocator region";
    /* Heap object codecs read the allocator's ID form in both directions. */
    if (encode) {
        if (!allocator_links(fields, 1))
            return "invalid heap allocator links";
    } else {
        size_t units = ROOD_HEAP_SIZE / VS_HEAP_UNIT - 1;
        if (!snapshot_heap_list_check(fields[LINK_HEAP], fields[LINK_HEAP_HEAD], units) ||
            !snapshot_heap_list_check(fields[LINK_HEAP], fields[LINK_EMPTY_HEAD], 0))
            return "invalid heap allocator links";
    }
    const char* why = heap_objects(fields, encode);
    if (why)
        return why;
    if (!encode && !allocator_links(fields, 0))
        return "invalid heap allocator links";
    return NULL;
}

/* Oracle consumers share the snapshot's range list. The texture memory is not one of the ranges: the oracle's digest of it is pc_vram_transfer_digest. */
int pc_state_ranges(pc_state_range* out, int max)
{
    range r[MAX_RANGES];
    int n = ranges(r);
    for (int i = 0; i < n && out && i < max; i++)
        out[i] = (pc_state_range) { r[i].start, r[i].size, r[i].name };
    return n;
}

static uint64_t fnv(const void* data, size_t size, uint64_t h)
{
    const unsigned char* p = data;
    for (size_t i = 0; i < size; i++)
        h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
#define FNV0 1469598103934665603ull
/* The same over memory with the process's stack guard read as zero: the guard is a fresh random value each run and sits in every saved stack
 * frame of the game's code, so two runs of the same game state hash alike only without it (RPC snapshot hash and ranges). */
static uint64_t fnv_guard_free(const void* data, size_t size, uint64_t h)
{
    uint64_t guard;
    __asm__("movq %%fs:0x28, %0" : "=r"(guard));
    const unsigned char* p = data;
    size_t i = 0;
    for (; i < size; i++) {
        if (guard && !((uintptr_t)(p + i) & 7) && size - i >= 8 && memcmp(p + i, &guard, 8) == 0) {
            for (int k = 0; k < 8; k++)
                h = (h ^ 0) * 1099511628211ull;
            i += 7;
            continue;
        }
        h = (h ^ p[i]) * 1099511628211ull;
    }
    return h;
}
/* The keys a snapshot must match: the pinned layout's (64 bits), else a hash
 * of the whole code (the same binary only). */
static uint64_t code_key(void)
{
    if (&pc_snapshot_code_key)
        return pc_snapshot_code_key;
    static uint64_t whole;
    if (!whole) {
        size_t size;
        const char* text = text_range(&size);
        whole = fnv(text, size, FNV0);
    }
    return whole;
}
static uint64_t layout_key(void) { return &pc_snapshot_layout_key ? pc_snapshot_layout_key : code_key(); }

/* ---- the file ---- */
/* Older states are refused, not shimmed: a format 2 file holds the game's array inside the statics' range (a range this build does not have: the
 * statics' layout moved with it, which the layout key also says), and a state is valid for one build of the game's code anyway. */
#define OLD_FORMAT "save state format changed: make a new state"
#define MAGIC "ROODSNAP"
#define VERSION 10 /* Actor model instances link to SHP allocations. */
#define STACK_REGION 1u

/* The name and section belong to the game's region, independent of its
 * address and position in the linker or overlay table. Reserve 0 for
 * non-memory chunks and 1 for the native stack image. */
static uint32_t region_id(const range* r)
{
    uint64_t hash = fnv(r->name, strlen(r->name) + 1, FNV0);
    return 2 + fnv(r->section, strlen(r->section), hash) % (UINT32_MAX - 1u);
}

static int region_ids(const range* r, int count, uint32_t* ids)
{
    for (int i = 0; i < count; i++) {
        ids[i] = region_id(&r[i]);
        for (int j = 0; j < i; j++)
            if (ids[j] == ids[i])
                return 0;
    }
    return 1;
}
/* TEXMEM: the game's texture memory (1024 x 512 16-bit texels: the pages, palettes and frame areas the game and the texture provider read), cell-sparse
 * (state_cells.h: 64 x 16 cells, the provider's own grid, all-zero cells absent), so a state holds the texture data and not the owner's array;
 * a load hands it to the owner (pc_texmem_state_restore) and the renderer's layers and palettes follow from it.
 * PICTURE: the renderer's target as it was, 8 bits a channel at the 1x grid (1024 x 512 RGBA8), cell-sparse the same way. */
enum { CHUNK_END, CHUNK_MEMORY, CHUNK_SPU, CHUNK_LOG, CHUNK_FOG, CHUNK_PICTURE, CHUNK_TEXMEM };
typedef struct {
    char magic[8];
    uint32_t version, pointer_size;
    uint64_t code_key, layout_key;
    uint32_t vsync, reserved;
    snap_context boundary;
    uint64_t canary;
} header;
typedef struct {
    uint32_t tag, region;
    /* Legacy address guard: the payload still holds native pointers.
     * Restoration takes the destination from the region table. */
    uint64_t address, size;
} chunk;

static int write_chunk(FILE* f, uint32_t tag, uint32_t region, const void* address, const void* data, uint64_t size)
{
    chunk c = { tag, region, (uint64_t)(uintptr_t)address, size };
    return fwrite(&c, sizeof c, 1, f) == 1 && (!size || fwrite(data, 1, (size_t)size, f) == size);
}

/* The log so far (stderr, when it is a file): replayed by the new process. */
static char* read_log(size_t* size)
{
#ifdef _WIN32
    *size = 0; /* not carried over (no /proc/self/fd/2) */
    return NULL;
#else
    struct stat st;
    *size = 0;
    if (fstat(2, &st) || !S_ISREG(st.st_mode))
        return NULL;
    fflush(stderr);
    off_t end = lseek(2, 0, SEEK_CUR);
    if (end <= 0)
        return NULL;
    /* stderr is usually write-only: read the file through a new descriptor. */
    int fd = open("/proc/self/fd/2", O_RDONLY | O_CLOEXEC);
    char* text = fd >= 0 ? malloc((size_t)end) : NULL;
    ssize_t got = text ? pread(fd, text, (size_t)end, 0) : -1;
    if (fd >= 0)
        close(fd);
    *size = got > 0 ? (size_t)got : 0;
    return text;
#endif
}

#ifdef _WIN32
#define PC_PATH_BACKSLASH 1
#else
#define PC_PATH_BACKSLASH 0
#endif
/* mkdir -p of a file's directory. */
static void make_parent(const char* path)
{
    char dir[1100];
    snprintf(dir, sizeof dir, "%s", path);
    for (char* p = dir + 1; *p; p++)
        if (*p == '/' || (*p == '\\' && PC_PATH_BACKSLASH)) {
            char separator = *p;
            *p = 0;
            pc_mkdir(dir);
            *p = separator;
        }
}

static int write_memory(FILE* f, const range* r, const uint32_t* ids, int n)
{
    char* images[MAX_RANGES] = { 0 };
    link_location locations[LINK_COUNT];
    link_locations(r, n, locations);
    int ok = 1;
    for (int j = 0; j < LINK_COUNT && ok; j++) {
        int i = locations[j].region;
        if (i < 0 || images[i])
            continue;
        images[i] = malloc(r[i].size);
        ok = images[i] != NULL;
        if (ok)
            memcpy(images[i], r[i].start, r[i].size);
    }
    if (ok)
        ok = !memory_links(images, locations, 1);
    for (int i = 0; i < n && ok; i++)
        ok = write_chunk(f, CHUNK_MEMORY, ids[i], r[i].start,
            images[i] ? images[i] : r[i].start, r[i].size);
    for (int i = 0; i < n; i++)
        free(images[i]);
    return ok;
}

static const uint8_t* save_picture; /* pc_snapshot_point's picture of the target (CHUNK_PICTURE), while it writes */
static int write_file(const char* path, uintptr_t sp, char* error, int esize)
{
    size_t stack_size;
    char* stack = pc_game_stack(&stack_size);
    if (!stack) {
        snprintf(error, (size_t)esize, "the game stack is not at its fixed address");
        return -1;
    }
    char* top = stack + stack_size;
    if (sp < (uintptr_t)stack || sp >= (uintptr_t)top) {
        snprintf(error, (size_t)esize, "not on the game stack");
        return -1;
    }
    range r[MAX_RANGES];
    int n = ranges(r);
    uint32_t ids[MAX_RANGES];
    if (!region_ids(r, n, ids)) {
        snprintf(error, (size_t)esize, "duplicate snapshot region identity");
        return -1;
    }
    char part[1100];
    snprintf(part, sizeof part, "%s.part", path);
    make_parent(path);
    FILE* f = fopen(part, "wb");
    if (!f) {
        snprintf(error, (size_t)esize, "cannot write %s", part);
        return -1;
    }
    header h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, MAGIC, 8);
    h.version = VERSION;
    h.pointer_size = sizeof(void*);
    h.code_key = code_key();
    h.layout_key = layout_key();
    h.vsync = pc_vsync_count();
    h.boundary = pc_snap_boundary;
    h.canary = game_canary;
    int ok = fwrite(&h, sizeof h, 1, f) == 1;
    if (pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    ok = ok && write_memory(f, r, ids, n);
    ok = ok && write_chunk(f, CHUNK_MEMORY, STACK_REGION, (void*)sp, (void*)sp, (uint64_t)((uintptr_t)top - sp));
    if (ok && pc_spu_state_size) {
        int size = pc_spu_state_size();
        void* spu = malloc((size_t)size);
        ok = spu != NULL;
        if (ok) {
            pc_spu_state_save(spu);
            ok = write_chunk(f, CHUNK_SPU, 0, NULL, spu, (uint64_t)size);
        }
        free(spu);
    }
    if (pc_sound_unlock)
        pc_sound_unlock();
    if (ok && pc_fog_state_size) {
        int size = pc_fog_state_size();
        void* fog = malloc((size_t)size + 1);
        ok = fog != NULL;
        if (ok) {
            pc_fog_state_save(fog);
            ok = write_chunk(f, CHUNK_FOG, 0, NULL, fog, (uint64_t)size);
        }
        free(fog);
    }
    static uint8_t blob[SC_HEAD + 1024 * 512 * 4]; /* (the worst of the two) */
    if (ok && pc_texmem_state_view)
        ok = write_chunk(f, CHUNK_TEXMEM, 0, NULL, blob, state_cells_pack(pc_texmem_state_view(), 2, blob));
    size_t log_size;
    char* log = read_log(&log_size);
    if (ok && log)
        ok = write_chunk(f, CHUNK_LOG, 0, NULL, log, log_size);
    free(log);
    if (ok && save_picture)
        ok = write_chunk(f, CHUNK_PICTURE, 0, NULL, blob, state_cells_pack(save_picture, 4, blob));
    ok = ok && write_chunk(f, CHUNK_END, 0, NULL, NULL, 0);
    ok = !fclose(f) && ok;
    if (!ok || pc_replace_file(part, path)) {
        remove(part);
        snprintf(error, (size_t)esize, "writing %s failed", path);
        return -1;
    }
    fprintf(stderr, "[snapshot] saved %s at vsync %u (%d ranges, stack %zu bytes)\n", path, h.vsync, n + 1,
        (size_t)((uintptr_t)top - sp));
    return 0;
}

int pc_snapshot_available(void)
{
    size_t size;
    return pc_game_stack(&size) != NULL;
}

/* Save the suspended game's stack and registers at the field boundary. */
extern void pc_hwc_drain(void) __attribute__((weak)); /* hw_cmd.c: the renderer has applied everything posted and its GPU work is done */
extern int pc_hwc_capture_picture(uint8_t* rgba) __attribute__((weak)); /* hw_cmd.c: the target's own pixels, 1024 x 512 RGBA8 */
__attribute__((noinline)) int pc_snapshot_point(const char* path, char* error, int size)
{
    if (pc_hwc_drain)
        pc_hwc_drain(); /* (a capture reads the game's state after the renderer's work on it has finished) */
    /* The renderer draws every pixel of the frame (T5-6): what a primitive drew lives in the GPU target until something reads it back,
     * and native VRAM, which the file holds, lacks it (a loaded state then showed the loading screen where the opening's picture stood:
     * cutscene_player_smoke's repro). The target's own pixels are read into a picture of their own (the array and every state of the
     * game and the renderer stay as they were) that the file carries as a chunk of its own; a load puts it back over the target. */
    static uint8_t picture[1024 * 512 * 4];
    save_picture = pc_hwc_capture_picture && pc_hwc_capture_picture(picture) ? picture : NULL;
    if (!pc_snapshot_field_owned_safe()) {
        snprintf(error, (size_t)size, "save refused: owned frame live or incomplete unwind");
        return -1;
    }
    if (!pc_snapshot_field_live()) {
        snprintf(error, (size_t)size, "not inside a vsync of the game (pc_tick through pc_vsync_boundary)");
        return -1;
    }
    int saved = write_file(path, CTX_SP(&pc_snap_boundary), error, size);
    save_picture = NULL;
    return saved;
}

/* RPC snapshot {action:"autosave"}, restart and a clean quit: ROOD_AUTOSNAP,
 * else pc/build/resume/last.snap (relative to the working directory, the
 * repository root for pc/run-game.sh). */
const char* pc_snapshot_autosave_path(void)
{
    const char* path = getenv("ROOD_AUTOSNAP");
    return path && *path ? path : "pc/build/resume/last.snap";
}

/* RPC restart, after saving `path`: the same command line again, from the
 * executable's path now (a rebuilt binary), resuming `path` (ROOD_RESUME:
 * a snapshot the new build refuses boots normally, with the reason in the
 * log), paused or running. Returns only when the exec fails. */
#ifdef _WIN32
/* Windows: no exec. The same command line runs as a new process, which gets
 * this one's log (its standard handles), and this one exits at once so its
 * window and RPC port go away. */
void pc_snapshot_restart(const char* path, int paused)
{
    char absolute[1100];
    if (!GetFullPathNameA(path, sizeof absolute, absolute, NULL))
        return;
    SetEnvironmentVariableA("ROOD_RESUME", absolute);
    SetEnvironmentVariableA("ROOD_RESUME_PAUSED", paused ? "1" : "0");
    SetEnvironmentVariableA("ROOD_SNAPSHOT", NULL);
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return;
    wchar_t* cmdline = _wcsdup(GetCommandLineW()); /* CreateProcessW may write to it */
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    fprintf(stderr, "[snapshot] restarting from %s\n", absolute);
    fflush(stderr);
    fflush(stdout);
    if (!cmdline || !CreateProcessW(exe, cmdline, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "[snapshot] restart: cannot run the game again (error %lu)\n", GetLastError());
        free(cmdline);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    ExitProcess(0);
}
#else
void pc_snapshot_restart(const char* path, int paused)
{
    char exe[1024];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n <= 0)
        return;
    exe[n] = 0;
    char* deleted = strstr(exe, " (deleted)"); /* replaced by the rebuild: the path is the new file */
    if (deleted && deleted[10] == 0)
        *deleted = 0;
    static char cmdline[8192];
    char* argv[64];
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC), argc = 0;
    ssize_t got = fd >= 0 ? read(fd, cmdline, sizeof cmdline - 1) : -1;
    if (fd >= 0)
        close(fd);
    if (got <= 0)
        return;
    cmdline[got] = 0;
    for (char* p = cmdline; p < cmdline + got && argc < 63; p += strlen(p) + 1)
        argv[argc++] = p;
    argv[argc] = NULL;
    char absolute[1100];
    if (path[0] != '/' && getcwd(absolute, 1024)) {
        size_t len = strlen(absolute);
        snprintf(absolute + len, sizeof absolute - len, "/%s", path);
        path = absolute;
    }
    setenv("ROOD_RESUME", path, 1);
    setenv("ROOD_RESUME_PAUSED", paused ? "1" : "0", 1);
    unsetenv("ROOD_SNAPSHOT");
    const char* rpc = getenv("ROOD_RPC");
    if (rpc && *rpc && strncmp(rpc, "tcp:", 4))
        unlink(rpc);
    fprintf(stderr, "[snapshot] restarting %s from %s\n", exe, path);
    fflush(stderr);
    /* Only the log (stdio) carries over: the window, audio, GPU and sockets
     * are the new process's own. */
    for (int i = 3; i < 1024; i++)
        close(i);
    execv(exe, argv);
    fprintf(stderr, "[snapshot] restart: cannot run %s: %s\n", exe, strerror(errno));
}
#endif

/* Whether `path` is a snapshot this build resumes (its header: version, pointer size, code and
 * layout keys): 1, or 0 and why (rood.dev.bench lists and loads with it). */
int pc_snapshot_check(const char* path, char* why, int size)
{
    header h;
    FILE* f = fopen(path, "rb");
    const char* reason = "cannot open";
    int ok = 0;
    if (f) {
        if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, MAGIC, 8))
            reason = "not a snapshot";
        else if (h.version != VERSION)
            reason = OLD_FORMAT;
        else if (h.pointer_size != sizeof(void*))
            reason = h.pointer_size == 8 ? "made by the 64-bit build" : "made by the 32-bit build";
        else if (h.code_key != code_key())
            reason = "stale: the game's code changed since it was saved";
        else if (h.layout_key != layout_key())
            reason = "stale: the game state's layout changed since it was saved";
        else
            ok = 1, reason = "";
        fclose(f);
    }
    snprintf(why, (size_t)size, "%s", reason);
    return ok;
}

/* ---- resuming ---- */
typedef struct {
    chunk c;
    char* data;
    char* region_at; /* resolved during preparation */
} loaded;

/* Read a whole snapshot and check it fits this build; NULL with `why`. */
static loaded* load(const char* path, header* h, int* count, const char** why)
{
    FILE* f = fopen(path, "rb");
    *why = "cannot open";
    if (!f)
        return NULL;
    loaded* chunks = NULL;
    int n = 0, cap = 0;
    *why = "not a snapshot";
    if (fread(h, sizeof *h, 1, f) != 1 || memcmp(h->magic, MAGIC, 8))
        goto fail;
    if (h->version != VERSION) {
        *why = OLD_FORMAT;
        goto fail;
    }
    if (h->pointer_size != sizeof(void*)) {
        *why = h->pointer_size == 8 ? "made by the 64-bit build" : "made by the 32-bit build";
        goto fail;
    }
    if (h->code_key != code_key()) {
        *why = &pc_snapshot_code_key ? "the game's code changed since it was saved (src/, or a pc/src unit built "
                                       "like the game's): only an engine-only rebuild keeps a snapshot"
                                     : "made by another build of the game";
        goto fail;
    }
    if (h->layout_key != layout_key()) {
        *why = "the game state's layout changed since it was saved (a host unit's saved statics, "
               "or the linker)";
        goto fail;
    }
    for (;;) {
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            loaded* grown = realloc(chunks, (size_t)cap * sizeof *chunks);
            if (!grown)
                goto fail;
            chunks = grown;
        }
        loaded* l = &chunks[n];
        *why = "truncated";
        if (fread(&l->c, sizeof l->c, 1, f) != 1)
            goto fail;
        l->data = NULL;
        if (l->c.tag == CHUNK_END)
            break;
        l->data = malloc(l->c.size ? (size_t)l->c.size : 1);
        ++n;
        if (!l->data || (l->c.size && fread(l->data, 1, (size_t)l->c.size, f) != l->c.size))
            goto fail;
    }
    fclose(f);
    *count = n;
    *why = NULL;
    return chunks;
fail:
    for (int i = 0; i < n; i++)
        free(chunks[i].data);
    free(chunks);
    fclose(f);
    return NULL;
}

/* A snapshot read and checked against this build, ready to be written in. */
typedef struct {
    header h;
    loaded* chunks;
    int count;
    char* stack_at; /* the saved stack's place (its sp at the boundary) */
} prepared;

static void discard(prepared* p)
{
    for (int i = 0; p->chunks && i < p->count; i++)
        free(p->chunks[i].data);
    free(p->chunks);
    p->chunks = NULL;
    p->count = 0;
}

/* Read `path` and check every chunk before anything is written: a refused
 * file must leave the process as it was. NULL, or why it does not fit. */
static const char* prepare(const char* path, prepared* p)
{
    const char* why = NULL;
    header* hp = &p->h;
    p->count = 0;
    p->stack_at = NULL;
    p->chunks = load(path, hp, &p->count, &why);
    loaded* chunks = p->chunks;
    int count = p->count;
    size_t game_stack_size;
    char* stack = pc_game_stack(&game_stack_size);
    range r[MAX_RANGES];
    int n = ranges(r), have_texmem = 0, memory_regions = 0;
    uint32_t ids[MAX_RANGES];
    unsigned char seen[MAX_RANGES] = { 0 };
    char* stack_at = NULL;
    char* images[MAX_RANGES] = { 0 };
    if (chunks && !region_ids(r, n, ids))
        why = "duplicate snapshot region identity";
    for (int i = 0; chunks && i < count && !why; i++) {
        const chunk* c = &chunks[i].c;
        if (c->tag == CHUNK_MEMORY) {
            if (c->region == STACK_REGION) {
                uintptr_t base = (uintptr_t)stack;
                uintptr_t sp = CTX_SP(&hp->boundary);
                if (!stack || stack_at || c->address != sp || sp < base || sp - base >= game_stack_size
                    || c->size != game_stack_size - (sp - base))
                    why = "invalid game stack region";
                else
                    stack_at = (char*)sp;
                continue;
            }
            int j = 0;
            while (j < n && ids[j] != c->region)
                j++;
            if (j == n || seen[j] || c->size != r[j].size || c->address != (uintptr_t)r[j].start) {
                why = "invalid named memory region";
                continue;
            }
            seen[j] = 1;
            memory_regions++;
            chunks[i].region_at = r[j].start;
            images[j] = chunks[i].data;
        } else if (c->tag == CHUNK_TEXMEM || c->tag == CHUNK_PICTURE) {
            int bpp = c->tag == CHUNK_TEXMEM ? 2 : 4;
            if (!state_cells_check((const uint8_t*)chunks[i].data, (size_t)c->size, bpp))
                why = "a damaged texture memory or picture chunk";
            have_texmem |= c->tag == CHUNK_TEXMEM;
        } else if (c->tag != CHUNK_SPU && c->tag != CHUNK_FOG && c->tag != CHUNK_LOG)
            why = "unknown chunk";
    }
    if (chunks && !why && pc_texmem_state_view && !have_texmem)
        why = "no texture memory chunk";
    if (chunks && !why && !stack)
        why = "the game stack is not at its fixed address";
    if (chunks && !why && !stack_at)
        why = "no game stack";
    if (chunks && !why && memory_regions != n)
        why = "missing ranges";
    if (chunks && !why) {
        link_location locations[LINK_COUNT];
        link_locations(r, n, locations);
        why = memory_links(images, locations, 0);
    }
    if (why)
        discard(p);
    p->stack_at = stack_at;
    return why;
}

/* Write a prepared snapshot in, except the game stack (the caller's last
 * step: it may be running on it), and free its chunks: the stack image is
 * returned (the caller frees it). Guest memory is written before the SPU is
 * checked, so a failure there exits. */
static uint8_t restored_picture[1024 * 512 * 4]; /* a state file's picture (CHUNK_PICTURE), for the resync that ends the load */
static int have_picture;
static uint16_t restored_texmem[1024 * 512]; /* a state file's texture memory (CHUNK_TEXMEM) */
static int have_texmem;
static char* apply(prepared* p, const char* path, int replay_log, size_t* stack_bytes)
{
    char* stack_image = NULL;
    have_picture = have_texmem = 0;
    *stack_bytes = 0;
    if (pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    for (int i = 0; i < p->count; i++) {
        const chunk* c = &p->chunks[i].c;
        char* data = p->chunks[i].data;
        if (c->tag == CHUNK_MEMORY) {
            if (c->region == STACK_REGION) {
                stack_image = data, *stack_bytes = (size_t)c->size;
                continue;
            }
            memcpy(p->chunks[i].region_at, data, (size_t)c->size);
        } else if (c->tag == CHUNK_SPU) {
            if (!pc_spu_state_load || !pc_spu_state_load(data, (int)c->size)) {
                fprintf(stderr, "[snapshot] cannot resume %s: the SPU state does not fit\n", path);
                exit(1); /* guest memory is already written */
            }
        } else if (c->tag == CHUNK_PICTURE) {
            have_picture = state_cells_unpack((const uint8_t*)data, (size_t)c->size, 4, restored_picture);
        } else if (c->tag == CHUNK_TEXMEM) {
            have_texmem = state_cells_unpack((const uint8_t*)data, (size_t)c->size, 2, restored_texmem);
        } else if (c->tag == CHUNK_FOG) {
            if (pc_fog_state_load && !pc_fog_state_load(data, (int)c->size))
                fprintf(stderr, "[snapshot] the interactive fog's state does not fit: it starts at rest\n");
        } else if (c->tag == CHUNK_LOG && replay_log) {
            fprintf(stderr, "[snapshot] the log of the run that saved %s:\n", path);
            fwrite(data, 1, (size_t)c->size, stderr);
            fprintf(stderr, "[snapshot] (end of the saved log)\n");
        }
        free(data);
    }
    free(p->chunks);
    p->chunks = NULL;
    p->count = 0;
    if (have_texmem && pc_texmem_state_restore)
        pc_texmem_state_restore(restored_texmem);
    if (pc_stream_release)
        pc_stream_release(); /* refresh stream resources with the restored position */
    if (pc_sound_unlock)
        pc_sound_unlock();
    pc_movie_restore();
    if (pc_photo_state_replaced)
        pc_photo_state_replaced();
    if (pc_hw_forget_timeline)
        pc_hw_forget_timeline();
    if (pc_scene_forget_camera)
        pc_scene_forget_camera(); /* (a resumed state keeps no camera: the next frame sets it) */
    if (pc_gte_clear_projection_log)
        pc_gte_clear_projection_log();
    if (have_texmem && pc_hwc_resync_texmem) /* (the renderer's store is rebuilt from the state's cells; the target as it was saved: the cells a primitive drew in are stale again) */
        pc_hwc_resync_texmem(restored_texmem, have_picture ? restored_picture : NULL);
    else if (have_picture && pc_hwc_resync_picture)
        pc_hwc_resync_picture(restored_picture);
    else if (pc_hwc_resync)
        pc_hwc_resync();
    return stack_image;
}

/* The last step of a resume or a load: the game stack, the registers, and
 * into the game at the saved boundary (the rest of that vsync). */
static __attribute__((noreturn)) void enter_saved(prepared* p, char* stack_image, size_t stack_bytes)
{
    memcpy(p->stack_at, stack_image, stack_bytes);
    free(stack_image);
    game_canary = (uintptr_t)p->h.canary;
    pc_snap_resume_field(&p->h.boundary);
}

/* Called by main instead of starting the game, after the window, audio and
 * overlay statics are initialised. ROOD_SNAPSHOT: resumes or exits with the
 * reason. ROOD_RESUME: resumes when the file fits this build, else returns
 * (the game boots). Does not return when it resumes. */
void pc_snapshot_resume_if_requested(void)
{
    const char* path = getenv("ROOD_SNAPSHOT");
    int strict = path && *path;
    if (!strict) {
        path = getenv("ROOD_RESUME");
        if (!path || !*path || !strcmp(path, "0"))
            return;
        if (!strcmp(path, "1"))
            path = pc_snapshot_autosave_path();
    }
    static prepared p;
    const char* why = prepare(path, &p);
    if (why) {
        fprintf(stderr, "[snapshot] cannot resume %s: %s\n", path, why);
        if (strict)
            exit(1);
        fprintf(stderr, "[snapshot] booting normally\n");
        return;
    }
    size_t stack_bytes;
    /* This runs on the main thread's stack, not the game's: no side stack. */
    char* stack_image = apply(&p, path, 1, &stack_bytes);
    if (pc_rpc_restored)
        pc_rpc_restored();
    /* The player's resume runs on, as it was (RPC restart {paused} keeps it paused). */
    const char* keep_paused = getenv("ROOD_RESUME_PAUSED");
    if (!strict && pc_rpc_set_paused && !(keep_paused && !strcmp(keep_paused, "1")))
        pc_rpc_set_paused(0);
    fprintf(stderr, "[snapshot] resumed %s at vsync %u\n", path, p.h.vsync);
    fflush(stderr);
    enter_saved(&p, stack_image, stack_bytes);
}

/* ---- loading in this process (the player's Load state) ---- */
/* Replace the game stack from the host stack, or from a side stack when a
 * reload callback or a window event requests a load on the game stack. */
#define SIDE_STACK (1u << 20)
static prepared pending;
static char pending_path[1024];
static __attribute__((noreturn)) void load_pending(void)
{
    size_t stack_bytes;
    char* stack_image = apply(&pending, pending_path, 0, &stack_bytes);
    if (pc_input_rewound)
        pc_input_rewound(); /* a replay seeks again; held RPC input is dropped */
    fprintf(stderr, "[snapshot] loaded %s (saved at vsync %u)\n", pending_path, pending.h.vsync);
    fflush(stderr);
    enter_saved(&pending, stack_image, stack_bytes);
}
/* Load `path` into this process: does not return when it loads; -1 with
 * `error` when the file does not fit this build (nothing is changed then).
 * Called inside pc_tick (dev_rpc.c's poll), like pc_snapshot_point. */
__attribute__((noinline)) int pc_snapshot_load_now(const char* path, char* error, int size)
{
    if (!pc_snapshot_field_owned_safe()) {
        snprintf(error, (size_t)size, "load refused: owned frame live or incomplete unwind");
        return -1;
    }
    if (!pc_snapshot_field_live()) {
        snprintf(error, (size_t)size, "not inside a vsync of the game (pc_tick through pc_vsync_boundary)");
        return -1;
    }
    size_t game_stack_size;
    char* stack = pc_game_stack(&game_stack_size);
    const char* why = stack ? prepare(path, &pending) : "the game stack is not at its fixed address";
    if (!why && pending.stack_at < stack + SIDE_STACK) {
        discard(&pending);
        why = "the saved game stack reaches the loader's side stack";
    }
    if (why) {
        snprintf(error, (size_t)size, "%s", why);
        return -1;
    }
    snprintf(pending_path, sizeof pending_path, "%s", path);
    if (field_on_host)
        load_pending();
    pc_snap_call_on_stack(stack + SIDE_STACK, load_pending);
}

/* RPC snapshot {action: "ranges"}: each range's name, address, size and hash (where two runs' hashes differ). */
int pc_snapshot_ranges(char* out, int size, int dump, const char* path)
{
    if (pc_hwc_drain)
        pc_hwc_drain();
    range r[MAX_RANGES];
    int n = ranges(r), used = snprintf(out, (size_t)size, "{\"ranges\":[");
    if (dump >= 0 && dump < n && path && path[0]) { /* one range's bytes, to a file (where two runs differ) */
        FILE* f = fopen(path, "wb");
        if (f) {
            fwrite(r[dump].start, 1, r[dump].size, f);
            fclose(f);
        }
    }
    for (int i = 0; i < n && used < size - 160; i++)
        used += snprintf(out + used, (size_t)(size - used), "%s{\"name\":\"%s\",\"start\":%llu,\"size\":%llu,\"hash\":\"%016llx\"}",
            i ? "," : "", r[i].name, (unsigned long long)(uintptr_t)r[i].start, (unsigned long long)r[i].size,
            (unsigned long long)fnv_guard_free(r[i].start, r[i].size, FNV0));
    return used + snprintf(out + used, (size_t)(size - used), "]}");
}

/* RPC snapshot {action: "hash"}: FNV-1a hashes of what a snapshot holds
 * (the arenas, native game statics, overlays, VRAM), for comparisons. */
int pc_snapshot_hash(char* out, int size)
{
    if (pc_hwc_drain)
        pc_hwc_drain();
    range r[MAX_RANGES];
    int n = ranges(r);
    uint64_t state = FNV0, overlays = FNV0, heap = FNV0;
    for (int i = 0; i < n; i++) {
        if (!strcmp(r[i].name, "heap"))
            heap = fnv_guard_free(r[i].start, r[i].size, FNV0);
        else if (r[i].name[0] == 's') /* state_data, state_bss */
            state = fnv_guard_free(r[i].start, r[i].size, state);
        else
            overlays = fnv_guard_free(r[i].start, r[i].size, overlays);
    }
    return snprintf(out, (size_t)size,
        "{\"heap\":\"%016llx\",\"state\":\"%016llx\","
        "\"overlays\":\"%016llx\",\"vram\":\"%016llx\",\"vsync\":%u,\"code_key\":\"%016llx\","
        "\"layout_key\":\"%016llx\",\"guard_free\":true}",
        (unsigned long long)heap, (unsigned long long)state,
        (unsigned long long)overlays, (unsigned long long)pc_vram_transfer_digest(FNV0),
        pc_vsync_count(), (unsigned long long)code_key(), (unsigned long long)layout_key());
}
#endif
