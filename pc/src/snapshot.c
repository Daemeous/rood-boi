/* Save states: the whole game state at a vsync, written to a file and
 * resumed in a new process (ROOD_SNAPSHOT=path at launch; RPC snapshot).
 *
 * The game is native C, so its state is not one emulator struct:
 *  - the native statics of the game's own units (src/ and the pc/src units
 *    built like them, the SDK layer, GTE, XA): build_boot.py moves their
 *    .data/.bss into the sections rood_state_data / rood_state_bss; the
 *    overlays' statics are their rood_ovl_* sections (overlay_modules.c).
 *    Each is a named region (CHUNK_MEMORY, keyed by name and section, not
 *    by address); there is no PS1 RAM, scratchpad or I/O page to save;
 *  - the texture memory (CHUNK_TEXMEM, state_cells.h): the game's 1024 x 512
 *    texel array is not one of the saved statics; a state holds it as 64 x 16
 *    cells (the texture provider's grid, empty cells absent) and a load hands
 *    it back to its owner (pc_texmem_state_restore), so the file does not
 *    depend on that array existing;
 *  - the software SPU (audio_spu.cpp: the sound driver reads envelopes back);
 *  - the interactive fog's fields (fog_sim.cpp: host state that follows the game);
 *  - not the game's call stack: the game hands control to the host once per
 *    vsync through pc_vsync_boundary (boot_sdk.c's pc_vblank_wait calls it
 *    instead of pc_tick), and a state is taken only where the field waits
 *    (vs_main_phaseFieldWait): its continuation is a field of the state, so
 *    a resume starts the game over on a fresh stack and enters the phase loop
 *    there (pc_snapshot_enter_restored_phase), with the heap, port arena and
 *    stack where the system places them. The title's and a load's moments
 *    outside that wait are refused (PC_SNAPSHOT_NOT_NOW).
 * Host state (window, renderer, lights, editor, settings, RPC, input) is not
 * saved: the new process starts its own, and caches derived from the game
 * (the hardware VRAM target, native room/actor data) rebuild from the
 * restored game state (pc_hw_resync and each subsystem's own change checks).
 * The card files the tests pin are the launcher's (ROOD_CARD1/2): a snapshot is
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
#include "snapshot.h"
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
/* A link's region id for the game image (no saved region's: those are 2 and up, region_id). */
#define IMAGE_REGION 1u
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
/* The game image: its code, read-only data and statics (a link's target, by its offset: IMAGE_REGION). */
static char* image_range(size_t* size)
{
#ifdef _WIN32
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)__ImageBase;
    *size = ((const IMAGE_NT_HEADERS*)(__ImageBase + dos->e_lfanew))->OptionalHeader.SizeOfImage;
    return __ImageBase;
#else
    extern char _end[];
    *size = (size_t)(_end - __executable_start);
    return __executable_start;
#endif
}
/* The owners' pointer fields (snapshot.h PC_SNAPSHOT_POINTERS). */
#ifdef _WIN32
__attribute__((section(".roodptr$a"))) static const pc_snapshot_pointer_field pointer_fields_start[0];
__attribute__((section(".roodptr$z"))) static const pc_snapshot_pointer_field pointer_fields_stop[0];
#define POINTER_FIELDS_START pointer_fields_start
#define POINTER_FIELDS_STOP pointer_fields_stop
#else
extern const pc_snapshot_pointer_field __start_rood_pointer_fields[]; /* (strong: ld defines the bounds of a section only for a */
extern const pc_snapshot_pointer_field __stop_rood_pointer_fields[];  /* strong reference; snapshot.c's own lines make it exist) */
#define POINTER_FIELDS_START __start_rood_pointer_fields
#define POINTER_FIELDS_STOP __stop_rood_pointer_fields
#endif
/* The battle AI's workspace pointers (set when its plans are rebuilt; native_imports.c places them). */
extern void* vs_battle_aiCandidateExclusions __attribute__((weak));
extern void* vs_battle_aiFallbackCandidates __attribute__((weak));
extern void* vs_battle_aiPlanningPassCandidates __attribute__((weak));
PC_SNAPSHOT_POINTERS(vs_battle_aiCandidateExclusions, 1);
PC_SNAPSHOT_POINTERS(vs_battle_aiFallbackCandidates, 1);
PC_SNAPSHOT_POINTERS(vs_battle_aiPlanningPassCandidates, 1);
/* The field's background layout and legacy picture, and the battle's _etmData buffer (native_imports.c places them). */
extern void* vs_field_loadedBackgroundLayout __attribute__((weak));
extern void* vs_field_legacyBackgroundTimBuffer __attribute__((weak));
extern void* _etmData __attribute__((weak));
PC_SNAPSHOT_POINTERS(vs_field_loadedBackgroundLayout, 1);
PC_SNAPSHOT_POINTERS(vs_field_legacyBackgroundTimBuffer, 1);
PC_SNAPSHOT_POINTERS(_etmData, 1);
/* The effects' texture load buffer (vs_effects_updateEffectTextureLoading: a heap block held from a cast's first texture
 * read to its last upload, about a dozen vsyncs of the hold). */
extern void* vs_effects_textureLoadBuffer __attribute__((weak));
PC_SNAPSHOT_POINTERS(vs_effects_textureLoadBuffer, 1);
/* Heap blocks held across vsyncs by a plain pointer (their contents hold no pointer): the camera's move into or out of the
 * first-person view (init_battle_camera_transition.zig, freed when it ends), an orbiting boss's state
 * (alloc_detour_record.zig, held for the fight), and the chest's loot being taken (a place in the room's trigger records). */
extern void* vs_battle_cameraTransition __attribute__((weak));
extern void* vs_battle_aiArenaOrbit __attribute__((weak));
extern void* vs_menu_frameworkLootEntry __attribute__((weak));
PC_SNAPSHOT_POINTERS(vs_battle_cameraTransition, 1);
PC_SNAPSHOT_POINTERS(vs_battle_aiArenaOrbit, 1);
PC_SNAPSHOT_POINTERS(vs_menu_frameworkLootEntry, 1);
/* libgte's matrix stack top (PushMatrix, PopMatrix: a place in its own stack, a saved static). */
extern void* currentMatrix __attribute__((weak));
PC_SNAPSHOT_POINTERS(currentMatrix, 1);
/* snapshot_key.c (build_boot.py, 64 bits): the game's code and state layout. */
extern const unsigned long long pc_snapshot_code_key __attribute__((weak));
extern const unsigned long long pc_snapshot_layout_key __attribute__((weak));
#pragma weak pc_overlay_modules /* absent in builds without the overlays (the studio host) */
#pragma weak pc_overlay_modules_count
extern char* pc_game_stack(size_t* size); /* boot_runtime.c */
extern int pc_heap_commit(size_t bytes);  /* boot_runtime.c: the heap's first `bytes` made usable */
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
static int restore_explicit_field;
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
    field_fresh = !restore_explicit_field;
    restore_explicit_field = 0;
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

static void count_resume_kind(void);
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
    } else if (!advance_game_field(restore_explicit_field ? start_game : NULL, capture_field)) {
        return;
    }

    do {
        if (field_fresh)
            pc_field_begin();
        count_resume_kind();
        pc_field_rpc();
        pc_field_reload();
        pc_field_prepare();
        pc_field_fog();
        pc_field_plugins();
        pc_field_charge_skip();
        pc_window_pace_field();
        /* After the wait (C5 T20-2): what reached the game thread while it waited is in this field's pad snapshot, not the next. */
        pc_window_poll_events();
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
    restore_explicit_field = 0;
    field_fresh = 0;
    return_to_host(host_restore_return);
}
extern uint64_t pc_vram_images_digest(uint64_t seed); /* image_table.c: the texture memory by image name and the unnamed rest, less the cells a primitive drew in */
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
extern void pc_hwc_resync_texmem(const uint16_t* image) __attribute__((weak)); /* hw_cmd.c: the same from a state's texture memory */
extern void pc_hw_forget_timeline(void) __attribute__((weak)); /* gpu_hw.c: what the host held for the frame the game was in */
extern int pc_scene_camera_state_size(void) __attribute__((weak)); /* scene_capture.c: the game camera of the moment (CHUNK_CAMERA) */
extern void pc_scene_camera_state_save(void* out) __attribute__((weak));
extern void pc_scene_camera_state_load(const void* in) __attribute__((weak));
extern void pc_gte_clear_projection_log(void) __attribute__((weak));
extern void pc_photo_state_replaced(void) __attribute__((weak));
extern void pc_ui_state_replaced(void) __attribute__((weak)); /* ui/menu_bridge.c */
extern int pc_camera_stick_file_size(void) __attribute__((weak)); /* camera_stick.c: the view drawn, what it goes on from (CHUNK_VIEW) */
extern void pc_camera_stick_file_save(void* out, unsigned vsync) __attribute__((weak));
extern int pc_camera_stick_file_check(const void* in, char* why, int size) __attribute__((weak));
extern void pc_camera_stick_file_load(const void* in, unsigned vsync) __attribute__((weak));
extern void pc_save_picture_restored(void) __attribute__((weak)); /* save_picture.cpp */
extern void pc_rpc_restored(void) __attribute__((weak));  /* dev_rpc.c: listen, paused */
extern void pc_window_resumed(unsigned vsync) __attribute__((weak)); /* boot_window.c: the fields a booted run had presented */
extern void pc_rpc_set_paused(int value) __attribute__((weak));

#include "field_continuation.h"
extern int vs_main_phaseFieldWait __attribute__((weak));
extern void* pc_field_phase_jump(unsigned*) __attribute__((weak));

#include "snapshot_loot.h"
#include "snapshot_events.h"
#include "event_scripts.h"
#include "snapshot_catalog.h"
#include "snapshot_actor.h"
#include "heap_kinds_walk.h"
#include "snapshot_equipment.h"
#include "snapshot_region_ref.h"
#include "snapshot_navigation.h"
#include "snapshot_audio_layout.h"

#include "snapshot_effect_layout.h"

enum { RESUME_STACK, RESUME_FIELD, RESUME_EFFECTS };

struct snapshot_effect_instance;
struct snapshot_effect_particle;
struct snapshot_effect_package;
extern struct snapshot_effect_instance* vs_effects_primaryInstances __attribute__((weak));
extern struct snapshot_effect_instance* vs_effects_secondaryInstances __attribute__((weak));
extern struct snapshot_effect_instance* vs_effects_currentInstance __attribute__((weak));
extern struct snapshot_effect_particle* vs_effects_particlePool __attribute__((weak));
extern struct snapshot_effect_particle* vs_effects_freeParticles __attribute__((weak));
extern struct snapshot_effect_package* vs_effects_package __attribute__((weak));
extern struct snapshot_effect_package* vs_effects_savedPackage __attribute__((weak));
extern struct snapshot_effect_package vs_effects_actionPackage, vs_effects_secondaryPackage;
#pragma weak vs_effects_actionPackage
#pragma weak vs_effects_secondaryPackage
extern void* vs_battle_pfileBuf __attribute__((weak));
extern int vs_effects_particleCapacity __attribute__((weak));
extern const snapshot_effect_layout pc_snapshot_effect_layout __attribute__((weak));
extern int pc_snapshot_effect_resume_why(const char** why) __attribute__((weak));
extern void* vs_battle_effectRenderers[8] __attribute__((weak));
extern int pc_snapshot_effect_callback_link(void*, int) __attribute__((weak));
extern int pc_snapshot_effect_payload(const void*, int, snapshot_effect_payload_layout*) __attribute__((weak));
extern void* pc_snapshot_vibration_pattern(unsigned) __attribute__((weak));

struct snapshot_gimmick;
extern struct snapshot_gimmick* vs_field_gimmickInstances[SNAPSHOT_ACTOR_SLOTS] __attribute__((weak));

extern void* _shpData __attribute__((weak));
extern void* _wepFileData __attribute__((weak));
extern void* vs_actors_sequenceWorkBuffer __attribute__((weak));
extern void* vs_actors_primarySequenceBuffer __attribute__((weak));

struct snapshot_menu_item;
extern struct snapshot_menu_item* vs_battle_menuItems __attribute__((weak));
/* The menu's block (vs_menu_frameworkOpenGameMenu.zig): its items' subText words are places. */
extern const struct {
    size_t count, size, sub_text;
} pc_snapshot_menu_items_layout __attribute__((weak));
/* The battle's GIM image set (load_gim.zig): three records in one heap block; the first holds the image's buffer. */
extern void* vs_render_gimLayers __attribute__((weak));
extern const struct {
    size_t size, data;
} pc_snapshot_gim_layout __attribute__((weak));
/* The battle's target sphere (vs_battle_initializeSphereState.zig): one heap block; its two target row lists and its
 * labels' limb names are places. */
extern void* vs_battle_targetSphere __attribute__((weak));
extern const struct {
    size_t size, lists[2], labels, label_size, label_count, limb_name;
} pc_snapshot_target_sphere_layout __attribute__((weak));
extern char* vs_battle_stringBuf __attribute__((weak));
extern int* vs_battle_rowTypeBuf __attribute__((weak));
extern unsigned int* _menuBgUnpackedBuf __attribute__((weak));
extern unsigned short* vs_mainMenu_menu12Text __attribute__((weak));
extern void* pc_snapshot_inventory_menu_text(void) __attribute__((weak));
extern void* pc_snapshot_main_menu_list_text(void) __attribute__((weak));
extern void* pc_snapshot_main_menu_sort_text(void) __attribute__((weak));
extern void* pc_snapshot_status_modifier_target(void) __attribute__((weak));
extern unsigned int vs_battle_execMode __attribute__((weak));

extern unsigned int* vs_field_collisionProbeTile __attribute__((weak));
extern unsigned short* vs_field_roomPalettes __attribute__((weak));
extern void* vs_field_roomPrimitiveRangeStart __attribute__((weak));
extern void* vs_field_roomPrimitiveRangeEnd __attribute__((weak));
extern void* vs_field_weatherParticles __attribute__((weak));
extern void* vs_battle_floatingLabels __attribute__((weak));
extern void* vs_battle_placedLabelPositions __attribute__((weak));
extern void* vs_battle_actionState __attribute__((weak));
extern void* vs_event_camera __attribute__((weak));

extern vs_main_HeapHeader heapA __attribute__((weak));
extern vs_main_HeapHeader heapB __attribute__((weak));
extern int _inGame __attribute__((weak));
struct vs_battle_lootListNode;
extern struct vs_battle_lootListNode* _lootListHead __attribute__((weak));
extern struct vs_battle_lootListNode* vs_menu_frameworkLootLists __attribute__((weak));
extern unsigned char* vs_event_threadCursors[] __attribute__((weak));
extern unsigned char* vs_event_subroutineReturnCursor __attribute__((weak));
extern unsigned char vs_event_specialSubroutineScript[PC_EVENT_SUBROUTINE_BYTES] __attribute__((weak));
extern unsigned char* pc_event_scriptBase __attribute__((weak));
extern unsigned char* vs_event_jumpTarget __attribute__((weak));
extern unsigned short* vs_event_dialogStrings __attribute__((weak));
extern unsigned char* vs_event_textBoxFrameStyles[SNAPSHOT_EVENT_SCRIPT_STYLE_FIRST + SNAPSHOT_EVENT_SCRIPT_STYLES] __attribute__((weak));
/* (shapes 0..8: places in the battle overlay's shape table; 9..15 are an event script block's, LINK_EVENT_STYLES) */
PC_SNAPSHOT_POINTERS(vs_event_textBoxFrameStyles[0], SNAPSHOT_EVENT_SCRIPT_STYLE_FIRST);
extern char* vs_event_vibrationPatterns[SNAPSHOT_EVENT_VIBRATION_PATTERNS] __attribute__((weak));
extern void* vs_event_chainedEventBuffer __attribute__((weak));
extern void* _mpdRoomDoorSection __attribute__((weak));
extern void* _mpdClearedSection __attribute__((weak));
extern void* vs_event_scriptBuffer __attribute__((weak));
extern void* vs_event_vibrationPatternBuffer __attribute__((weak));
extern snapshot_event_handler* vs_event_legacySkipHandlerCopy __attribute__((weak));
extern const snapshot_event_handler* pc_snapshot_skip_opcode_handlers(void) __attribute__((weak));
extern vs_main_CdQueueSlot _cdQueue[VS_CD_QUEUE_COUNT] __attribute__((weak));
extern const int pc_asset_count __attribute__((weak));
extern const char* pc_asset_path(int) __attribute__((weak));
struct vs_battle_actor;
extern struct vs_battle_actor* vs_battle_actors[SNAPSHOT_ACTOR_SLOTS] __attribute__((weak));
extern struct vs_battle_actor* vs_battle_characterState __attribute__((weak));
extern struct vs_battle_actor* vs_actors_pendingSpawn __attribute__((weak)); /* (an actor read in for a room's spawn, before it joins the roster) */
extern struct vs_battle_actor* vs_field_pendingRoomObject __attribute__((weak)); /* (a room's object actor, waiting for a data slot) */
extern const snapshot_actor_layout pc_snapshot_actor_layout __attribute__((weak));

struct vs_battle_wepModels;
extern struct vs_battle_wepModels* vs_battle_wepModels[SNAPSHOT_WEAPON_SLOTS] __attribute__((weak));
extern void* vs_battle_commonWepBuffs[SNAPSHOT_COMMON_WEAPON_BUFFERS] __attribute__((weak));
extern const snapshot_weapon_layout pc_snapshot_weapon_layout __attribute__((weak));

extern void pc_frame_book(void** start, size_t* size) __attribute__((weak));
extern int pc_snapshot_draw_book_links(char* image, int (*link)(void*, char*), void* context)
    __attribute__((weak));

typedef struct {
    size_t room_bytes, zone_bytes;
    size_t room_links[24], zone_links[7];
} snapshot_room_layout;

struct snapshot_room;
struct snapshot_zone;
extern struct snapshot_room vs_battle_roomData __attribute__((weak));
extern struct snapshot_zone _zoneContext __attribute__((weak));
extern const snapshot_room_layout pc_snapshot_room_layout __attribute__((weak));

struct snapshot_draw_scratch;
extern struct snapshot_draw_scratch vs_scratch __attribute__((weak));
extern void* vs_render_legacyOrderingTables[2] __attribute__((weak));
extern void* vs_render_legacyPrimitiveBuffers[2] __attribute__((weak));
extern void* vs_render_legacyCurrentOrderingTable __attribute__((weak));

#define ACTOR_MODEL_ROOTS 17
#define SHARED_SEQUENCE_BANKS 4
#define SHARED_SEQUENCE_STREAMS 16

struct snapshot_actor_model_record;
extern struct snapshot_actor_model_record* vs_actors_actorRecords[ACTOR_MODEL_ROOTS] __attribute__((weak));
extern void* vs_actors_sharedSequenceData[] __attribute__((weak));
extern char* vs_actors_sharedSequenceAnimationData[SHARED_SEQUENCE_BANKS][SHARED_SEQUENCE_STREAMS]
    __attribute__((weak));
extern void* vs_content_legacySequenceFileBuffer __attribute__((weak));

struct snapshot_nav;
struct snapshot_ai_record;
struct snapshot_ai_grid;

extern struct snapshot_nav vs_nav __attribute__((weak));
extern struct snapshot_ai_record* vs_battle_aiActorAiStates[] __attribute__((weak));
extern struct snapshot_ai_grid* vs_battle_aiRoomAiState __attribute__((weak));
extern unsigned short (*vs_battle_aiTileFlagMap)[32] __attribute__((weak));
extern unsigned short (*vs_battle_roomNavigationFloorHeights)[32] __attribute__((weak));
extern unsigned char* vs_battle_roomExitLinks __attribute__((weak));
extern unsigned short (*vs_battle_roomNavigationPatrolRoutes)[8] __attribute__((weak));
extern unsigned short* vs_battle_roomNavigationWaypoints __attribute__((weak));
extern unsigned short* vs_battle_roomNavigationRouteGates __attribute__((weak));
extern unsigned char* vs_battle_roomNavigationSettings __attribute__((weak));
extern unsigned char* vs_battle_roomNavigationOccupancy __attribute__((weak));
extern void* vs_battle_aiPlanningWorkspace __attribute__((weak));
extern void* vs_battle_aiPlanningStatsSnapshot __attribute__((weak));
extern const snapshot_ai_layout pc_snapshot_ai_layout __attribute__((weak));
#define SNAPSHOT_STANDARD_AI_CALLBACKS 10
typedef int (*snapshot_ai_callback)(void*);
extern const snapshot_ai_callback vs_battle_aiDecisionCallbacks[SNAPSHOT_STANDARD_AI_CALLBACKS] __attribute__((weak));
extern void* pc_snapshot_ai_boss_callback(void) __attribute__((weak));

typedef struct {
    size_t bytes, bitmap;
    size_t absent[5];
} snapshot_navigation_layout;
extern const snapshot_navigation_layout pc_snapshot_nav_layout __attribute__((weak));

typedef struct {
    size_t count, bytes;
    size_t script_links[2];
    size_t first_script, object_count, object_bytes;
    size_t object_links[2];
} snapshot_room_effect_layout;

struct snapshot_room_effect_slot;
extern struct snapshot_room_effect_slot vs_field_roomEffectInstances __attribute__((weak));
extern const snapshot_room_effect_layout pc_snapshot_room_effect_layout __attribute__((weak));

struct snapshot_sound_channel;
extern struct snapshot_sound_channel g_ActiveMusicChannels __attribute__((weak));
extern struct snapshot_sound_channel vs_audio_seqSavedMusicChannels __attribute__((weak));
extern struct snapshot_sound_channel vs_audio_soundEffectsChannels __attribute__((weak));
extern const snapshot_channel_layout pc_snapshot_channel_layout __attribute__((weak));

struct snapshot_sound_config;
struct snapshot_sound_files;
extern struct snapshot_sound_config vs_audio_seqPrimaryMusicConfig __attribute__((weak));
extern struct snapshot_sound_config g_PushedMusicConfig __attribute__((weak));
extern struct snapshot_sound_files vs_main_soundData __attribute__((weak));
extern const snapshot_sound_file_layout pc_snapshot_sound_file_layout __attribute__((weak));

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
    /* the game heap's arena: its current capacity (vs_main_heapCapacity, game state), rounded to a page */
    out[n++] = (range) { (char*)(uintptr_t)ROOD_HEAP_BASE, (snapshot_heap_capacity() + 0xFFFu) & ~(size_t)0xFFFu, "heap", "" };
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
    LINK_CD_QUEUE, LINK_ACTOR_ROSTER, LINK_PLAYER, LINK_PENDING_SPAWN, LINK_PENDING_OBJECT,
    LINK_EVENT_SCRIPT, LINK_EVENT_VIBRATION, LINK_EVENT_SKIP,
    LINK_EVENT_THREADS, LINK_EVENT_RETURN, LINK_EVENT_CHAINED, LINK_EVENT_DOORS, LINK_EVENT_CLEARED,
    LINK_EVENT_BASE, LINK_EVENT_JUMP, LINK_EVENT_DIALOG, LINK_EVENT_STYLES, LINK_EVENT_PATTERNS,
    LINK_WEAPONS, LINK_WEAPON_BUFFERS,
    LINK_DRAW_BOOK,
    LINK_ROOM, LINK_ZONE,
    LINK_DRAW_SCRATCH, LINK_DRAW_ORDERING, LINK_DRAW_PRIMITIVES, LINK_DRAW_CURRENT,
    LINK_MODEL_ROOTS, LINK_SEQUENCE_BANKS, LINK_SEQUENCE_STREAMS, LINK_SEQUENCE_FILE,
    LINK_NAV, LINK_AI_STATES, LINK_AI_GRID, LINK_AI_CELLS, LINK_AI_HEIGHTS, LINK_AI_EXITS,
    LINK_AI_PATROL, LINK_AI_WAYPOINTS, LINK_AI_ROUTE_GATES, LINK_AI_OPTIONS, LINK_AI_OCCUPANCY,
    LINK_AI_PLAN, LINK_AI_PLAN_STATS,
    LINK_ROOM_EFFECTS,
    LINK_MUSIC_CHANNELS, LINK_SAVED_MUSIC_CHANNELS, LINK_SOUND_EFFECT_CHANNELS,
    LINK_FIELD_COLLISION_TILE,
    LINK_FIELD_PALETTES,
    LINK_FIELD_PRIMITIVES_START,
    LINK_FIELD_PRIMITIVES_END,
    LINK_FIELD_WEATHER,
    LINK_FIELD_FLOATING_LABELS,
    LINK_FIELD_PLACED_LABELS,
    LINK_FIELD_ACTION_STATE,
    LINK_EVENT_CAMERA,
    LINK_MUSIC_CONFIG, LINK_SAVED_MUSIC_CONFIG, LINK_SOUND_FILES,
    LINK_FIELD_CONTINUATION, LINK_FIELD_PHASE_JUMP,
    LINK_MODEL_SHP_FILE, LINK_MODEL_WEP_FILE, LINK_SEQUENCE_WORK, LINK_SEQUENCE_PRIMARY,
    LINK_GIMMICK_MODELS,
    LINK_FX_PRIMARY,
    LINK_FX_SECONDARY,
    LINK_FX_CURRENT,
    LINK_FX_POOL,
    LINK_FX_FREE,
    LINK_FX_PACKAGE,
    LINK_FX_SAVED_PACKAGE,
    LINK_FX_FILE,
    LINK_FX_CAPACITY,
    LINK_FX_PRIMARY_PACKAGE, LINK_FX_SECONDARY_PACKAGE,
    LINK_FX_VIBRATION_PAD0, LINK_FX_VIBRATION_PAD1, LINK_FX_RENDERERS,
    LINK_MENU_ITEMS, LINK_MENU_STRINGS, LINK_MENU_ROW_TYPES, LINK_MENU_BACKGROUND,
    LINK_MENU_ITEM_HELP, LINK_MENU_INVENTORY_TEXT, LINK_MENU_LIST_TEXT, LINK_MENU_SORT_TEXT,
    LINK_STATUS_MODIFIER_TARGET, LINK_BATTLE_EXEC_MODE, LINK_GIM_LAYERS, LINK_TARGET_SPHERE,
    LINK_COUNT
};

typedef struct {
    int region;
    size_t offset, bytes;
} link_location;

typedef struct {
    uintptr_t address;
    size_t size;
} link_field;

/* Each link field's object: its address and size (0 when the build or the state has none). */
static void link_field_table(link_field* out)
{
    void* book = NULL;
    size_t book_bytes = 0;
    if (pc_frame_book)
        pc_frame_book(&book, &book_bytes);
    unsigned jump_bytes = 0;
    void* phase_jump = pc_field_phase_jump ? pc_field_phase_jump(&jump_bytes) : NULL;
    size_t channel_bytes = &pc_snapshot_channel_layout ? pc_snapshot_channel_layout.bytes : 0;
    const link_field fields[LINK_COUNT] = {
        [LINK_HEAP] = { ROOD_HEAP_BASE, snapshot_heap_capacity() },
        [LINK_HEAP_HEAD] = { (uintptr_t)&heapA, sizeof(heapA) },
        [LINK_EMPTY_HEAD] = { (uintptr_t)&heapB, sizeof(heapB) },
        [LINK_IN_GAME] = { (uintptr_t)&_inGame, sizeof(_inGame) },
        [LINK_LOOT_HEAD] = { (uintptr_t)&_lootListHead, sizeof(_lootListHead) },
        [LINK_LOOT_MENU] = { (uintptr_t)&vs_menu_frameworkLootLists, sizeof(vs_menu_frameworkLootLists) },
        [LINK_EVENT_SCRIPT] = { (uintptr_t)&vs_event_scriptBuffer, sizeof(vs_event_scriptBuffer) },
        [LINK_EVENT_VIBRATION] = { (uintptr_t)&vs_event_vibrationPatternBuffer, sizeof(vs_event_vibrationPatternBuffer) },
        [LINK_EVENT_SKIP] = { (uintptr_t)&vs_event_legacySkipHandlerCopy, sizeof(vs_event_legacySkipHandlerCopy) },
        [LINK_EVENT_THREADS] = { (uintptr_t)vs_event_threadCursors,
            SNAPSHOT_EVENT_THREADS * sizeof(*vs_event_threadCursors) },
        [LINK_EVENT_RETURN] = { (uintptr_t)&vs_event_subroutineReturnCursor,
            sizeof(vs_event_subroutineReturnCursor) },
        [LINK_EVENT_BASE] = { (uintptr_t)&pc_event_scriptBase, sizeof(pc_event_scriptBase) },
        [LINK_EVENT_JUMP] = { (uintptr_t)&vs_event_jumpTarget, sizeof(vs_event_jumpTarget) },
        [LINK_EVENT_DIALOG] = { (uintptr_t)&vs_event_dialogStrings, sizeof(vs_event_dialogStrings) },
        [LINK_EVENT_STYLES] = { vs_event_textBoxFrameStyles ?
                (uintptr_t)vs_event_textBoxFrameStyles + SNAPSHOT_EVENT_SCRIPT_STYLE_FIRST * sizeof(void*) : 0,
            SNAPSHOT_EVENT_SCRIPT_STYLES * sizeof(void*) },
        [LINK_EVENT_PATTERNS] = { (uintptr_t)vs_event_vibrationPatterns,
            SNAPSHOT_EVENT_VIBRATION_PATTERNS * sizeof(*vs_event_vibrationPatterns) },
        [LINK_EVENT_CHAINED] = { (uintptr_t)&vs_event_chainedEventBuffer, sizeof(vs_event_chainedEventBuffer) },
        [LINK_EVENT_DOORS] = { (uintptr_t)&_mpdRoomDoorSection, sizeof(_mpdRoomDoorSection) },
        [LINK_EVENT_CLEARED] = { (uintptr_t)&_mpdClearedSection, sizeof(_mpdClearedSection) },
        [LINK_WEAPONS] = { (uintptr_t)vs_battle_wepModels, sizeof(vs_battle_wepModels) },
        [LINK_WEAPON_BUFFERS] = { (uintptr_t)vs_battle_commonWepBuffs, sizeof(vs_battle_commonWepBuffs) },
        [LINK_DRAW_BOOK] = { (uintptr_t)book, book_bytes },
        [LINK_ROOM] = { (uintptr_t)&vs_battle_roomData,
            &pc_snapshot_room_layout ? pc_snapshot_room_layout.room_bytes : 0 },
        [LINK_ZONE] = { (uintptr_t)&_zoneContext,
            &pc_snapshot_room_layout ? pc_snapshot_room_layout.zone_bytes : 0 },
        [LINK_DRAW_SCRATCH] = { (uintptr_t)&vs_scratch, 4 * sizeof(void*) },
        [LINK_DRAW_ORDERING] = { (uintptr_t)vs_render_legacyOrderingTables, sizeof(vs_render_legacyOrderingTables) },
        [LINK_DRAW_PRIMITIVES] = { (uintptr_t)vs_render_legacyPrimitiveBuffers, sizeof(vs_render_legacyPrimitiveBuffers) },
        [LINK_DRAW_CURRENT] = { (uintptr_t)&vs_render_legacyCurrentOrderingTable,
            sizeof(vs_render_legacyCurrentOrderingTable) },
        [LINK_MODEL_ROOTS] = { (uintptr_t)vs_actors_actorRecords, sizeof(vs_actors_actorRecords) },
        [LINK_SEQUENCE_BANKS] = { (uintptr_t)vs_actors_sharedSequenceData, SHARED_SEQUENCE_BANKS * sizeof(void*) },
        [LINK_SEQUENCE_STREAMS] = { (uintptr_t)vs_actors_sharedSequenceAnimationData,
            sizeof(vs_actors_sharedSequenceAnimationData) },
        [LINK_SEQUENCE_FILE] = { (uintptr_t)&vs_content_legacySequenceFileBuffer,
            sizeof(vs_content_legacySequenceFileBuffer) },
        [LINK_NAV] = { (uintptr_t)&vs_nav, &pc_snapshot_nav_layout ? pc_snapshot_nav_layout.bytes : 0 },
        [LINK_AI_STATES] = { (uintptr_t)vs_battle_aiActorAiStates,
            SNAPSHOT_AI_ACTOR_SLOTS * sizeof(*vs_battle_aiActorAiStates) },
        [LINK_AI_GRID] = { (uintptr_t)&vs_battle_aiRoomAiState, sizeof(vs_battle_aiRoomAiState) },
        [LINK_AI_CELLS] = { (uintptr_t)&vs_battle_aiTileFlagMap, sizeof(vs_battle_aiTileFlagMap) },
        [LINK_AI_HEIGHTS] = { (uintptr_t)&vs_battle_roomNavigationFloorHeights, sizeof(vs_battle_roomNavigationFloorHeights) },
        [LINK_AI_EXITS] = { (uintptr_t)&vs_battle_roomExitLinks, sizeof(vs_battle_roomExitLinks) },
        [LINK_AI_PATROL] = { (uintptr_t)&vs_battle_roomNavigationPatrolRoutes, sizeof(vs_battle_roomNavigationPatrolRoutes) },
        [LINK_AI_WAYPOINTS] = { (uintptr_t)&vs_battle_roomNavigationWaypoints, sizeof(vs_battle_roomNavigationWaypoints) },
        [LINK_AI_ROUTE_GATES] = { (uintptr_t)&vs_battle_roomNavigationRouteGates, sizeof(vs_battle_roomNavigationRouteGates) },
        [LINK_AI_OPTIONS] = { (uintptr_t)&vs_battle_roomNavigationSettings, sizeof(vs_battle_roomNavigationSettings) },
        [LINK_AI_OCCUPANCY] = { (uintptr_t)&vs_battle_roomNavigationOccupancy, sizeof(vs_battle_roomNavigationOccupancy) },
        [LINK_AI_PLAN] = { (uintptr_t)&vs_battle_aiPlanningWorkspace, sizeof(vs_battle_aiPlanningWorkspace) },
        [LINK_AI_PLAN_STATS] = { (uintptr_t)&vs_battle_aiPlanningStatsSnapshot, sizeof(vs_battle_aiPlanningStatsSnapshot) },
        [LINK_ROOM_EFFECTS] = { (uintptr_t)&vs_field_roomEffectInstances,
            &pc_snapshot_room_effect_layout ?
                pc_snapshot_room_effect_layout.count * pc_snapshot_room_effect_layout.bytes : 0 },
        [LINK_MUSIC_CHANNELS] = { (uintptr_t)&g_ActiveMusicChannels,
            channel_bytes * SNAPSHOT_MUSIC_CHANNELS },
        [LINK_SAVED_MUSIC_CHANNELS] = { (uintptr_t)&vs_audio_seqSavedMusicChannels,
            channel_bytes * SNAPSHOT_MUSIC_CHANNELS },
        [LINK_SOUND_EFFECT_CHANNELS] = { (uintptr_t)&vs_audio_soundEffectsChannels,
            channel_bytes * SNAPSHOT_SOUND_EFFECT_CHANNELS },
        [LINK_FIELD_COLLISION_TILE] = { (uintptr_t)&vs_field_collisionProbeTile, sizeof(vs_field_collisionProbeTile) },
        [LINK_FIELD_PALETTES] = { (uintptr_t)&vs_field_roomPalettes, sizeof(vs_field_roomPalettes) },
        [LINK_FIELD_PRIMITIVES_START] = { (uintptr_t)&vs_field_roomPrimitiveRangeStart, sizeof(vs_field_roomPrimitiveRangeStart) },
        [LINK_FIELD_PRIMITIVES_END] = { (uintptr_t)&vs_field_roomPrimitiveRangeEnd, sizeof(vs_field_roomPrimitiveRangeEnd) },
        [LINK_FIELD_WEATHER] = { (uintptr_t)&vs_field_weatherParticles, sizeof(vs_field_weatherParticles) },
        [LINK_FIELD_FLOATING_LABELS] = { (uintptr_t)&vs_battle_floatingLabels, sizeof(vs_battle_floatingLabels) },
        [LINK_FIELD_PLACED_LABELS] = { (uintptr_t)&vs_battle_placedLabelPositions, sizeof(vs_battle_placedLabelPositions) },
        [LINK_FIELD_ACTION_STATE] = { (uintptr_t)&vs_battle_actionState, sizeof(vs_battle_actionState) },
        [LINK_EVENT_CAMERA] = { (uintptr_t)&vs_event_camera, sizeof(vs_event_camera) },
        [LINK_MUSIC_CONFIG] = { (uintptr_t)&vs_audio_seqPrimaryMusicConfig,
            &pc_snapshot_sound_file_layout ? pc_snapshot_sound_file_layout.config_bytes : 0 },
        [LINK_SAVED_MUSIC_CONFIG] = { (uintptr_t)&g_PushedMusicConfig,
            &pc_snapshot_sound_file_layout ? pc_snapshot_sound_file_layout.config_bytes : 0 },
        [LINK_SOUND_FILES] = { (uintptr_t)&vs_main_soundData,
            &pc_snapshot_sound_file_layout ? pc_snapshot_sound_file_layout.file_bytes : 0 },
        [LINK_MODEL_SHP_FILE] = { (uintptr_t)&_shpData, sizeof(_shpData) },
        [LINK_MODEL_WEP_FILE] = { (uintptr_t)&_wepFileData, sizeof(_wepFileData) },
        [LINK_SEQUENCE_WORK] = { (uintptr_t)&vs_actors_sequenceWorkBuffer, sizeof(vs_actors_sequenceWorkBuffer) },
        [LINK_SEQUENCE_PRIMARY] = { (uintptr_t)&vs_actors_primarySequenceBuffer, sizeof(vs_actors_primarySequenceBuffer) },
        [LINK_GIMMICK_MODELS] = { (uintptr_t)vs_field_gimmickInstances, sizeof(vs_field_gimmickInstances) },
        [LINK_FX_PRIMARY] = { (uintptr_t)&vs_effects_primaryInstances, sizeof(vs_effects_primaryInstances) },
        [LINK_FX_SECONDARY] = { (uintptr_t)&vs_effects_secondaryInstances, sizeof(vs_effects_secondaryInstances) },
        [LINK_FX_CURRENT] = { (uintptr_t)&vs_effects_currentInstance, sizeof(vs_effects_currentInstance) },
        [LINK_FX_POOL] = { (uintptr_t)&vs_effects_particlePool, sizeof(vs_effects_particlePool) },
        [LINK_FX_FREE] = { (uintptr_t)&vs_effects_freeParticles, sizeof(vs_effects_freeParticles) },
        [LINK_FX_PACKAGE] = { (uintptr_t)&vs_effects_package, sizeof(vs_effects_package) },
        [LINK_FX_SAVED_PACKAGE] = { (uintptr_t)&vs_effects_savedPackage, sizeof(vs_effects_savedPackage) },
        [LINK_FX_FILE] = { (uintptr_t)&vs_battle_pfileBuf, sizeof(vs_battle_pfileBuf) },
        [LINK_FX_CAPACITY] = { (uintptr_t)&vs_effects_particleCapacity, sizeof(vs_effects_particleCapacity) },
        [LINK_FX_PRIMARY_PACKAGE] = { (uintptr_t)&vs_effects_actionPackage,
            &pc_snapshot_effect_layout ? pc_snapshot_effect_layout.package_bytes : 0 },
        [LINK_FX_SECONDARY_PACKAGE] = { (uintptr_t)&vs_effects_secondaryPackage,
            &pc_snapshot_effect_layout ? pc_snapshot_effect_layout.package_bytes : 0 },
        [LINK_FX_RENDERERS] = { (uintptr_t)&vs_battle_effectRenderers, sizeof(vs_battle_effectRenderers) },
        [LINK_FX_VIBRATION_PAD0] = { pc_snapshot_vibration_pattern ?
            (uintptr_t)pc_snapshot_vibration_pattern(0) : 0, sizeof(void*) },
        [LINK_FX_VIBRATION_PAD1] = { pc_snapshot_vibration_pattern ?
            (uintptr_t)pc_snapshot_vibration_pattern(1) : 0, sizeof(void*) },
        [LINK_MENU_ITEMS] = { (uintptr_t)&vs_battle_menuItems, sizeof(vs_battle_menuItems) },
        [LINK_MENU_STRINGS] = { (uintptr_t)&vs_battle_stringBuf, sizeof(vs_battle_stringBuf) },
        [LINK_MENU_ROW_TYPES] = { (uintptr_t)&vs_battle_rowTypeBuf, sizeof(vs_battle_rowTypeBuf) },
        [LINK_STATUS_MODIFIER_TARGET] = { pc_snapshot_status_modifier_target ?
            (uintptr_t)pc_snapshot_status_modifier_target() : 0, sizeof(void*) },
        [LINK_BATTLE_EXEC_MODE] = { (uintptr_t)&vs_battle_execMode, sizeof(vs_battle_execMode) },
        [LINK_GIM_LAYERS] = { (uintptr_t)&vs_render_gimLayers, sizeof(vs_render_gimLayers) },
        [LINK_TARGET_SPHERE] = { (uintptr_t)&vs_battle_targetSphere, sizeof(vs_battle_targetSphere) },
        [LINK_MENU_BACKGROUND] = { (uintptr_t)&_menuBgUnpackedBuf, sizeof(_menuBgUnpackedBuf) },
        [LINK_MENU_ITEM_HELP] = { (uintptr_t)&vs_mainMenu_menu12Text, sizeof(vs_mainMenu_menu12Text) },
        [LINK_MENU_INVENTORY_TEXT] = { pc_snapshot_inventory_menu_text ?
            (uintptr_t)pc_snapshot_inventory_menu_text() : 0, sizeof(void*) },
        [LINK_MENU_LIST_TEXT] = { pc_snapshot_main_menu_list_text ?
            (uintptr_t)pc_snapshot_main_menu_list_text() : 0, sizeof(void*) },
        [LINK_MENU_SORT_TEXT] = { pc_snapshot_main_menu_sort_text ?
            (uintptr_t)pc_snapshot_main_menu_sort_text() : 0, sizeof(void*) },
        [LINK_FIELD_CONTINUATION] = { (uintptr_t)&vs_main_phaseFieldWait, sizeof(vs_main_phaseFieldWait) },
        [LINK_FIELD_PHASE_JUMP] = { (uintptr_t)phase_jump, jump_bytes },
        [LINK_CD_QUEUE] = { (uintptr_t)_cdQueue, sizeof(_cdQueue) },
        [LINK_ACTOR_ROSTER] = { (uintptr_t)vs_battle_actors, sizeof(vs_battle_actors) },
        [LINK_PLAYER] = { (uintptr_t)&vs_battle_characterState, sizeof(vs_battle_characterState) },
        [LINK_PENDING_SPAWN] = { (uintptr_t)&vs_actors_pendingSpawn, sizeof(vs_actors_pendingSpawn) },
        [LINK_PENDING_OBJECT] = { (uintptr_t)&vs_field_pendingRoomObject, sizeof(vs_field_pendingRoomObject) },
    };
    memcpy(out, fields, sizeof fields);
}

static void link_locations(const range* ranges, int count, link_location* out)
{
    link_field fields[LINK_COUNT];
    link_field_table(fields);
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
                out[f] = (link_location) { i, offset, fields[f].size };
                break;
            }
        }
    }
}

/* A restarted heap's scrub (pc_snapshot_heap_restarted, scrub_old_heap): the codec's walk of a state taken now, each
 * link it reads shown to scrub_take (its place in the live state found from the image's). */
typedef struct {
    char** images;
    const range* r;
    int n;
    int restart;      /* every heap place a link holds is taken (a restart's view: nothing lives in the heap); else only
                       * those that would not encode are */
    int write;        /* (with restart) the heap was just started over: a taken link is set to its owner's mark for none in
                       * the live state; else nothing live changes */
    size_t stale;     /* links found holding such a place */
    uintptr_t absent; /* the word a scrubbed link is set to: its owner's mark for none (0 but for a few) */
    size_t refusals;  /* the families that refused (the walk goes on past each: scrub_refused) */
    const char* first_refusal;
} scrub_state;
static _Thread_local scrub_state* scrub;

/* A link the walk reads (refused 0) or could not encode (refused 1), at `field` in the image: taken (1, read as none
 * and, after a restart, set to its owner's mark in the live state) when its live word is a place in the heap's
 * reservation that is gone. */
static int scrub_take(char* field, int refused)
{
    if (!refused && !scrub->restart)
        return 0;
    for (int i = 0; i < scrub->n; i++) {
        char* image = scrub->images[i];
        if (!image || field < image || field + sizeof(uintptr_t) > image + scrub->r[i].size)
            continue;
        char* live = scrub->r[i].start + (field - image);
        uintptr_t value;
        memcpy(&value, live, sizeof value);
        if (value < ROOD_HEAP_BASE || value - ROOD_HEAP_BASE >= ROOD_HEAP_RESERVE)
            return 0; /* (not a heap place: read as it is, or a refusal of another kind, the save's to report) */
        ++scrub->stale;
        if (scrub->write)
            memcpy(live, &scrub->absent, sizeof scrub->absent);
        const uintptr_t none = 0;
        memcpy(field, &none, sizeof none);
        return 1;
    }
    return 0;
}
static int scrub_payload(char* field, int refused) { return scrub_take(field, refused); }

/* A family's refusal (memory_links, heap_objects): a save's answer; a scrub's walk notes it and goes on to the next
 * family, so that one refusal leaves no owner after it unchecked. (A missing root or a broken allocator list is still
 * an answer: nothing past it can be read.) */
static void scrub_refused(const char* why)
{
    if (!scrub->refusals++)
        scrub->first_refusal = why;
}
#define REFUSE(why)                    \
    do {                               \
        const char* refusal_ = (why);  \
        if (!scrub)                    \
            return refusal_;           \
        scrub_refused(refusal_);       \
    } while (0)

typedef enum { SCRUB_COUNT, SCRUB_PREVIEW, SCRUB_RESTART } scrub_mode;
static size_t scrub_old_heap(scrub_mode mode, int* complete);

/* vs_main_initHeap started the heap over: every place in it is gone, those past the new capacity too (a grown heap
 * shrinks back). Every link the codec knows that still names one is set to its owner's mark for none (0 but for the
 * navigation's sections): the codec's own walk finds them (scrub_old_heap), the same tables a save encodes from, so an
 * owner the codec learns is covered without a list here. A pointer to static data is left as it is; a word that may hold
 * an id (PC_SNAPSHOT_ID_OR_POINTER) is its owner's to rewrite. Their owners set each again before reading it: INITBTL
 * and the room load set the field's, the battle's and the sound's; the menus set theirs when they open; MENU7 loads the
 * card data when its screen opens. The title's card screen is never shut down before INITBTL starts the heap over, and
 * a Game Over or a soft reset leaves the field's, the battle's, the menus' and the sound's links set. A soft reset with
 * the heap grown, then the title, Continue and New Game, run with these words poisoned instead of cleared without a
 * fault (snapshot_stale_slots_smoke's path); snapshot_stale_links_smoke checks none is left. */
extern void pc_frame_heap_restarted(uintptr_t lo, uintptr_t hi) __attribute__((weak)); /* draw_items.c */
void pc_snapshot_heap_restarted(void)
{
    /* (the frame's draw book is this frame's, kept consistent by its owner: its places in the old heap go together) */
    if (pc_frame_heap_restarted)
        pc_frame_heap_restarted(ROOD_HEAP_BASE, ROOD_HEAP_BASE + ROOD_HEAP_RESERVE);
    int complete = 0, after = 0;
    const size_t cleared = scrub_old_heap(SCRUB_RESTART, &complete);
    const size_t left = scrub_old_heap(SCRUB_PREVIEW, &after);
    fprintf(stderr, "[snapshot] heap started over: %zu links into the old heap cleared, %zu left\n", cleared, left);
    if (!complete || !after)
        fprintf(stderr, "[snapshot] heap started over: the codec's walk stopped short (the refusal above), the links past it"
                        " not checked\n");
}

extern const snapshot_loot_layout pc_snapshot_loot_layout __attribute__((weak));

static int allocator_links(char** fields, int encode)
{
    size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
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
    if (pc_snapshot_skip_opcode_handlers) {
        if (!fields[LINK_EVENT_SCRIPT] || !fields[LINK_EVENT_VIBRATION] ||
            !fields[LINK_EVENT_SKIP] || !fields[LINK_IN_GAME])
            return "missing battle event buffers";
        if (!snapshot_event_buffers(fields[LINK_HEAP], fields[LINK_HEAP_HEAD],
                fields[LINK_EVENT_SCRIPT], fields[LINK_EVENT_VIBRATION], fields[LINK_EVENT_SKIP],
                ROOD_HEAP_BASE, pc_snapshot_skip_opcode_handlers(), active, encode))
            REFUSE("invalid battle event buffer links");
    }
    if (&_lootListHead && &vs_menu_frameworkLootLists && &pc_snapshot_loot_layout) {
        if (!fields[LINK_LOOT_HEAD] || !fields[LINK_LOOT_MENU] || !fields[LINK_IN_GAME])
            return "missing battle loot roots";
        if (!snapshot_loot_list(fields[LINK_HEAP], fields[LINK_HEAP_HEAD],
                fields[LINK_LOOT_HEAD], fields[LINK_LOOT_MENU], ROOD_HEAP_BASE,
                pc_snapshot_loot_layout, active, encode))
            REFUSE("invalid battle loot links");
    }
    if (vs_battle_actors && &vs_battle_characterState && &pc_snapshot_actor_layout) {
        if (!fields[LINK_ACTOR_ROSTER] || !fields[LINK_PLAYER] || !fields[LINK_PENDING_SPAWN] || !fields[LINK_PENDING_OBJECT] ||
            !fields[LINK_IN_GAME])
            return "missing battle actor roots";
        if (!snapshot_actor_links(fields[LINK_HEAP], fields[LINK_HEAP_HEAD],
                fields[LINK_ACTOR_ROSTER], fields[LINK_PLAYER], fields[LINK_PENDING_SPAWN], fields[LINK_PENDING_OBJECT], ROOD_HEAP_BASE,
                pc_snapshot_actor_layout, active, encode))
            REFUSE("invalid battle actor links");
    }
    if (&pc_snapshot_weapon_layout) {
        if (!fields[LINK_WEAPONS] || !fields[LINK_WEAPON_BUFFERS] || !fields[LINK_IN_GAME])
            return "missing equipment model roots";
        size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
        if (!snapshot_weapon_models(fields[LINK_HEAP], fields[LINK_HEAP_HEAD], fields[LINK_WEAPONS],
                fields[LINK_WEAPON_BUFFERS], ROOD_HEAP_BASE, units,
                pc_snapshot_weapon_layout, active, encode))
            REFUSE("invalid equipment model links");
    }
    return NULL;
}

typedef struct {
    snapshot_region_ref refs[MAX_RANGES + 1]; /* the saved regions, then the image (IMAGE_REGION) */
    size_t count;
    int encode;
    size_t refused_offset;   /* named_object_links' last refusal: the field's offset in its object */
    uintptr_t refused_value; /* (and the word it held) */
} named_link_context;

static int named_memory_link(void* context, char* field)
{
    named_link_context* links = context;
    uintptr_t value;
    if (scrub && scrub_take(field, 0))
        return 1;
    memcpy(&value, field, sizeof value);
    if (snapshot_region_pointer(field, links->refs, links->count, links->encode))
        return 1;
    if (scrub && scrub_take(field, 1))
        return 1;
    links->refused_value = value;
    return 0;
}

static int named_object_links(char* image, const size_t* offsets, size_t count,
    named_link_context* links)
{
    if (!image)
        return 0;
    for (size_t i = 0; i < count; i++)
        if (!named_memory_link(links, image + offsets[i])) {
            links->refused_offset = offsets[i];
            return 0;
        }
    return 1;
}

static int named_pointer_array(char* image, size_t count, named_link_context* links)
{
    if (!image)
        return 0;
    for (size_t i = 0; i < count; i++)
        if (!named_memory_link(links, image + i * sizeof(uintptr_t)))
            return 0;
    return 1;
}

/* Shared animation rows are terminated by UINTPTR_MAX. The inactive tail
 * can retain older stream pointers; the interpreter only uses this row up
 * to its sentinel. All stored positions in the row are saved. */
static int animation_stream_links(char* image, named_link_context* links)
{
    if (!image)
        return 0;
    for (size_t i = 0; i < SHARED_SEQUENCE_BANKS * SHARED_SEQUENCE_STREAMS; i++) {
        char* field = image + i * sizeof(uintptr_t);
        uintptr_t value;
        memcpy(&value, field, sizeof value);
        if (value != UINTPTR_MAX && !named_memory_link(links, field))
            return 0;
    }
    return 1;
}

static int render_buffer_links(char** fields, named_link_context* links)
{
    const struct {
        int location;
        size_t count;
    } roots[] = {
        { LINK_DRAW_SCRATCH, 4 },
        { LINK_DRAW_ORDERING, sizeof(vs_render_legacyOrderingTables) / sizeof(void*) },
        { LINK_DRAW_PRIMITIVES, sizeof(vs_render_legacyPrimitiveBuffers) / sizeof(void*) },
        { LINK_DRAW_CURRENT, 1 },
    };
    for (size_t i = 0; i < sizeof roots / sizeof *roots; i++)
        if (!named_pointer_array(fields[roots[i].location], roots[i].count, links))
            return 0;
    return 1;
}

/* Dispatch IDs 1 through 10 use the original decision table order.
 * The orbiting boss uses its own entry beyond that table. */
static int ai_callback_link(void* opaque, char* field)
{
    const named_link_context* links = opaque;
    uintptr_t value;
    memcpy(&value, field, sizeof value);
    if (!value)
        return 1;
    const unsigned boss_id = SNAPSHOT_STANDARD_AI_CALLBACKS + 1;
    if (!vs_battle_aiDecisionCallbacks || !pc_snapshot_ai_boss_callback)
        return 0;
    if (links->encode) {
        uintptr_t id = 0;
        for (unsigned i = 0; i < SNAPSHOT_STANDARD_AI_CALLBACKS; i++)
            if (value == (uintptr_t)vs_battle_aiDecisionCallbacks[i]) {
                id = i + 1;
                break;
            }
        if (!id && value == (uintptr_t)pc_snapshot_ai_boss_callback())
            id = boss_id;
        if (!id)
            return 0;
        value = id;
    } else {
        if (value > boss_id)
            return 0;
        value = value == boss_id ? (uintptr_t)pc_snapshot_ai_boss_callback() :
            (uintptr_t)vs_battle_aiDecisionCallbacks[value - 1];
        if (!value)
            return 0;
    }
    memcpy(field, &value, sizeof value);
    return 1;
}

static int navigation_pointer(char* field, uintptr_t absent, named_link_context* links)
{
    uintptr_t value;
    if (!field)
        return 0;
    memcpy(&value, field, sizeof value);
    if (value == absent)
        return 1;
    if (scrub)
        scrub->absent = absent; /* (its owner's mark for none: what a scrubbed word is set to) */
    const int ok = named_memory_link(links, field);
    if (scrub)
        scrub->absent = 0;
    return ok;
}

static int navigation_links(char** fields, named_link_context* links)
{
    const snapshot_navigation_layout* layout = &pc_snapshot_nav_layout;
    const int sections[] = { LINK_AI_PATROL, LINK_AI_WAYPOINTS, LINK_AI_ROUTE_GATES,
        LINK_AI_OPTIONS, LINK_AI_OCCUPANCY };
    for (size_t i = 0; i < sizeof sections / sizeof *sections; i++)
        if (!navigation_pointer(fields[sections[i]], layout->absent[i], links))
            return 0;
    const int roots[] = { LINK_AI_CELLS, LINK_AI_HEIGHTS, LINK_AI_EXITS, LINK_AI_PLAN, LINK_AI_PLAN_STATS };
    for (size_t i = 0; i < sizeof roots / sizeof *roots; i++)
        if (!named_pointer_array(fields[roots[i]], 1, links))
            return 0;
    char* nav = fields[LINK_NAV];
    if (!nav)
        return 0;
    for (size_t offset = 0; offset < layout->bytes; offset += sizeof(uintptr_t)) {
        uintptr_t absent = offset == layout->bitmap ? layout->absent[4] : 0;
        if (!navigation_pointer(nav + offset, absent, links))
            return 0;
    }
    return 1;
}

/* A running script's objects (from first_script, the heap array currentData points at while it is not originalData): each
 * one's scene entry and script cursor point into the room. `image` holds the slots' raw addresses (before their links are
 * encoded, after they are decoded). */
static int room_effect_object_links(char* image, char* heap, named_link_context* links)
{
    const snapshot_room_effect_layout* layout = &pc_snapshot_room_effect_layout;
    if (!image || !heap)
        return 0;
    const uintptr_t base = (uintptr_t)ROOD_HEAP_BASE, capacity = snapshot_heap_capacity();
    for (size_t i = layout->first_script; i < layout->count; i++) {
        const char* slot = image + i * layout->bytes;
        uintptr_t current, original;
        memcpy(&current, slot + layout->script_links[0], sizeof current);
        memcpy(&original, slot + layout->script_links[1], sizeof original);
        const size_t count = (unsigned char)slot[layout->object_count];
        if (!current || current == original)
            continue;
        if (current < base || current - base + count * layout->object_bytes > capacity)
            return 0;
        for (size_t k = 0; k < count; k++)
            if (!named_object_links(heap + (current - base) + k * layout->object_bytes, layout->object_links,
                    sizeof layout->object_links / sizeof *layout->object_links, links))
                return 0;
    }
    return 1;
}

static int room_effect_links(char* image, named_link_context* links)
{
    const snapshot_room_effect_layout* layout = &pc_snapshot_room_effect_layout;
    if (!image)
        return 0;
    for (size_t i = 0; i < layout->count; i++)
        if (!named_object_links(image + i * layout->bytes, layout->script_links,
                sizeof layout->script_links / sizeof *layout->script_links, links))
            return 0;
    return 1;
}

static int audio_channel_links(char* image, size_t count, named_link_context* links)
{
    const snapshot_channel_layout* layout = &pc_snapshot_channel_layout;
    if (!image)
        return 0;
    for (size_t i = 0; i < count; i++) {
        char* channel = image + i * layout->bytes;
        if (!named_object_links(channel, layout->data_links,
                sizeof layout->data_links / sizeof *layout->data_links, links)) {
            links->refused_offset += i * layout->bytes;
            return 0;
        }
        uintptr_t identity;
        memcpy(&identity, channel + layout->sound_identity, sizeof identity);
        if (identity > UINT16_MAX && !named_memory_link(links, channel + layout->sound_identity)) {
            links->refused_offset = i * layout->bytes + layout->sound_identity;
            return 0;
        }
    }
    return 1;
}

/* The tables and the sequence the sequencer moves its cursors from when it switches buffers (sequenceBase: compared,
 * never followed, so it can name a sequence since freed) are named links. */
static int sound_config_links(char* image, named_link_context* links)
{
    const snapshot_sound_file_layout* layout = &pc_snapshot_sound_file_layout;
    return named_object_links(image, layout->config_links, sizeof layout->config_links / sizeof *layout->config_links, links);
}

/* Particles are addressed by slot inside their owning allocation. The free
 * list retains previous links until a particle is allocated again. */
static int effect_particle_link(char* field, uintptr_t base, size_t stride, size_t count, int encode)
{
    uintptr_t value;
    memcpy(&value, field, sizeof value);
    if (!value)
        return 1;
    if (encode && (value < base || (value - base) % stride))
        return 0;
    size_t slot = encode ? (value - base) / stride : value - 1;
    if (slot >= count)
        return 0;
    value = encode ? slot + 1 : base + slot * stride;
    memcpy(field, &value, sizeof value);
    return 1;
}

static int effect_renderers(char* root, char* arena, const char* free_root, size_t units,
    const snapshot_effect_layout* layout, named_link_context* links)
{
    uintptr_t id;
    if (!snapshot_heap_payload_id(root, ROOD_HEAP_BASE, units, links->encode, &id))
        return 0;
    for (size_t remaining = units; id && remaining; remaining--) {
        if (snapshot_heap_payload_size(arena, free_root, units, id) < layout->renderer_bytes)
            return 0;
        char* node = arena + id * VS_HEAP_UNIT;
        char* callback = node + layout->renderer_callback;
        snapshot_effect_payload_layout payload;
        uintptr_t payload_id;
        if (!pc_snapshot_effect_payload(callback, !links->encode, &payload) ||
            !pc_snapshot_effect_callback_link(callback, links->encode) ||
            !snapshot_heap_payload_id(node + layout->renderer_payload, ROOD_HEAP_BASE,
                units, links->encode, &payload_id) || !payload_id ||
            snapshot_heap_payload_size(arena, free_root, units, payload_id) < payload.bytes ||
            !named_object_links(arena + payload_id * VS_HEAP_UNIT, payload.links, payload.count, links) ||
            !snapshot_heap_payload_id(node + layout->renderer_next, ROOD_HEAP_BASE,
                units, links->encode, &id))
            return 0;
    }
    return !id;
}

static int effect_instances(char* root, char* arena, const char* free_root, size_t units,
    uintptr_t particle_base, size_t particle_count, const snapshot_effect_layout* layout,
    named_link_context* links)
{
    uintptr_t id;
    if (!snapshot_heap_payload_id(root, ROOD_HEAP_BASE, units, links->encode, &id))
        return 0;
    for (size_t remaining = units; id && remaining; remaining--) {
        if (snapshot_heap_payload_size(arena, free_root, units, id) < layout->instance_bytes)
            return 0;
        char* instance = arena + id * VS_HEAP_UNIT;
        if (!effect_renderers(instance + layout->instance_renderer, arena, free_root, units, layout, links) ||
            !named_object_links(instance, layout->instance_links, 2, links) ||
            !effect_particle_link(instance + layout->instance_particles, particle_base,
                layout->particle_bytes, particle_count, links->encode))
            return 0;
        uintptr_t timeline;
        if (!snapshot_heap_payload_id(instance + layout->instance_timeline, ROOD_HEAP_BASE, units,
                links->encode, &timeline))
            return 0;
        if (timeline) {
            size_t bytes = snapshot_heap_payload_size(arena, free_root, units, timeline);
            if (bytes < layout->timeline_bytes)
                return 0;
            char* record = arena + timeline * VS_HEAP_UNIT;
            unsigned count = (unsigned char)record[layout->timeline_count];
            if (count > (bytes - layout->timeline_bytes) / layout->track_bytes)
                return 0;
            for (size_t i = 0; i < count; i++)
                if (!named_memory_link(links, record + layout->timeline_bytes + i * layout->track_bytes + layout->track_keys))
                    return 0;
        }
        if (!snapshot_heap_payload_id(instance + layout->instance_next, ROOD_HEAP_BASE, units, links->encode, &id))
            return 0;
    }
    return !id;
}

/* A pointer field's word as an image holds it (an address, or its encoded place: 0 for null either way). */
static uintptr_t pointer_word(const char* field)
{
    uintptr_t word;
    memcpy(&word, field, sizeof word);
    return word;
}

/* The effect links only an active pool's codec walks (effect_pool): dead while effects are idle, the others encoded in
 * both kinds (the idle branch of memory_links). A null one is checked: a field state that holds one is refused. The
 * pointer lint (snapshot_pointer_lint.py, kind_links) fails the build when a link a kind's code encodes is neither
 * encoded in the other kind nor listed here, or a listed one is encoded in both. */
static const struct {
    int link, null;
    const char* why;
} idle_dead[] = {
    /* (idle is these three null: pc_snapshot_effect_resume_why) */
    { LINK_FX_PRIMARY, 1, "the primary instances" },
    { LINK_FX_SECONDARY, 1, "the secondary instances" },
    { LINK_FX_POOL, 1, "the particle pool" },
    { LINK_FX_CAPACITY, 0, "the particle pool's capacity: a number" },
};

static int effect_pool(char** fields, named_link_context* links)
{
    const snapshot_effect_layout* layout = &pc_snapshot_effect_layout;
    if (!layout || !fields[LINK_FX_RENDERERS] || !pc_snapshot_effect_payload || !pc_snapshot_effect_callback_link)
        return 0;
    for (size_t i = 0; i < sizeof(vs_battle_effectRenderers) / sizeof(void*); i++)
        if (!pc_snapshot_effect_callback_link(fields[LINK_FX_RENDERERS] + i * sizeof(void*), links->encode))
            return 0;
    for (int i = LINK_FX_PRIMARY; i <= LINK_FX_SECONDARY_PACKAGE; i++)
        if (!fields[i])
            return 0;
    for (int i = LINK_FX_CURRENT; i <= LINK_FX_FILE; i++) {
        if (i != LINK_FX_POOL && i != LINK_FX_FREE && !named_pointer_array(fields[i], 1, links))
            return 0;
    }
    if (!named_pointer_array(fields[LINK_FX_VIBRATION_PAD0], 1, links) ||
        !named_pointer_array(fields[LINK_FX_VIBRATION_PAD1], 1, links))
        return 0;
    for (int i = LINK_FX_PRIMARY_PACKAGE; i <= LINK_FX_SECONDARY_PACKAGE; i++) {
        char* image = fields[i];
        if (!named_object_links(image, layout->package_links, 12, links) ||
            !named_pointer_array(image + layout->package_curves, 32, links) ||
            !named_pointer_array(image + layout->package_tables, 4, links))
            return 0;
    }

    char* arena = fields[LINK_HEAP];
    char* free_root = fields[LINK_HEAP_HEAD];
    size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    uintptr_t pool;
    if (!snapshot_heap_payload_id(fields[LINK_FX_POOL], ROOD_HEAP_BASE, units, links->encode, &pool) || !pool)
        return 0;
    size_t bytes = snapshot_heap_payload_size(arena, free_root, units, pool);
    int count;
    memcpy(&count, fields[LINK_FX_CAPACITY], sizeof count);
    if (count <= 0 || (size_t)count > bytes / layout->particle_bytes)
        return 0;
    char* particles = arena + pool * VS_HEAP_UNIT;
    uintptr_t particle_base = ROOD_HEAP_BASE + pool * VS_HEAP_UNIT;
    if (!effect_particle_link(fields[LINK_FX_FREE], particle_base, layout->particle_bytes, count, links->encode))
        return 0;
    for (int i = 0; i < count; i++) {
        char* slot = particles + i * layout->particle_bytes;
        if (!effect_particle_link(slot + layout->particle_chain[0], particle_base,
                layout->particle_bytes, count, links->encode) ||
            !effect_particle_link(slot + layout->particle_chain[1], particle_base,
                layout->particle_bytes, count, links->encode) ||
            !named_object_links(slot, layout->particle_sprite, 2, links))
            return 0;
    }
    return effect_instances(fields[LINK_FX_PRIMARY], arena, free_root, units, particle_base, count, layout, links) &&
           effect_instances(fields[LINK_FX_SECONDARY], arena, free_root, units, particle_base, count, layout, links);
}

/* A heap payload link read through a copy, so that `field` (its word in the image) is left for a later pass to encode as a
 * place: a restarted heap's scrub is shown the image's word, not the copy's. */
static int heap_payload_copy(char* field, size_t units, uintptr_t* id)
{
    *id = 0;
    if (scrub && scrub_take(field, 0))
        return 1;
    uintptr_t pointer;
    memcpy(&pointer, field, sizeof pointer);
    if (snapshot_heap_payload_id((char*)&pointer, ROOD_HEAP_BASE, units, 1, id))
        return 1;
    *id = 0;
    return scrub && scrub_take(field, 1);
}

/* The live heap block (its payload id) holding the address `pointer` inside its payload, and the address's offset
 * in that payload; 0 when no live block holds it. */
static uintptr_t heap_block_of(const char* arena, size_t units, uintptr_t pointer, size_t* inside)
{
    if (pointer <= ROOD_HEAP_BASE)
        return 0;
    const size_t at = pointer - ROOD_HEAP_BASE;
    for (size_t index = 0; index < units;) {
        unsigned size, kind;
        memcpy(&size, arena + index * VS_HEAP_UNIT + offsetof(vs_main_HeapHeader, blockSz), sizeof size);
        memcpy(&kind, arena + index * VS_HEAP_UNIT + offsetof(vs_main_HeapHeader, kind), sizeof kind);
        if (!size || size > units - index)
            return 0;
        if (at < (index + size) * VS_HEAP_UNIT) {
            if (!kind || at < (index + 1) * VS_HEAP_UNIT)
                return 0;
            *inside = at - (index + 1) * VS_HEAP_UNIT;
            return index + 1;
        }
        index += size;
    }
    return 0;
}

static unsigned heap_block_kind(const char* arena, uintptr_t id)
{
    unsigned kind;
    memcpy(&kind, arena + (id - 1) * VS_HEAP_UNIT + offsetof(vs_main_HeapHeader, kind), sizeof kind);
    return kind;
}

static int actor_model_roots(char** fields, named_link_context* links, int resume_kind)
{
    char* roots = fields[LINK_MODEL_ROOTS];
    if (!links->encode && !named_pointer_array(roots, ACTOR_MODEL_ROOTS, links))
        return 0;

    unsigned mode = 0;
    if (fields[LINK_BATTLE_EXEC_MODE])
        memcpy(&mode, fields[LINK_BATTLE_EXEC_MODE], sizeof mode);
    if (resume_kind != RESUME_STACK && mode == 5 && &pc_snapshot_actor_layout) {
        char* arena = fields[LINK_HEAP];
        const char* free_root = fields[LINK_HEAP_HEAD];
        const size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
        /* The menu loader allocates its actor and companion outside the battle roster. The bestiary's page of a foe
         * drawn with a second model (MENU9 vs_menu9_loadZudFile, a variant) puts both in one model_objects block: the
         * companion (slot 16) is the block's second object region, inside it. */
        const unsigned slots[] = { 1, 16 };
        for (size_t i = 0; i < sizeof slots / sizeof *slots; ++i) {
            char* root = roots + slots[i] * sizeof(uintptr_t);
            uintptr_t id;
            size_t inside = 0;
            if (!heap_payload_copy(root, units, &id)) {
                uintptr_t pointer;
                memcpy(&pointer, root, sizeof pointer);
                if (slots[i] != 16 || !(id = heap_block_of(arena, units, pointer, &inside)) ||
                    inside != pc_snapshot_actor_layout.object_region || heap_block_kind(arena, id) != VS_HEAP_KIND_model_objects)
                    return 0;
            }
            const size_t bytes = id ? snapshot_heap_payload_size(arena, free_root, units, id) : 0;
            if (id && (bytes < inside || !snapshot_actor_model_data(arena, free_root, units, ROOD_HEAP_BASE,
                    arena + id * VS_HEAP_UNIT + inside, bytes - inside, pc_snapshot_actor_layout, 1, links->encode)))
                return 0;
        }
    }
    return !links->encode || named_pointer_array(roots, ACTOR_MODEL_ROOTS, links);
}

/* The GIM image set (null when none is loaded): its place, and in its first record the image's buffer and disc queue
 * slot (both places). The free list is in ID form. */
static int gim_layer_links(char** fields, named_link_context* links)
{
    char* root = fields[LINK_GIM_LAYERS];
    if (!root || !fields[LINK_HEAP] || !fields[LINK_HEAP_HEAD])
        return 0;
    if (!links->encode && !named_memory_link(links, root))
        return 0;
    const size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    uintptr_t id;
    if (!heap_payload_copy(root, units, &id))
        return 0;
    if (id) {
        char* gim = fields[LINK_HEAP] + id * VS_HEAP_UNIT;
        if (snapshot_heap_payload_size(fields[LINK_HEAP], fields[LINK_HEAP_HEAD], units, id) < pc_snapshot_gim_layout.size ||
            !named_memory_link(links, gim + pc_snapshot_gim_layout.data))
            return 0;
    }
    return !links->encode || named_memory_link(links, root);
}

/* The target sphere's block and its lists, as gim_layer_links: the static, then the block's two list pointers. */
static int target_sphere_links(char** fields, named_link_context* links)
{
    char* root = fields[LINK_TARGET_SPHERE];
    if (!root || !fields[LINK_HEAP] || !fields[LINK_HEAP_HEAD])
        return 0;
    if (!links->encode && !named_memory_link(links, root))
        return 0;
    const size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    uintptr_t id;
    if (!heap_payload_copy(root, units, &id))
        return 0;
    if (id) {
        char* block = fields[LINK_HEAP] + id * VS_HEAP_UNIT;
        if (snapshot_heap_payload_size(fields[LINK_HEAP], fields[LINK_HEAP_HEAD], units, id) < pc_snapshot_target_sphere_layout.size)
            return 0;
        for (int i = 0; i < 2; i++)
            if (!named_memory_link(links, block + pc_snapshot_target_sphere_layout.lists[i]))
                return 0;
        /* Each label's limb name: a vs_battle_limbNames text (or one past its first byte), in the battle's data, which
         * loads where the system places it; a label never written since the block was cleared holds none. */
        for (size_t i = 0; i < pc_snapshot_target_sphere_layout.label_count; i++)
            if (!named_memory_link(links, block + pc_snapshot_target_sphere_layout.labels
                    + i * pc_snapshot_target_sphere_layout.label_size + pc_snapshot_target_sphere_layout.limb_name))
                return 0;
    }
    return !links->encode || named_memory_link(links, root);
}

/* The menu's items' subTexts (MAINMENU's body-part rows point theirs at a vs_battle_limbNames text, in the battle's
 * data; the other rows hold none), each a place, in the block vs_battle_menuItems (`root`) heads. Read through the
 * root as it is now: while encoding, before the root is (the loop over the menu's links), while decoding after. */
static int menu_item_texts(char** fields, named_link_context* links)
{
    char* root = fields[LINK_MENU_ITEMS];
    if (!root || !&pc_snapshot_menu_items_layout || !fields[LINK_HEAP] || !fields[LINK_HEAP_HEAD])
        return 1;
    const size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    uintptr_t id;
    if (!heap_payload_copy(root, units, &id))
        return 0;
    if (!id)
        return 1;
    char* block = fields[LINK_HEAP] + id * VS_HEAP_UNIT;
    if (snapshot_heap_payload_size(fields[LINK_HEAP], fields[LINK_HEAP_HEAD], units, id)
        < pc_snapshot_menu_items_layout.count * pc_snapshot_menu_items_layout.size)
        return 0;
    for (size_t i = 0; i < pc_snapshot_menu_items_layout.count; i++)
        if (!named_memory_link(links, block + i * pc_snapshot_menu_items_layout.size + pc_snapshot_menu_items_layout.sub_text))
            return 0;
    return 1;
}

/* The region holding [field, field + bytes) and the field's offset in it; -1 if none does. */
static int region_of(const range* regions, int count, const void* field, size_t bytes, size_t* offset)
{
    for (int i = 0; i < count; i++) {
        uintptr_t start = (uintptr_t)regions[i].start, at = (uintptr_t)field;
        if (at >= start && bytes <= regions[i].size && at - start <= regions[i].size - bytes) {
            *offset = at - start;
            return i;
        }
    }
    return -1;
}

/* The owners' pointer fields (PC_SNAPSHOT_POINTERS) in the images. */
static int pointer_fields(char** images, const range* regions, int count, named_link_context* links)
{
    if (!POINTER_FIELDS_START)
        return 1;
    for (const pc_snapshot_pointer_field* f = POINTER_FIELDS_START; f < POINTER_FIELDS_STOP; f++) {
        size_t offset;
        if (!f->field)
            continue; /* (a weak symbol this build lacks) */
        const int i = region_of(regions, count, f->field, (f->count - 1) * (size_t)f->stride + sizeof(void*), &offset);
        if (i < 0 || !images[i]) {
            fprintf(stderr, "[snapshot] pointer field %p is in no saved region\n", f->field);
            return 0;
        }
        scrub_state* const scrubbing = scrub;
        if (f->id_or_pointer)
            scrub = NULL; /* (an id or a place: its owner's to rewrite after a restart) */
        for (unsigned k = 0; k < f->count; k++) {
            char* word = images[i] + offset + k * (size_t)f->stride;
            if (!named_memory_link(links, word) && !f->id_or_pointer) {
                uintptr_t value;
                memcpy(&value, word, sizeof value);
                fprintf(stderr, "[snapshot] pointer field %p (#%u) holds %#llx, in no saved region\n", f->field, k,
                    (unsigned long long)value);
                return 0;
            } /* (an id is kept: it lies in no region, and its high word names none) */
        }
        scrub = scrubbing;
    }
    return 1;
}

static const char* memory_links(char** images, const link_location* locations,
    const range* regions, const uint32_t* ids, int count, int encode, int resume_kind)
{
    char* fields[LINK_COUNT] = { 0 };
    for (int i = 0; i < LINK_COUNT; i++)
        if (locations[i].region >= 0)
            fields[i] = images[locations[i].region] + locations[i].offset;

    named_link_context links = { .count = (size_t)count + 1, .encode = encode };
    if (sizeof(uintptr_t) == sizeof(uint64_t)) {
        for (int i = 0; i < count; i++)
            links.refs[i] = (snapshot_region_ref) { (uintptr_t)regions[i].start, regions[i].size, ids[i] };
        size_t image_size;
        char* image = image_range(&image_size);
        /* (last: the saved statics inside it are their own regions; a place in the image's code, read-only data or the host's
         * statics is its offset, the same in any process of this build wherever the image is) */
        links.refs[count] = (snapshot_region_ref) { (uintptr_t)image, image_size, IMAGE_REGION };
        if (!pointer_fields(images, regions, count, &links))
            REFUSE("invalid pointer field (PC_SNAPSHOT_POINTERS)");
        /* (a restart leaves the frame's draw book to its owner, pc_frame_heap_restarted: it is not scrubbed a word at a
         * time; a count still reads it) */
        scrub_state* const scrubbing = scrub;
        if (scrub && scrub->write)
            scrub = NULL;
        const int book = !pc_snapshot_draw_book_links || (fields[LINK_DRAW_BOOK] &&
            pc_snapshot_draw_book_links(fields[LINK_DRAW_BOOK], named_memory_link, &links));
        scrub = scrubbing;
        if (!book)
            REFUSE("invalid frame draw links");
        if (&vs_scratch && vs_render_legacyOrderingTables && vs_render_legacyPrimitiveBuffers &&
            &vs_render_legacyCurrentOrderingTable && !render_buffer_links(fields, &links))
            REFUSE("invalid frame buffer or scratch link");

        if (&pc_snapshot_room_layout) {
            const snapshot_room_layout* layout = &pc_snapshot_room_layout;
            const char* object = NULL;
            int field = LINK_ROOM;
            if (!named_object_links(fields[LINK_ROOM], layout->room_links,
                    sizeof layout->room_links / sizeof *layout->room_links, &links))
                object = "vs_battle_roomData";
            else if (!named_object_links(fields[field = LINK_ZONE], layout->zone_links,
                         sizeof layout->zone_links / sizeof *layout->zone_links, &links))
                object = "_zoneContext";
            if (object) {
                /* (what was refused: the object, the field and the word, which names no saved region) */
                static _Thread_local char refusal[160];
                if (!fields[field])
                    snprintf(refusal, sizeof refusal, "invalid room or zone links: %s is in no saved region", object);
                else
                    snprintf(refusal, sizeof refusal, "invalid room or zone links: %s+%#zx holds %#llx, in no saved region",
                        object, links.refused_offset, (unsigned long long)links.refused_value);
                REFUSE(refusal);
            }
        }
        if (vs_actors_sharedSequenceData && (!named_pointer_array(fields[LINK_SEQUENCE_BANKS],
                SHARED_SEQUENCE_BANKS, &links) ||
            !animation_stream_links(fields[LINK_SEQUENCE_STREAMS], &links) ||
            !named_pointer_array(fields[LINK_SEQUENCE_FILE], 1, &links)))
            REFUSE("invalid shared sequence link");

        /* SHP and WEP loaders retain their last buffer address after
         * release. Encode the reference without requiring a live block. */
        for (int field = LINK_MODEL_SHP_FILE; field <= LINK_SEQUENCE_PRIMARY; field++) {
            if (fields[field] && !named_pointer_array(fields[field], 1, &links))
                REFUSE("invalid model or sequence file buffer link");
        }

        if (vs_field_gimmickInstances &&
            !named_pointer_array(fields[LINK_GIMMICK_MODELS], SNAPSHOT_ACTOR_SLOTS, &links))
            REFUSE("invalid room prop model roster link");

        if (links.encode && !menu_item_texts(fields, &links))
            REFUSE("invalid game menu item text link");
        for (int field = LINK_MENU_ITEMS; field <= LINK_STATUS_MODIFIER_TARGET; field++) {
            if (fields[field] && !named_pointer_array(fields[field], 1, &links)) {
                static _Thread_local char refusal[120];
                snprintf(refusal, sizeof refusal, "invalid game menu buffer link: link %d holds %#llx, in no saved region",
                    field - LINK_MENU_ITEMS, (unsigned long long)links.refused_value);
                REFUSE(refusal);
            }
        }
        if (!links.encode && !menu_item_texts(fields, &links))
            REFUSE("invalid game menu item text link");

        if (&pc_snapshot_sound_file_layout) {
            const char* object = NULL;
            if (!sound_config_links(fields[LINK_MUSIC_CONFIG], &links))
                object = "vs_audio_seqPrimaryMusicConfig";
            else if (!sound_config_links(fields[LINK_SAVED_MUSIC_CONFIG], &links))
                object = "g_PushedMusicConfig";
            else if (!named_object_links(fields[LINK_SOUND_FILES], pc_snapshot_sound_file_layout.file_links,
                         sizeof pc_snapshot_sound_file_layout.file_links / sizeof(size_t), &links))
                object = "vs_main_soundData";
            if (object) {
                static _Thread_local char refusal[140];
                snprintf(refusal, sizeof refusal, "invalid sound file or sequencer config link: %s+%#zx holds %#llx, in no saved region",
                    object, links.refused_offset, (unsigned long long)links.refused_value);
                REFUSE(refusal);
            }
        }
        if (&pc_snapshot_channel_layout) {
            const char* object = NULL;
            if (!audio_channel_links(fields[LINK_MUSIC_CHANNELS], SNAPSHOT_MUSIC_CHANNELS, &links))
                object = "music channels";
            else if (!audio_channel_links(fields[LINK_SAVED_MUSIC_CHANNELS], SNAPSHOT_MUSIC_CHANNELS, &links))
                object = "saved music channels";
            else if (!audio_channel_links(fields[LINK_SOUND_EFFECT_CHANNELS], SNAPSHOT_SOUND_EFFECT_CHANNELS, &links))
                object = "sound effect channels";
            if (object) {
                static _Thread_local char refusal[140];
                snprintf(refusal, sizeof refusal, "invalid audio channel data link: %s+%#zx holds %#llx, in no saved region",
                    object, links.refused_offset, (unsigned long long)links.refused_value);
                REFUSE(refusal);
            }
        }
        if (&pc_snapshot_room_effect_layout &&
            ((encode && !room_effect_object_links(fields[LINK_ROOM_EFFECTS], fields[LINK_HEAP], &links)) ||
                !room_effect_links(fields[LINK_ROOM_EFFECTS], &links) ||
                (!encode && !room_effect_object_links(fields[LINK_ROOM_EFFECTS], fields[LINK_HEAP], &links))))
            REFUSE("invalid room effect script link");
        if (&pc_snapshot_nav_layout && !navigation_links(fields, &links))
            REFUSE("invalid battle navigation link");

        for (int field = LINK_FIELD_COLLISION_TILE; field <= LINK_EVENT_CAMERA; field++) {
            if (fields[field] && !named_pointer_array(fields[field], 1, &links))
                REFUSE("invalid field workspace link");
        }
    }

    if (_cdQueue) {
        if (!fields[LINK_CD_QUEUE] || !&pc_asset_count || !pc_asset_path)
            return "missing asset catalog or disc queue";
        snapshot_catalog assets = { pc_asset_count, pc_asset_path };
        if (!snapshot_queue_catalog(fields[LINK_CD_QUEUE], assets, encode))
            REFUSE("invalid disc queue asset ID");
    }
    if (vs_event_threadCursors) {
        const struct {
            int field;
            size_t count;
        } cursors[] = {
            { LINK_EVENT_THREADS, SNAPSHOT_EVENT_THREADS },
            { LINK_EVENT_RETURN, 1 }, { LINK_EVENT_BASE, 1 },
            { LINK_EVENT_JUMP, 1 }, { LINK_EVENT_DIALOG, 1 },
            { LINK_EVENT_STYLES, SNAPSHOT_EVENT_SCRIPT_STYLES },
            { LINK_EVENT_PATTERNS, SNAPSHOT_EVENT_VIBRATION_PATTERNS },
        };
        for (size_t i = 0; i < sizeof cursors / sizeof *cursors; i++) {
            char* cursor = fields[cursors[i].field];
            if (!cursor || !&vs_event_specialSubroutineScript ||
                !snapshot_event_cursors(cursor, cursors[i].count, ROOD_HEAP_BASE, snapshot_heap_capacity(),
                    (uintptr_t)&vs_event_specialSubroutineScript, encode))
                REFUSE("invalid battle event cursor link");
        }
        /* These aliases can survive the free until the next room or event
         * installs a replacement. Only the allocation position is saved. */
        const int roots[] = { LINK_EVENT_CHAINED, LINK_EVENT_DOORS, LINK_EVENT_CLEARED };
        const size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
        for (size_t i = 0; i < sizeof roots / sizeof *roots; i++) {
            uintptr_t id;
            if (!fields[roots[i]] ||
                !snapshot_heap_payload_id(fields[roots[i]], ROOD_HEAP_BASE, units, encode, &id))
                REFUSE("invalid room or chained event buffer link");
        }
    }
    if (!&heapA || !&heapB)
        return NULL;
    if (!fields[LINK_HEAP] || !fields[LINK_HEAP_HEAD] || !fields[LINK_EMPTY_HEAD])
        return "missing heap allocator region";
    /* Heap object codecs read the allocator's ID form in both directions. */
    if (encode) {
        if (!allocator_links(fields, 1))
            return "invalid heap allocator links";
        /* Past the blocks' end (one unit short of the capacity) the heap is zero (vs_main_initHeap clears a grown heap's
         * old layout there; _growHeap zeroes what it adds). */
        const size_t end = (snapshot_heap_capacity() / VS_HEAP_UNIT - 1) * VS_HEAP_UNIT;
        size_t i = end;
        while (i < snapshot_heap_capacity() && !fields[LINK_HEAP][i])
            i++;
        if (i < snapshot_heap_capacity())
            REFUSE("the heap holds bytes past its blocks' end");
    } else {
        size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
        if (!snapshot_heap_list_check(fields[LINK_HEAP], fields[LINK_HEAP_HEAD], units) ||
            !snapshot_heap_list_check(fields[LINK_HEAP], fields[LINK_EMPTY_HEAD], 0))
            return "invalid heap allocator links";
    }
    if (sizeof(uintptr_t) == sizeof(uint64_t) && vs_actors_actorRecords &&
        (!fields[LINK_MODEL_ROOTS] || !actor_model_roots(fields, &links, resume_kind)))
        REFUSE("invalid actor model or menu preview link");
    if (sizeof(uintptr_t) == sizeof(uint64_t) && &vs_render_gimLayers && &pc_snapshot_gim_layout &&
        !gim_layer_links(fields, &links))
        REFUSE("invalid GIM image set link");
    if (sizeof(uintptr_t) == sizeof(uint64_t) && &vs_battle_targetSphere && &pc_snapshot_target_sphere_layout &&
        !target_sphere_links(fields, &links))
        REFUSE("invalid target sphere link");
    if (resume_kind == RESUME_EFFECTS && fields[LINK_FX_POOL] && !pointer_word(fields[LINK_FX_POOL]))
        REFUSE("effect instances without a particle pool"); /* (pc_snapshot_effect_resume_why: not reached at a field wait) */
    if (resume_kind == RESUME_EFFECTS && !effect_pool(fields, &links))
        REFUSE("invalid active effect pool links");
    /* Idle effects: the last instance and the particle pool's free list are read while effects are idle (a particle
     * drawn after its effect ends takes the instance as its parent; the pool's release splices onto the free list):
     * places. */
    if (resume_kind != RESUME_EFFECTS && sizeof(uintptr_t) == sizeof(uint64_t)) {
        for (size_t i = 0; i < sizeof idle_dead / sizeof *idle_dead; i++)
            if (idle_dead[i].null && fields[idle_dead[i].link] && pointer_word(fields[idle_dead[i].link]))
                REFUSE("an effect link only an active pool holds is set while effects are idle");
        if (fields[LINK_FX_CURRENT] && !named_pointer_array(fields[LINK_FX_CURRENT], 1, &links))
            REFUSE("invalid idle effect pool link");
        if (fields[LINK_FX_FREE] && !named_pointer_array(fields[LINK_FX_FREE], 1, &links))
            REFUSE("invalid idle effect pool link");
        /* (the effect file's read and the pads' vibration patterns may outlive the effects: places, as when active) */
        if (fields[LINK_FX_FILE] && !named_pointer_array(fields[LINK_FX_FILE], 1, &links))
            REFUSE("invalid idle effect file link");
        if ((fields[LINK_FX_VIBRATION_PAD0] && !named_pointer_array(fields[LINK_FX_VIBRATION_PAD0], 1, &links)) ||
            (fields[LINK_FX_VIBRATION_PAD1] && !named_pointer_array(fields[LINK_FX_VIBRATION_PAD1], 1, &links)))
            REFUSE("invalid idle vibration pattern link");
        /* (the package pointers keep the last effect's package, a static, while idle) */
        if (fields[LINK_FX_PACKAGE] && !named_pointer_array(fields[LINK_FX_PACKAGE], 1, &links))
            REFUSE("invalid idle effect package link");
        if (fields[LINK_FX_SAVED_PACKAGE] && !named_pointer_array(fields[LINK_FX_SAVED_PACKAGE], 1, &links))
            REFUSE("invalid idle effect package link");
        /* (the eight renderer slots keep the last effects' entry points while idle: plug-in code, by its catalog id as
         * when active) */
        if (fields[LINK_FX_RENDERERS] && pc_snapshot_effect_callback_link)
            for (size_t i = 0; i < sizeof(vs_battle_effectRenderers) / sizeof(void*); i++)
                if (!pc_snapshot_effect_callback_link(fields[LINK_FX_RENDERERS] + i * sizeof(void*), links.encode))
                    REFUSE("invalid idle effect renderer link");
        /* (the two packages keep their last effect's links, its curves and tables, while idle: the next effect's
         * load reads some before it writes them) */
        if (&pc_snapshot_effect_layout)
            for (int i = LINK_FX_PRIMARY_PACKAGE; i <= LINK_FX_SECONDARY_PACKAGE; i++) {
                char* image = fields[i];
                if (image && (!named_object_links(image, pc_snapshot_effect_layout.package_links, 12, &links) ||
                                 !named_pointer_array(image + pc_snapshot_effect_layout.package_curves, 32, &links) ||
                                 !named_pointer_array(image + pc_snapshot_effect_layout.package_tables, 4, &links)))
                    REFUSE("invalid idle effect package link");
            }
    }
    const char* why = heap_objects(fields, encode);
    if (why)
        return why; /* (a missing root: a scrub's heap_objects goes on past a refusal) */
    if (&pc_snapshot_ai_layout && sizeof(uintptr_t) == sizeof(uint64_t)) {
        int active = 0;
        if (!fields[LINK_AI_STATES] || !fields[LINK_AI_GRID] || !fields[LINK_IN_GAME])
            return "missing AI state roots";
        memcpy(&active, fields[LINK_IN_GAME], sizeof active);
        if (!snapshot_ai_objects(fields[LINK_HEAP], fields[LINK_HEAP_HEAD],
                snapshot_heap_capacity() / VS_HEAP_UNIT - 1, fields[LINK_AI_STATES],
                fields[LINK_AI_GRID], ROOD_HEAP_BASE, pc_snapshot_ai_layout,
                active, encode, named_memory_link, ai_callback_link, &links))
            REFUSE("invalid AI state data link");
    }
    if (!encode && !allocator_links(fields, 0))
        return "invalid heap allocator links";
    return NULL;
}

/* Oracle consumers share the snapshot's range list. The texture memory is not one of the ranges: the oracle's digest of it is pc_vram_images_digest. */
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
#define VERSION 66 /* A model's load with no texture slot left has a texture of its own, born parked (boot_sdk.c pc_image_unplaced_place: two more parked records and eight more strips, and the table's entries name the actor records that draw with one), not slot 0's: a state from before has another layout and is refused. (65: The moving platforms' frozen tint is drawn from vs_field_isPlatformFreezeTintActive, not swapped into the room's polygons: a state from before may hold them swapped and is refused. (63: The room texture effects that move a polygon's UVs (kinds 0 and 2) write no polygon: their record holds the offset and its first step (unstepped): a state from before holds the polygons rewritten and is refused. (60: A save walks the heap by kind: a block of no kind or of an unknown one refuses the save, and so does an address left raw in a block of a pointers kind (no codec encoded it), naming the kind; a loaded state with such a block is refused too. A bestiary page of a foe drawn with two models (both in one model_objects block) saves its companion's model. A state from before may hold one of those raw and is refused. (59: A two-part enemy's second part (its object in its actor's block, kind two_part_actor: snapshot_actor.h) holds places, its model's shape, sequences and pose scripts: a state from before holds them raw and is refused. (58: The effect file's read and the pads' vibration patterns are places while effects are idle too (idle_dead lists the links only an active pool holds), and the queued music sequence (vs_audio_seqPendingMusicData) is a place: a state from before holds them raw and is refused. (57: An ETM (the actors' texture moves' source) is a placed image, parked under a claim of its page with its texels kept in the image table's statics (boot_sdk.c pc_image_parked, pc_image_strips: three more records and twelve more strips): a state from before has another layout and is refused. (56: A chunk holds no address (its region is named), and the image and the arenas load where the system places them (T17-S3): a state from before is refused. 55: A model's texture whose place a claimer takes with no lent page free is parked, its texels kept in the image table's statics (boot_sdk.c pc_image_parked, pc_image_strips) and put back when the place is clear, and the claims whose claimer is not placed yet hold their places (pc_image_claims): a state from before has another layout and is refused. 53: The game's const tables are no state (they left the saved statics), and the words into the image and its statics are places (the menus' lists and tables, the sound driver's, the credits' elements, the effect packages while idle, the LP64 imports' pointer words): a state from before is refused. (52: More words held for a few vsyncs are places: the loot menus' blocks (MENUB's lists, the modern Loot screen's copy) and a chest's loot, the first-person move, an orbiting boss's state, a room object waiting for its slot, the interaction's trigger record, the queued gimmick animations, the credits' decode input and a training spawn's ZUD and actors: a state from before holds them raw and is refused. (51: The view drawn during an action is in the file (CHUNK_VIEW): a state from before has none, and an action resumed from it would be framed anew. 50: The target sphere's block and its target rows, the ending's credits blocks and results picture, the battle's object data slots and a room's pending spawn are places: a state from before holds them raw and is refused. 49: No state resumes on its saved game stack (C9, D4): the header keeps the floating-point control only, and a file holds no stack image. 48: The spawn job keeps the actor an RPC removal asked for (enemy_spawn.c), and the models' and weapons' textures are placed images whose slot follows them under a shared image: a state from before is refused. 47: The sound stream's chunk and loop are named places (sound_stream.c), not addresses: a state from before holds them raw and is refused. 46: The disc reads' polls are gone: the story scene's sound-wait counters (story_boot.c) went with them, so a state from before has another layout and is refused. 45: The zone's room and enemy tables are spans of files (main.h vs_main_FileSpan, 8 bytes each), not 12-byte copies: a state from before holds the old tables and is refused. 44: No overlay file is read: the program loads, the menus and the effect files open their modules, and the main menu's background has its own buffer; a state from before holds the loaders' reads and is refused. 43: The game holds its disc reads as handles (game_cd_queue.h vs_main_DiscRead: slot and generation), and the read pool keeps no destination: a state from before holds slot pointers and is refused. 42: The images the game loads into pages it shares over time (the help, the end screens, the card sheet, the GIM pictures) are placed images with a retirement count, not homes: a save state from before is refused (its screens' images would be missing). 41: The game camera of the moment is kept (CHUNK_CAMERA): a state from before it is refused, as it would load the Map without its afterimage's frames. 40: The images the host places (boot_sdk.c pc_image_live, T5 S4) are game state: a save state from before them is refused, not loaded without them. 39: The heap is saved by its used extent: up to the header of the free block that ends it, the rest of its capacity zero on a resume. 38: The game's frame buffers name their frames (main.h vs_main_Frame: frame ids and a size, not rectangles). 37: no picture of the target; 36: the header records the heap's capacity.)))))))) */

/* The name and section belong to the game's region, independent of its
 * address and position in the linker or overlay table. Ids start at 2
 * (0 tags non-memory chunks; 1 was a saved stack's image). */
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
 * TEXT (retired): the printers' characters, now their items' tags (draw_items.h pc_item_text, saved state); an older state's is skipped.
 * CAMERA: the game camera of the moment (scene_capture.c pc_scene_camera_state_save), as a rewind mark keeps it: a screen that draws no world
 * (the Map) sets none, and the renderer keeps no frame without one (gpu_hw.c finish_recording), so the Map's afterimage read no frame of
 * its own after a load and its picture settled at half.
 * VIEW: the view drawn during an action or by the right stick, and the game's own under it (camera_stick.c pc_camera_stick_file_save): the game
 * reads its own from there, and the framing goes on where it was. Every value is checked before the state is taken.
 * No chunk holds the renderer's picture: what a primitive drew is the game's next frames' to draw again (gpu_hw.c pc_hw_resync). */
enum { CHUNK_END, CHUNK_MEMORY, CHUNK_SPU, CHUNK_LOG, CHUNK_FOG, CHUNK_TEXMEM, CHUNK_TEXT, CHUNK_CAMERA, CHUNK_VIEW };
typedef struct {
    char magic[8];
    uint32_t version, pointer_size;
    uint64_t code_key, layout_key;
    uint32_t vsync, reserved; /* reserved: the resume kind (field or effects: a state never resumes on its saved stack) */
    uint32_t mxcsr;           /* the game's floating-point control at the boundary */
    uint16_t fpu_cw, pad;
    uint64_t heap_capacity; /* vs_main_heapCapacity: the heap range's size follows from it, so a load sets it first */
} header;
/* A chunk: its tag, its region by name (region_id; 0 for the chunks that are no memory) and its size. No address: a
 * region is wherever this process holds it, and its pointers are names (format 51). */
typedef struct {
    uint32_t tag, region;
    uint64_t size;
} chunk;

static int write_chunk(FILE* f, uint32_t tag, uint32_t region, const void* data, uint64_t size)
{
    chunk c = { tag, region, size };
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

/* The regions as a state file holds them: a copy of each region with links, its links encoded (memory_links), NULL for a
 * region with none (its bytes are saved as they are). 0, with nothing allocated, if a link does not encode. */
static const char* image_refusal; /* why the last images did not encode, or their heap may not be saved: write_file's error */
static int encoded_images(const range* r, const uint32_t* ids, int n, int resume_kind, char** images)
{
    link_location locations[LINK_COUNT];
    link_locations(r, n, locations);
    int ok = 1;
    for (int i = 0; i < n; i++)
        images[i] = NULL;
    for (int j = 0; j < LINK_COUNT && ok; j++) {
        int i = locations[j].region;
        if (i < 0 || images[i])
            continue;
        images[i] = malloc(r[i].size);
        ok = images[i] != NULL;
        if (ok)
            memcpy(images[i], r[i].start, r[i].size);
    }
    for (const pc_snapshot_pointer_field* f = POINTER_FIELDS_START; POINTER_FIELDS_START && f < POINTER_FIELDS_STOP && ok; f++) {
        size_t offset;
        if (!f->field)
            continue;
        const int i = region_of(r, n, f->field, (f->count - 1) * (size_t)f->stride + sizeof(void*), &offset);
        if (i < 0 || images[i])
            continue; /* (outside every region: memory_links refuses it) */
        images[i] = malloc(r[i].size);
        ok = images[i] != NULL;
        if (ok)
            memcpy(images[i], r[i].start, r[i].size);
    }
    /* A free block's payload is not state: the allocator zeroes a block it hands out (main.c heap_zeroed). What a freed
     * block keeps (raw addresses among it) is saved and hashed as zero, as the heap past its used extent is, before the
     * codecs see the image: they see what a resume gives them. */
    const int heap = locations[LINK_HEAP].region;
    if (ok && heap >= 0 && images[heap] && &heapA) {
        const uintptr_t base = (uintptr_t)r[heap].start;
        const size_t size = r[heap].size;
        size_t blocks = 0;
        for (const vs_main_HeapHeader* h = heapA.next; h && h != &heapA && blocks++ < size / VS_HEAP_UNIT; h = h->next) {
            const uintptr_t at = (uintptr_t)h - base;
            if ((uintptr_t)h < base || at % VS_HEAP_UNIT || at >= size || !h->blockSz || h->blockSz > (size - at) / VS_HEAP_UNIT)
                break; /* (a broken list: memory_links refuses it) */
            memset(images[heap] + at + VS_HEAP_UNIT, 0, (size_t)(h->blockSz - 1) * VS_HEAP_UNIT);
        }
    }
    if (ok) {
        const char* why = memory_links(images, locations, r, ids, n, 1, resume_kind);
        if (why)
            fprintf(stderr, "[snapshot] %s\n", image_refusal = why);
        ok = !why;
    }
    if (ok && resume_kind != RESUME_STACK) {
        const link_location phase_jump = locations[LINK_FIELD_PHASE_JUMP];
        ok = phase_jump.region >= 0;
        if (ok)
            memset(images[phase_jump.region] + phase_jump.offset, 0, phase_jump.bytes);
    }
    if (!ok)
        for (int i = 0; i < n; i++) {
            free(images[i]);
            images[i] = NULL;
        }
    return ok;
}

/* The codec's links into a heap that is gone. Walks a state taken now as a save does, from the encoder's own tables,
 * every link it reads shown to scrub_take. With `restart` (vs_main_initHeap just started the heap over: nothing lives
 * in it yet) every link holding a place in the heap's reservation is set to its owner's mark for none (0 but for a
 * few), again until a walk finds none (a cleared root can stop a walk short of no more, but a walk that stopped early
 * can find more); without, nothing changes and only the links that would not encode are counted. The count found. */
static int resume_kind_now(void);
static size_t scrub_old_heap(scrub_mode mode, int* complete)
{
    *complete = 0;
    if (sizeof(uintptr_t) != sizeof(uint64_t))
        return 0;
    range r[MAX_RANGES];
    const int n = ranges(r);
    uint32_t ids[MAX_RANGES];
    if (!region_ids(r, n, ids))
        return 0;
    char* images[MAX_RANGES] = { 0 };
    scrub_state state = { .images = images, .r = r, .n = n, .restart = mode != SCRUB_COUNT,
        .write = mode == SCRUB_RESTART };
    size_t total = 0;
    for (int pass = 0; pass < 8; pass++) {
        state.stale = 0, state.refusals = 0, state.first_refusal = NULL;
        if (pc_sound_lock)
            pc_sound_lock(); /* the audio thread ticks the driver: not while its state is walked */
        scrub = &state;
        snapshot_heap_scrub = scrub_payload;
        *complete = encoded_images(r, ids, n, resume_kind_now(), images) && !state.refusals;
        if (state.first_refusal && mode == SCRUB_RESTART)
            fprintf(stderr, "[snapshot] %s (and %zu more refused)\n", state.first_refusal, state.refusals - 1);
        snapshot_heap_scrub = NULL;
        scrub = NULL;
        if (pc_sound_lock && pc_sound_unlock)
            pc_sound_unlock();
        for (int i = 0; i < n; i++)
            free(images[i]), images[i] = NULL;
        total += state.stale;
        if (mode != SCRUB_RESTART || !state.stale)
            break;
    }
    return total;
}

/* RPC snapshot {action: "stale"}, nothing changed (scrub_old_heap): how many links the codec knows name a place in the
 * heap's reservation that would not encode (0 whenever the game is sound, after a soft reset too), and how many hold
 * any place in it (what a restart now would clear); each with whether its walk went through every owner. */
size_t pc_snapshot_stale_links(int* complete) { return scrub_old_heap(SCRUB_COUNT, complete); }
size_t pc_snapshot_heap_links(int* complete) { return scrub_old_heap(SCRUB_PREVIEW, complete); }

/* How a state taken now resumes (the header's kind): at the phase loop when the field waits there, with the effect pool
 * encoded when effects are live (they relocate, or the codec refuses them). RESUME_STACK: the field does not wait, and
 * no state is taken (pc_snapshot_point); the in-process tools (hash, census) still read the state then. */
static int resume_kind_now(void)
{
    const int field_wait = &vs_main_phaseFieldWait && vs_main_phaseFieldWait;
    const char* why;
    const int effects = field_wait && pc_snapshot_effect_resume_why ? pc_snapshot_effect_resume_why(&why) : SNAPSHOT_EFFECTS_IDLE;
    if (!field_wait)
        return RESUME_STACK;
    return effects == SNAPSHOT_EFFECTS_IDLE ? RESUME_FIELD : RESUME_EFFECTS;
}

/* The fields since boot by how a state taken at their boundary would resume (C9's gate: none on the saved stack). */
static unsigned kind_fields[3];
static void count_resume_kind(void) { kind_fields[resume_kind_now()]++; }

/* RPC snapshot {action: "kind"}: how a state taken now resumes, and why (the effects' state), and the fields so far by kind. */
int pc_snapshot_resume_kind(char* out, int size)
{
    const int kind = resume_kind_now();
    const char* why = "not at the field wait";
    if (&vs_main_phaseFieldWait && vs_main_phaseFieldWait && pc_snapshot_effect_resume_why)
        pc_snapshot_effect_resume_why(&why);
    return snprintf(out, (size_t)size, "{\"kind\":\"%s\",\"why\":\"%s\",\"fields\":{\"stack\":%u,\"field\":%u,\"effects\":%u}}",
        kind == RESUME_STACK ? "stack" : kind == RESUME_EFFECTS ? "effects" : "field", why,
        kind_fields[RESUME_STACK], kind_fields[RESUME_FIELD], kind_fields[RESUME_EFFECTS]);
}

/* The heap's used extent: its bytes up to the header of the free block that ends it (the free list is in address order,
 * so that is heapA's last; vs_main_initHeap and _growHeap keep the blocks one unit short of the capacity). A save holds
 * these bytes, and a resume zeroes the rest of the capacity: a free block's payload is never read (blocks are handed out
 * zeroed), so the state is the same, and the heap digest is of the same bytes whatever the capacity or the old contents. */
static size_t heap_used_extent(size_t range_size)
{
    if (!&heapA)
        return range_size;
    const vs_main_HeapHeader* last = heapA.prev;
    const uintptr_t base = ROOD_HEAP_BASE;
    const size_t units = snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    if (!last || last == &heapA || (uintptr_t)last < base || ((uintptr_t)last - base) % VS_HEAP_UNIT)
        return range_size;
    const size_t index = ((uintptr_t)last - base) / VS_HEAP_UNIT;
    if (index >= units || last->blockSz != units - index)
        return range_size; /* (no free block ends it: all of it) */
    return (index + 1) * VS_HEAP_UNIT;
}

/* A save's heap by kind (the encoded image `heap` of `extent` bytes, the codecs done: heap_kinds_walk.c): every live
 * block has a kind of the table, and no block of a pointers kind holds an address into a saved region, the game stack
 * or the image (no codec encoded it). Each of those loads where the system places it (the image is position-independent,
 * the overlays' data is where its module loaded), so a resume elsewhere would read the saving process's address. The
 * free blocks are heapA's list (live: the image's links are encoded by now). NULL when the heap may be saved. */
static const char* heap_kinds_saved(const char* heap, size_t extent, const range* r, int n)
{
    static char why[200];
    if (!&heapA || !heap)
        return NULL;
    const uintptr_t base = ROOD_HEAP_BASE;
    const size_t units = extent / VS_HEAP_UNIT;
    unsigned char* is_free = calloc(units / 8 + 1, 1);
    if (!is_free)
        return "no memory for the heap's walk by kind";
    size_t blocks = 0;
    for (const vs_main_HeapHeader* h = heapA.next; h && h != &heapA && blocks++ < units; h = h->next) {
        const uintptr_t at = ((uintptr_t)h - base) / VS_HEAP_UNIT;
        if ((uintptr_t)h >= base && at < units)
            is_free[at / 8] |= (unsigned char)(1u << (at % 8));
    }
    heap_walk_range targets[MAX_RANGES + 2];
    char names[MAX_RANGES][48];
    int count = 0;
    size_t image_size, size;
    const char* image = image_range(&image_size);
    const int moves = heap_walk_image_moves(image); /* (a range in an image that does not move is left out) */
    for (int i = 0; i < n && i < MAX_RANGES; i++) {
        if (!moves && r[i].start >= image && r[i].start + r[i].size <= image + image_size)
            continue;
        snprintf(names[i], sizeof names[i], "%s%s", r[i].name, r[i].section);
        targets[count++] = (heap_walk_range) { r[i].start, r[i].size, names[i] };
    }
    char* stack = pc_game_stack(&size);
    if (stack)
        targets[count++] = (heap_walk_range) { stack, size, "stack" };
    if (moves)
        targets[count++] = (heap_walk_range) { image, image_size, "image" };
    const char* result = heap_kinds_walk_saved(heap, extent, is_free, targets, count, why, sizeof why);
    free(is_free);
    return result;
}

/* A loaded state's heap by kind (its image as the file holds it, the links still encoded): heap_kinds_walk.c. */
static const char* heap_kinds_loaded(const char* heap, size_t extent, const char* free_root)
{
    static char why[120];
    return heap_kinds_walk_loaded(heap, extent, free_root, why, sizeof why);
}

static int write_memory(FILE* f, const range* r, const uint32_t* ids, int n, int resume_kind)
{
    char* images[MAX_RANGES];
    image_refusal = NULL;
    int ok = encoded_images(r, ids, n, resume_kind, images);
    for (int i = 0; i < n && ok; i++)
        if (!strcmp(r[i].name, "heap")) {
            const char* why = heap_kinds_saved(images[i], heap_used_extent(r[i].size), r, n);
            if (why)
                fprintf(stderr, "[snapshot] %s\n", image_refusal = why);
            ok = !why;
        }
    for (int i = 0; i < n && ok; i++)
        ok = write_chunk(f, CHUNK_MEMORY, ids[i], images[i] ? images[i] : r[i].start, strcmp(r[i].name, "heap") ? r[i].size : heap_used_extent(r[i].size));
    for (int i = 0; i < n; i++)
        free(images[i]);
    return ok;
}

static int write_file(const char* path, int kind, char* error, int esize)
{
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
    h.heap_capacity = snapshot_heap_capacity();
    h.reserved = (uint32_t)kind;
    h.mxcsr = pc_snap_boundary.mxcsr;
    h.fpu_cw = pc_snap_boundary.fpu_cw;
    int ok = fwrite(&h, sizeof h, 1, f) == 1;
    if (pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    ok = ok && write_memory(f, r, ids, n, h.reserved);
    if (ok && pc_spu_state_size) {
        int size = pc_spu_state_size();
        void* spu = malloc((size_t)size);
        ok = spu != NULL;
        if (ok) {
            pc_spu_state_save(spu);
            ok = write_chunk(f, CHUNK_SPU, 0, spu, (uint64_t)size);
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
            ok = write_chunk(f, CHUNK_FOG, 0, fog, (uint64_t)size);
        }
        free(fog);
    }
    if (ok && pc_scene_camera_state_size) {
        const int size = pc_scene_camera_state_size();
        void* camera = malloc((size_t)size);
        ok = camera != NULL;
        if (ok) {
            pc_scene_camera_state_save(camera);
            ok = write_chunk(f, CHUNK_CAMERA, 0, camera, (uint64_t)size);
        }
        free(camera);
    }
    char view_why[160] = "";
    if (ok && pc_camera_stick_file_size) {
        const int size = pc_camera_stick_file_size();
        void* view = malloc((size_t)size);
        ok = view != NULL;
        if (ok) {
            pc_camera_stick_file_save(view, h.vsync);
            ok = pc_camera_stick_file_check(view, view_why, (int)sizeof view_why) && /* (or no load would take it) */
                write_chunk(f, CHUNK_VIEW, 0, view, (uint64_t)size);
        }
        free(view);
    }
    if (ok && pc_texmem_state_view) { /* (a buffer for the write only: the host keeps no copy of the texture memory's words) */
        uint8_t* cells = malloc(SC_HEAD + 1024 * 512 * 2);
        ok = cells != NULL;
        if (ok)
            ok = write_chunk(f, CHUNK_TEXMEM, 0, cells, state_cells_pack(pc_texmem_state_view(), 2, cells));
        free(cells);
    }
    size_t log_size;
    char* log = read_log(&log_size);
    if (ok && log)
        ok = write_chunk(f, CHUNK_LOG, 0, log, log_size);
    free(log);
    ok = ok && write_chunk(f, CHUNK_END, 0, NULL, 0);
    ok = !fclose(f) && ok;
    if (!ok || pc_replace_file(part, path)) {
        remove(part);
        if (view_why[0])
            snprintf(error, (size_t)esize, "the view cannot be saved: %s", view_why);
        else if (image_refusal)
            snprintf(error, (size_t)esize, "save refused: %s", image_refusal);
        else
            snprintf(error, (size_t)esize, "writing %s failed", path);
        return -1;
    }
    fprintf(stderr, "[snapshot] saved %s at vsync %u (%d ranges, %s)\n", path, h.vsync, n,
        kind == RESUME_EFFECTS ? "effects" : "field");
    return 0;
}

int pc_snapshot_available(void)
{
    size_t size;
    return pc_game_stack(&size) != NULL;
}

/* Save the game at the field boundary: 0, -1 with `error`, or PC_SNAPSHOT_NOT_NOW outside the field wait. */
extern void pc_hwc_drain(void) __attribute__((weak)); /* hw_cmd.c: the renderer has applied everything posted and its GPU work is done */
__attribute__((noinline)) int pc_snapshot_point(const char* path, char* error, int size)
{
    if (pc_hwc_drain)
        pc_hwc_drain(); /* (the state is read after the renderer's work on it has finished) */
    if (!pc_snapshot_field_owned_safe()) {
        snprintf(error, (size_t)size, "save refused: owned frame live or incomplete unwind");
        return -1;
    }
    if (!pc_snapshot_field_live()) {
        snprintf(error, (size_t)size, "not inside a vsync of the game (pc_tick through pc_vsync_boundary)");
        return -1;
    }
    /* The title's and a load's moments outside the field wait are refused (D4): a state resumes at the phase loop, with the
       heap, port arena and stack where the system places them, never on its saved stack. The callers that save for the
       player's session (the auto-snapshot, a restart) wait for the next field wait. */
    const int kind = resume_kind_now();
    if (kind == RESUME_STACK) {
        snprintf(error, (size_t)size, "%s", PC_SNAPSHOT_NOT_HERE);
        return PC_SNAPSHOT_NOT_NOW;
    }
    return write_file(path, kind, error, size);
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
        else if (h.heap_capacity < ROOD_HEAP_ORIGINAL || h.heap_capacity > ROOD_HEAP_RESERVE)
            reason = "the heap's capacity is out of range";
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
    size_t region_size; /* the region's size: a heap chunk's data is its used extent, padded to this with zeros */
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
    if (h->reserved != RESUME_FIELD && h->reserved != RESUME_EFFECTS) {
        *why = "unknown continuation kind";
        goto fail;
    }
    if (h->mxcsr & 0xffff0000U) {
        *why = "invalid continuation floating-point control";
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
    if (h->heap_capacity < ROOD_HEAP_ORIGINAL || h->heap_capacity > ROOD_HEAP_RESERVE) {
        *why = "the heap's capacity is out of range";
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
    p->chunks = load(path, hp, &p->count, &why);
    loaded* chunks = p->chunks;
    int count = p->count;
    /* The heap's range is as large as the state's capacity: set before the ranges are taken (and put back if the file is refused). */
    const unsigned kept_capacity = (unsigned)snapshot_heap_capacity();
    if (chunks && &vs_main_heapCapacity)
        vs_main_heapCapacity = (unsigned)hp->heap_capacity;
    if (chunks && !pc_heap_commit(((size_t)hp->heap_capacity + 0xFFFu) & ~(size_t)0xFFFu))
        why = "the game heap cannot hold the state's capacity";
    range r[MAX_RANGES];
    int n = ranges(r), have_texmem = 0, camera_chunk = 0, view_chunk = 0, memory_regions = 0;
    uint32_t ids[MAX_RANGES];
    unsigned char seen[MAX_RANGES] = { 0 };
    char* images[MAX_RANGES] = { 0 };
    size_t heap_end = 0; /* a heap saved by its used extent: the id of the header that ends it */
    if (chunks && !region_ids(r, n, ids))
        why = "duplicate snapshot region identity";
    for (int i = 0; chunks && i < count && !why; i++) {
        const chunk* c = &chunks[i].c;
        if (c->tag == CHUNK_MEMORY) {
            int j = 0;
            while (j < n && ids[j] != c->region)
                j++;
            const int heap = j < n && !strcmp(r[j].name, "heap");
            if (j == n || seen[j] || (heap ? c->size > r[j].size : c->size != r[j].size)) {
                why = "invalid named memory region";
                continue;
            }
            if (heap && c->size < r[j].size) { /* its used extent: up to the header of the free block that ends the heap */
                const size_t units = (size_t)hp->heap_capacity / VS_HEAP_UNIT - 1, at = (size_t)c->size / VS_HEAP_UNIT;
                unsigned size = 0;
                if (c->size % VS_HEAP_UNIT == 0 && at >= 1 && at <= units)
                    memcpy(&size, chunks[i].data + c->size - VS_HEAP_UNIT + offsetof(vs_main_HeapHeader, blockSz), sizeof size);
                if (!size || size != units - (at - 1)) {
                    why = "the heap's used extent does not end at its capacity";
                    continue;
                }
                /* Checked and resumed as the whole range, the rest zero: no link or block size read
                   while checking can leave the image, and what is checked is what is written in. */
                char* whole = realloc(chunks[i].data, r[j].size);
                if (!whole) {
                    why = "out of memory";
                    continue;
                }
                memset(whole + c->size, 0, r[j].size - (size_t)c->size);
                chunks[i].data = whole;
                heap_end = at;
            }
            seen[j] = 1;
            memory_regions++;
            chunks[i].region_at = r[j].start;
            chunks[i].region_size = r[j].size;
            images[j] = chunks[i].data;
        } else if (c->tag == CHUNK_TEXMEM) {
            if (!state_cells_check((const uint8_t*)chunks[i].data, (size_t)c->size, 2))
                why = "a damaged texture memory chunk";
            have_texmem = 1;
        } else if (c->tag == CHUNK_CAMERA) {
            if (!pc_scene_camera_state_size || c->size != (uint64_t)pc_scene_camera_state_size())
                why = "a camera chunk of another size";
            camera_chunk = 1;
        } else if (c->tag == CHUNK_VIEW) {
            if (!pc_camera_stick_file_size || c->size != (uint64_t)pc_camera_stick_file_size() || view_chunk)
                why = "a view chunk of another size";
            else {
                static char damaged[200];
                char value[160];
                if (!pc_camera_stick_file_check(chunks[i].data, value, (int)sizeof value)) {
                    snprintf(damaged, sizeof damaged, "a damaged view chunk: %s", value);
                    why = damaged;
                }
            }
            view_chunk = 1;
        } else if (c->tag != CHUNK_SPU && c->tag != CHUNK_FOG && c->tag != CHUNK_TEXT && c->tag != CHUNK_LOG)
            why = "unknown chunk";
    }
    if (chunks && !why && pc_texmem_state_view && !have_texmem)
        why = "no texture memory chunk";
    if (chunks && !why && pc_scene_camera_state_size && !camera_chunk)
        why = "no camera chunk";
    if (chunks && !why && pc_camera_stick_file_size && !view_chunk)
        why = "no view chunk";
    if (chunks && !why && memory_regions != n)
        why = "missing ranges";
    if (chunks && !why) {
        link_location locations[LINK_COUNT];
        link_locations(r, n, locations);
        const link_location loc = locations[LINK_FIELD_CONTINUATION];
        int waiting;
        if (loc.region < 0)
            why = "missing field continuation";
        else {
            memcpy(&waiting, images[loc.region] + loc.offset, sizeof waiting);
            if (waiting != 1)
                why = "invalid field continuation";
        }
        if (!why && heap_end) { /* that header is the free list's last (the list's own check then walks to it) */
            const link_location loc = locations[LINK_HEAP_HEAD];
            snapshot_heap_links root = { 0 };
            if (loc.region >= 0)
                memcpy(&root, images[loc.region] + loc.offset, sizeof root);
            if (root.prev != heap_end)
                why = "the heap's used extent does not end at its last free block";
        }
        const link_location heap = locations[LINK_HEAP], head = locations[LINK_HEAP_HEAD];
        if (!why && heap.region >= 0 && head.region >= 0 && images[heap.region])
            why = heap_kinds_loaded(images[heap.region] + heap.offset, r[heap.region].size - heap.offset,
                images[head.region] + head.offset);
        if (!why)
            why = memory_links(images, locations, r, ids, n, 0, hp->reserved);
    }
    if (chunks && !why && &vs_main_heapCapacity) { /* the capacity the state holds is the header's */
        why = "the heap's capacity differs from the state's";
        for (int j = 0; j < n; j++) {
            uintptr_t at = (uintptr_t)&vs_main_heapCapacity, lo = (uintptr_t)r[j].start;
            unsigned saved;
            if (images[j] && at >= lo && at - lo <= r[j].size - sizeof saved) {
                memcpy(&saved, images[j] + (at - lo), sizeof saved);
                if (saved == hp->heap_capacity)
                    why = NULL;
                break;
            }
        }
    }
    if (why) {
        if (&vs_main_heapCapacity)
            vs_main_heapCapacity = kept_capacity;
        discard(p);
    }
    return why;
}

/* Write a prepared snapshot in and free its chunks. Guest memory is written
 * before the SPU is checked, so a failure there exits. */
static uint16_t restored_texmem[1024 * 512]; /* a state file's texture memory (CHUNK_TEXMEM) */
static int have_texmem;
static void apply(prepared* p, const char* path, int replay_log)
{
    have_texmem = 0;
    if (pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    for (int i = 0; i < p->count; i++) {
        const chunk* c = &p->chunks[i].c;
        char* data = p->chunks[i].data;
        if (c->tag == CHUNK_MEMORY) {
            memcpy(p->chunks[i].region_at, data, p->chunks[i].region_size); /* (a heap's extent padded to it) */
        } else if (c->tag == CHUNK_SPU) {
            if (!pc_spu_state_load || !pc_spu_state_load(data, (int)c->size)) {
                fprintf(stderr, "[snapshot] cannot resume %s: the SPU state does not fit\n", path);
                exit(1); /* guest memory is already written */
            }
        } else if (c->tag == CHUNK_TEXMEM) {
            have_texmem = state_cells_unpack((const uint8_t*)data, (size_t)c->size, 2, restored_texmem);
        } else if (c->tag == CHUNK_FOG) {
            if (pc_fog_state_load && !pc_fog_state_load(data, (int)c->size))
                fprintf(stderr, "[snapshot] the interactive fog's state does not fit: it starts at rest\n");
        } else if (c->tag == CHUNK_CAMERA) {
            pc_scene_camera_state_load(data); /* (its size checked when the file was read) */
        } else if (c->tag == CHUNK_VIEW) {
            pc_camera_stick_file_load(data, p->h.vsync); /* (checked when the file was read) */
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
    if (pc_ui_state_replaced)
        pc_ui_state_replaced();
    if (pc_save_picture_restored)
        pc_save_picture_restored(); /* (a save's picture asked for in the abandoned timeline) */
    if (pc_hw_forget_timeline)
        pc_hw_forget_timeline();
    if (pc_gte_clear_projection_log)
        pc_gte_clear_projection_log();
    if (have_texmem && pc_hwc_resync_texmem) /* (the renderer's store is rebuilt from the state's cells; what a primitive drew is the game's to draw again) */
        pc_hwc_resync_texmem(restored_texmem);
    else if (pc_hwc_resync)
        pc_hwc_resync();
}

/* The normal game entry reaches this on the fresh game stack. */
int pc_snapshot_enter_restored_phase(void)
{
    if (!restore_explicit_field)
        return 0;
    __asm__ volatile ("ldmxcsr %0; fldcw %1" : : "m"(pc_snap_boundary.mxcsr), "m"(pc_snap_boundary.fpu_cw));
    return 1;
}

/* Start the game over on a fresh stack: it enters the restored field at the phase loop (pc_snapshot_enter_restored_phase). */
static __attribute__((noreturn)) void enter_saved(const prepared* p)
{
    memset(&pc_snap_boundary, 0, sizeof pc_snap_boundary);
    pc_snap_boundary.mxcsr = p->h.mxcsr;
    pc_snap_boundary.fpu_cw = p->h.fpu_cw;
    restore_explicit_field = 1;
    return_to_host(host_restore_return);
}

static const char* requested_snapshot(int* strict)
{
    const char* path = getenv("ROOD_SNAPSHOT");
    *strict = path && *path;
    if (*strict)
        return path;
    path = getenv("ROOD_RESUME");
    if (!path || !*path || !strcmp(path, "0"))
        return NULL;
    return !strcmp(path, "1") ? pc_snapshot_autosave_path() : path;
}

/* Called by main instead of starting the game, after the window, audio and
 * overlay statics are initialised. ROOD_SNAPSHOT: resumes or exits with the
 * reason. ROOD_RESUME: resumes when the file fits this build, else returns
 * (the game boots). Does not return when it resumes. */
void pc_snapshot_resume_if_requested(void)
{
    int strict;
    const char* path = requested_snapshot(&strict);
    if (!path)
        return;
    static prepared p;
    const char* why = prepare(path, &p);
    if (why) {
        fprintf(stderr, "[snapshot] cannot resume %s: %s\n", path, why);
        if (strict)
            exit(1);
        fprintf(stderr, "[snapshot] booting normally\n");
        return;
    }
    /* This runs on the game thread's host stack, not the game's: no side stack. */
    apply(&p, path, 1);
    if (pc_rpc_restored)
        pc_rpc_restored();
    if (pc_window_resumed)
        pc_window_resumed(p.h.vsync);
    /* The player's resume runs on, as it was (RPC restart {paused} keeps it paused). */
    const char* keep_paused = getenv("ROOD_RESUME_PAUSED");
    if (!strict && pc_rpc_set_paused && !(keep_paused && !strcmp(keep_paused, "1")))
        pc_rpc_set_paused(0);
    fprintf(stderr, "[snapshot] resumed %s at vsync %u\n", path, p.h.vsync);
    fflush(stderr);
    enter_saved(&p);
}

/* ---- loading in this process (the player's Load state) ---- */
/* Replace the game stack from the host stack, or from a side stack when a
 * reload callback or a window event requests a load on the game stack. */
#define SIDE_STACK (1u << 20)
static prepared pending;
static char pending_path[1024];
static __attribute__((noreturn)) void load_pending(void)
{
    apply(&pending, pending_path, 0);
    if (pc_input_rewound)
        pc_input_rewound(); /* a replay seeks again; held RPC input is dropped */
    fprintf(stderr, "[snapshot] loaded %s (saved at vsync %u)\n", pending_path, pending.h.vsync);
    fflush(stderr);
    enter_saved(&pending);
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
    const char* why = stack ? prepare(path, &pending) : "the game has no stack of its own";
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
 * (the arenas, native game statics, overlays, VRAM), for comparisons.
 * encoded (the RPC's default; raw: true asks for the bytes in place): of the
 * regions as a state file holds them (links as region and offset,
 * encoded_images), so two processes with their arenas at other addresses
 * hash one game state alike; "encoded":false if a link does not encode (the
 * raw hashes are given then). */
int pc_snapshot_hash(char* out, int size, int encoded)
{
    if (pc_hwc_drain)
        pc_hwc_drain();
    range r[MAX_RANGES];
    int n = ranges(r);
    uint32_t ids[MAX_RANGES];
    char* images[MAX_RANGES] = { 0 };
    if (encoded && pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    const int sound_locked = encoded && pc_sound_lock;
    encoded = encoded && sizeof(uintptr_t) == sizeof(uint64_t) && region_ids(r, n, ids) &&
        encoded_images(r, ids, n, resume_kind_now(), images);
    if (sound_locked && pc_sound_unlock)
        pc_sound_unlock();
    uint64_t state = FNV0, overlays = FNV0, heap = FNV0;
    for (int i = 0; i < n; i++) {
        const void* bytes = images[i] ? images[i] : r[i].start;
        if (!strcmp(r[i].name, "heap")) /* its used extent, as a save holds it */
            heap = fnv_guard_free(bytes, heap_used_extent(r[i].size), FNV0);
        else if (r[i].name[0] == 's') /* state_data, state_bss */
            state = fnv_guard_free(bytes, r[i].size, state);
        else
            overlays = fnv_guard_free(bytes, r[i].size, overlays);
        free(images[i]);
    }
    return snprintf(out, (size_t)size,
        "{\"heap\":\"%016llx\",\"state\":\"%016llx\","
        "\"overlays\":\"%016llx\",\"images\":\"%016llx\",\"vsync\":%u,\"code_key\":\"%016llx\","
        "\"layout_key\":\"%016llx\",\"guard_free\":true,\"encoded\":%s}",
        (unsigned long long)heap, (unsigned long long)state,
        (unsigned long long)overlays, (unsigned long long)pc_vram_images_digest(FNV0),
        pc_vsync_count(), (unsigned long long)code_key(), (unsigned long long)layout_key(), encoded ? "true" : "false");
}

extern const char* vs_main_heapKindName(unsigned int) __attribute__((weak));
/* The heap blocks' allocation sites (main.c heap_note_site, with ROOD_HEAP_KIND_SCAN): by the block's unit in the heap,
 * the host's own memory (no state). The census names a listed word's block by them. */
static const void** heap_sites;
static size_t heap_site_units;

void pc_snapshot_heap_block_site(const void* block, const void* site)
{
    const size_t unit = (size_t)((const char*)block - (const char*)(uintptr_t)ROOD_HEAP_BASE) / VS_HEAP_UNIT;
    if (unit >= heap_site_units) {
        size_t units = heap_site_units ? heap_site_units : 1u << 16;
        while (units <= unit)
            units *= 2;
        const void** grown = realloc(heap_sites, units * sizeof *grown);
        if (!grown)
            return;
        memset(grown + heap_site_units, 0, (units - heap_site_units) * sizeof *grown);
        heap_sites = grown, heap_site_units = units;
    }
    heap_sites[unit] = site;
}

/* The heap block holding `offset` (from the heap's start): its header's offset, or -1 (free space or past the end). */
static long long heap_block_at(size_t offset)
{
    if (!&heapA || !&vs_main_heapCapacity)
        return -1;
    const vs_main_HeapHeader* const start = (const vs_main_HeapHeader*)(uintptr_t)ROOD_HEAP_BASE;
    const vs_main_HeapHeader* at = start;
    const vs_main_HeapHeader* const end = start + snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
    while (at < end && at->blockSz && at->blockSz <= (size_t)(end - at)) {
        const size_t from = (size_t)((const char*)at - (const char*)start);
        if (offset < from + (size_t)at->blockSz * VS_HEAP_UNIT)
            return offset >= from + VS_HEAP_UNIT ? (long long)from : -1;
        at += at->blockSz;
    }
    return -1;
}

/* RPC snapshot {action: "census"}: the raw pointers a state taken now would hold. Each 4-aligned 8-byte word of every region, as a
 * file holds it (encoded_images), whose value is an address in a saved region, the game stack or the game image: a
 * pointer no link encodes. "moved" counts those into the heap, the port arena and the stack, which a resume (the arenas
 * where the system places them) leaves pointing at the old place; the rest point into the image and its statics
 * (by_target), which a resume of a position-independent image leaves pointing at the old place too. Words in the payload of a free heap block are counted apart ("free": stale bytes, read by no one until
 * the block is handed out and written). So are the heap's words that their block's type declares as numbers ("numbers"), which only read
 * as an address (heap_kinds_walk.h heap_walk_numbers_at). The first `limit` moved words are listed (snapshot_census_smoke.py names them), or
 * with `pinned` the first `limit` words into the image and its statics, after the first `before` (pages). */
int pc_snapshot_census(char* out, int size, int before, int limit, int pinned)
{
    if (pc_hwc_drain)
        pc_hwc_drain();
    range r[MAX_RANGES + 2];
    int n = ranges(r);
    uint32_t ids[MAX_RANGES];
    char* images[MAX_RANGES] = { 0 };
    const int kind = resume_kind_now();
    if (pc_sound_lock)
        pc_sound_lock(); /* the audio thread ticks the driver: not while its state is copied */
    const int encoded = region_ids(r, n, ids) && encoded_images(r, ids, n, kind, images);
    if (pc_sound_unlock)
        pc_sound_unlock();
    if (!encoded)
        return snprintf(out, (size_t)size, "{\"error\":\"a link does not encode (the log says which)\"}");
    int targets = n;
    size_t stack_size;
    char* stack = pc_game_stack(&stack_size);
    if (stack)
        r[targets++] = (range) { stack, stack_size, "stack", "" };
    size_t image_size;
    char* image = image_range(&image_size);
    r[targets++] = (range) { image, image_size, "image", "" };
    int count = 0, listed = 0, moved = 0, numbers = 0, by_target[MAX_RANGES + 2] = { 0 };
    int used = snprintf(out, (size_t)size, "{\"kind\":\"%s\",\"words\":[",
        kind == RESUME_STACK ? "stack" : kind == RESUME_EFFECTS ? "effects" : "field");
    for (int i = 0; i < n; i++) {
        const char* bytes = images[i] ? images[i] : r[i].start;
        const size_t skip = (4 - ((uintptr_t)r[i].start & 3)) & 3;
        for (size_t at = skip; at + 8 <= r[i].size; at += 4) { /* (4-aligned: the PS1 layouts pack pointers into 4-byte slots) */
            uintptr_t word;
            memcpy(&word, bytes + at, sizeof word);
            if (!word)
                continue;
            int t = 0;
            while (t < targets && !(word >= (uintptr_t)r[t].start && word - (uintptr_t)r[t].start < r[t].size))
                t++;
            if (t == targets)
                continue;
            const long long block = i == 0 ? heap_block_at(at) : -1;
            if (block >= 0 && heap_walk_numbers_at(((const vs_main_HeapHeader*)(r[0].start + block))->kind, at - (size_t)block - VS_HEAP_UNIT)) {
                numbers++;
                continue;
            }
            const int is_moved = t < 2 || !strcmp(r[t].name, "stack"); /* heap, port, stack: what a resume elsewhere moves */
            count++;
            by_target[t]++;
            moved += is_moved;
            if (is_moved != pinned && before > 0)
                before--; /* (an earlier page's) */
            else if (is_moved != pinned && listed < limit && used < size - 300) {
                used += snprintf(out + used, (size_t)(size - used),
                    "%s{\"at\":%llu,\"region\":\"%s%s\",\"offset\":%zu,\"to\":\"%s%s\",\"to_offset\":%llu,\"to_at\":%llu}",
                    listed++ ? "," : "", (unsigned long long)((uintptr_t)r[i].start + at), r[i].name, r[i].section, at,
                    r[t].name, r[t].section, (unsigned long long)(word - (uintptr_t)r[t].start), (unsigned long long)word);
                if (i == 0) {
                    /* a heap word: its block's kind, the word's offset in it, and where the block was made (when kept) */
                    if (block >= 0) {
                        const vs_main_HeapHeader* h = (const vs_main_HeapHeader*)(r[0].start + block);
                        const size_t unit = (size_t)block / VS_HEAP_UNIT + 1;
                        const char* kind_name = vs_main_heapKindName ? vs_main_heapKindName(h->kind) : NULL;
                        used--; /* (into the word's object) */
                        used += snprintf(out + used, (size_t)(size - used), ",\"kind\":\"%s\",\"in_block\":%llu,\"site\":%llu}",
                            kind_name ? kind_name : "?", (unsigned long long)(at - (size_t)block - VS_HEAP_UNIT),
                            (unsigned long long)(uintptr_t)(unit < heap_site_units ? heap_sites[unit] : NULL));
                    }
                }
            }
        }
    }
    for (int i = 0; i < n; i++)
        free(images[i]);
    used += snprintf(out + used, (size_t)(size - used), "],\"count\":%d,\"moved\":%d,\"numbers\":%d,\"by_target\":{", count, moved, numbers);
    for (int t = 0, first = 1; t < targets && used < size - 80; t++)
        if (by_target[t]) {
            used += snprintf(out + used, (size_t)(size - used), "%s\"%s%s\":%d", first ? "" : ",", r[t].name, r[t].section, by_target[t]);
            first = 0;
        }
    return used + snprintf(out + used, (size_t)(size - used), "}}");
}

/* The heap census by kind's test of a claim (game_heap_kinds.h): a block whose kind holds plain words has none that is an
 * address in a saved region, the game stack or the image, as the census above finds them (each 4-aligned 8-byte word).
 * Seen two ways: every live block when RPC heap {action: "kinds", scan: true} asks, and, with ROOD_HEAP_KIND_SCAN on
 * (main.c), every block as it is freed, so a block a call takes and frees again is tested too. What the frees saw is
 * kept here (the host's: no state) until the next scan reports it. */
extern unsigned int vs_main_heapKindHolds(unsigned int) __attribute__((weak));
enum { SCAN_KINDS = 1024 };
typedef struct {
    unsigned blocks, hits;
    unsigned long long bytes;
    size_t first_at;     /* the first address's offset in its block */
    uintptr_t first;     /* and its value */
    const char* region;  /* where it points */
} kind_scan;
static kind_scan freed_scans[SCAN_KINDS];

typedef struct {
    range r[MAX_RANGES + 2];
    int n;
} scan_targets;

static void targets_now(scan_targets* t)
{
    t->n = ranges(t->r);
    size_t size;
    char* stack = pc_game_stack(&size);
    if (stack)
        t->r[t->n++] = (range) { stack, size, "stack", "" };
    char* image = image_range(&size);
    t->r[t->n++] = (range) { image, size, "image", "" };
}

static void scan_block(const scan_targets* t, const char* block, size_t bytes, kind_scan* s)
{
    s->blocks++;
    s->bytes += bytes;
    const size_t skip = (4 - ((uintptr_t)block & 3)) & 3;
    for (size_t at = skip; at + 8 <= bytes; at += 4) {
        uintptr_t word;
        memcpy(&word, block + at, sizeof word);
        if (!word)
            continue;
        for (int i = 0; i < t->n; i++)
            if (word >= (uintptr_t)t->r[i].start && word - (uintptr_t)t->r[i].start < t->r[i].size) {
                if (!s->hits++)
                    s->first_at = at, s->first = word, s->region = t->r[i].name;
                break;
            }
    }
}

static int plain_kind(unsigned kind)
{
    return kind && kind < SCAN_KINDS && vs_main_heapKindHolds && vs_main_heapKindHolds(kind) == VS_HEAP_HOLDS_plain;
}

void pc_snapshot_heap_block_freed(const void* block, unsigned bytes, unsigned kind)
{
    if (!plain_kind(kind))
        return;
    scan_targets t;
    targets_now(&t);
    scan_block(&t, block, bytes, &freed_scans[kind]);
}

/* {"scan":{kind:{"holds", "live", "freed", "bytes", "hits", "first"...}}}: the plain kinds' blocks now, and those the frees
 * saw since the last scan (then forgotten). */
int pc_snapshot_heap_kind_scan(char* out, int size)
{
    static kind_scan live[SCAN_KINDS];
    memset(live, 0, sizeof live);
    scan_targets t;
    targets_now(&t);
    if (&heapA && &vs_main_heapCapacity) {
        const vs_main_HeapHeader* at = (const vs_main_HeapHeader*)(uintptr_t)ROOD_HEAP_BASE;
        const vs_main_HeapHeader* const end = at + snapshot_heap_capacity() / VS_HEAP_UNIT - 1;
        const vs_main_HeapHeader* next_free = heapA.next;
        while (at < end && at->blockSz && at->blockSz <= (size_t)(end - at)) {
            if (at == next_free)
                next_free = next_free->next;
            else if (plain_kind(at->kind))
                scan_block(&t, (const char*)(at + 1), (size_t)(at->blockSz - 1) * VS_HEAP_UNIT, &live[at->kind]);
            at += at->blockSz;
        }
    }
    int used = snprintf(out, (size_t)size, "{");
    for (unsigned k = 1, first = 1; k < SCAN_KINDS && used < size - 300; k++) {
        const kind_scan* l = &live[k];
        const kind_scan* f = &freed_scans[k];
        if (!l->blocks && !f->blocks)
            continue;
        const kind_scan* hit = l->hits ? l : f;
        used += snprintf(out + used, (size_t)(size - used),
            "%s\"%s\":{\"live\":%u,\"freed\":%u,\"bytes\":%llu,\"hits\":%u", first ? "" : ",", vs_main_heapKindName(k),
            l->blocks, f->blocks, l->bytes + f->bytes, l->hits + f->hits);
        if (hit->hits)
            used += snprintf(out + used, (size_t)(size - used), ",\"first_at\":%zu,\"first\":%llu,\"to\":\"%s\"", hit->first_at,
                (unsigned long long)hit->first, hit->region);
        used += snprintf(out + used, (size_t)(size - used), "}");
        first = 0;
    }
    memset(freed_scans, 0, sizeof freed_scans);
    return used + snprintf(out + used, (size_t)(size - used), "}");
}
#endif
