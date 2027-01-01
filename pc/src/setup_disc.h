#ifndef SETUP_DISC_H
#define SETUP_DISC_H
/* Checking the player's disc image and unpacking it into the tree the game reads (setup_disc.c): the first-run setup's work, without a
 * screen. Paths are UTF-8 on every system. pc/docs/plans/2026-12-11-first-run-setup-plan.md */
#ifdef __cplusplus
extern "C" {
#endif

enum pc_setup_result {
    PC_SETUP_OK,
    PC_SETUP_NO_FILE,          /* no such image, or it does not open */
    PC_SETUP_ISO,              /* 2048-byte sectors */
    PC_SETUP_NOT_RAW,          /* anything else that is not 2352-byte sectors */
    PC_SETUP_WRONG_RELEASE,    /* another disc: `serial` ("" when it says none) */
    PC_SETUP_STARTUP_MISMATCH, /* `mismatched` of the files the game checks at start-up differ */
    PC_SETUP_BAD_FILE,         /* `path` differs from the original, or lies past the image's end (`cut_short`) */
    PC_SETUP_NO_SPACE,         /* `bytes_needed` more have to fit */
    PC_SETUP_WRITE_FAILED,     /* the folder or a file (`path`) cannot be written */
    PC_SETUP_CANCELLED
};

struct pc_setup_report {
    enum pc_setup_result result;
    char serial[16]; /* "SLUS-01040" */
    int mismatched;
    int cut_short;
    int files; /* unpacked, or checked again: how many the tree has */
    int unpacked_file; /* BAD_FILE, NO_FILE: `path` is one of the tree's, not of the image */
    char path[256]; /* NO_FILE: the .bin a .cue names, when it is that one that is missing */
    unsigned long long bytes_needed;
};

/* Whether `image` (a raw .bin, or the .cue that names it) is the disc the game was written for: its sectors, its release, the start-up
 * files and its length. Reads a few MB. */
enum pc_setup_result pc_setup_check(const char* image, struct pc_setup_report* out);

/* Called on the thread that unpacks, at least once a file and once a MB: `done` of `total` bytes of the tree are there. */
typedef void (*pc_setup_progress)(void* user, unsigned long long done, unsigned long long total, const char* path);

/* Checks the image, then writes every file and stream of the disc to <root>/data, each under a temporary name until its SHA-256 is the
 * original's, and last the marker <root>/data/.unpacked. A file already there and right is kept, so a stopped unpack goes on where it was.
 * While it runs, and after any result but OK, there is no marker. *cancel (may be NULL) stops it. */
enum pc_setup_result pc_setup_unpack(const char* image, const char* root, pc_setup_progress progress, void* user,
    const volatile int* cancel, struct pc_setup_report* out);

/* Reads the whole tree in <root>/data again: OK, or the first file (`path`) that is gone or differs, and then the marker goes too, so that
 * nothing takes the tree for a whole one. */
enum pc_setup_result pc_setup_verify(const char* root, pc_setup_progress progress, void* user, const volatile int* cancel,
    struct pc_setup_report* out);
int pc_setup_tree_files(void); /* how many files a whole tree has */

/* The result in one sentence for the player, saying what to do (a static buffer: one thread at a time). */
const char* pc_setup_message(const struct pc_setup_report* r);

/* The result's name: "OK", "WRONG_RELEASE". */
const char* pc_setup_result_name(enum pc_setup_result result);

/* Whether <root>/data has the marker of a whole tree of this build's catalog. */
int pc_setup_tree_marked(const char* root);

/* `rood --setup ...` (boot_runtime.c): JSON lines on stdout; the process's exit status, 0 only when it went well. */
int pc_setup_command(int argc, char** argv);

#ifdef __cplusplus
}
#endif
#endif
