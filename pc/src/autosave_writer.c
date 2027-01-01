/* Writes an autosave off the game's thread (autosave_writer.h). */
#include "autosave_writer.h"
#include "ui/container_store.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>

static struct {
    pc_game_save* save;
    pc_store* storage;
    char dir[512];
    int files, result, file;
} job;
static enum { IDLE, RUNNING, ENDED } state; /* the game's thread's */
static atomic_int written;
static pthread_t thread;

/* the bigger bag's file beside the autosave (bigbag_file.c); nothing is held for it in a build without the bag */
extern void pc_bigbag_auto_saved(int file) __attribute__((weak));

static void* write_job(void* unused)
{
    (void)unused;
    job.result = pc_native_save_auto_write(job.dir, job.files, job.save, job.storage, &job.file);
    if (job.result == PC_AUTOSAVE_WRITTEN && pc_bigbag_auto_saved)
        pc_bigbag_auto_saved(job.file);
    atomic_store(&written, 1);
    return NULL;
}

void pc_autosave_wait(void)
{
    if (state != RUNNING)
        return;
    pthread_join(thread, NULL);
    state = ENDED;
}

unsigned pc_autosave_new_journey(void)
{
    struct timespec now;
    unsigned id;
    do { /* (0 to 2 are the file menu's own states) */
        clock_gettime(CLOCK_REALTIME, &now);
        unsigned long long mixed = ((unsigned long long)now.tv_sec * 1000000000u + (unsigned long long)now.tv_nsec) * 0x9E3779B97F4A7C15u;
        id = (unsigned)(mixed >> 32);
    } while (id < 3);
    return id;
}

int pc_autosave_files(void) { return state == IDLE ? 0 : job.files; }

int pc_autosave_open(pc_game_save** save, pc_store** storage)
{
    if (state != IDLE)
        return 0;
    if (!job.save)
        job.save = pc_game_save_copy(NULL);
    if (!job.storage)
        job.storage = calloc(1, sizeof *job.storage);
    *save = job.save;
    *storage = job.storage;
    return job.save && job.storage;
}

void pc_autosave_start(int files)
{
    static int waits_at_exit;
    job.files = files;
    job.file = 0;
    job.result = PC_AUTOSAVE_FAILED;
    state = ENDED;
    if (pc_native_save_auto_dir(job.dir, sizeof job.dir))
        return;
    if (!waits_at_exit) {
        waits_at_exit = 1;
        atexit(pc_autosave_wait);
    }
    atomic_store(&written, 0);
    if (!pthread_create(&thread, NULL, write_job, NULL))
        state = RUNNING;
}

int pc_autosave_take(int* result, int* file)
{
    if (state == RUNNING && atomic_load(&written))
        pc_autosave_wait();
    if (state != ENDED)
        return 0;
    state = IDLE;
    *result = job.result;
    *file = job.file;
    return 1;
}
