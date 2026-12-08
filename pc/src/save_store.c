/* Bounded reads and atomic publication for opaque save payloads. */
#include "save_store.h"
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#define O_BINARY 0
#endif
#include "platform.h"

int ss_mkdirs(const char* path)
{
    char buf[640];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof buf)
        return -1;
    memcpy(buf, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (buf[i] != '/' && buf[i] != '\\' && buf[i] != 0)
            continue;
#ifdef _WIN32
        if (i == 2 && buf[1] == ':')
            continue; /* the drive ("C:"): Windows' mkdir says "access denied" for it, not EEXIST */
#endif
        char c = buf[i];
        buf[i] = 0;
        if (pc_mkdir(buf) && errno != EEXIST)
            return -1;
        buf[i] = c;
    }
    struct stat st;
    return !stat(path, &st) && S_ISDIR(st.st_mode) ? 0 : -1;
}

static int publish_new(const char* temp, const char* path)
{
#ifdef _WIN32
    if (MoveFileExA(temp, path, MOVEFILE_WRITE_THROUGH))
        return 0;
    DWORD error = GetLastError();
    errno = error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? EEXIST : EIO;
    return -1;
#else
    if (link(temp, path))
        return -1;
    return unlink(temp);
#endif
}

static int payload_write(const char* path, const void* data, size_t size, int replace)
{
    static atomic_uint sequence;
    char temp[700];
    int fd;
    do {
        int length = snprintf(temp, sizeof temp, "%s.%lu.%u.tmp", path,
            (unsigned long)getpid(), atomic_fetch_add_explicit(&sequence, 1, memory_order_relaxed));
        if (length < 0 || (size_t)length >= sizeof temp)
            return -1;
        fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0600);
    } while (fd < 0 && errno == EEXIST);
    if (fd < 0)
        return -1;
    FILE* f = fdopen(fd, "wb");
    int ok = 0;
    if (f) {
        ok = fwrite(data, 1, size, f) == size && fflush(f) == 0;
#ifdef _WIN32
        ok = ok && _commit(fd) == 0;
#else
        ok = ok && fsync(fd) == 0;
#endif
        ok = fclose(f) == 0 && ok;
    } else {
        close(fd);
    }
    ok = ok && (replace ? pc_replace_file(temp, path) : publish_new(temp, path)) == 0;
    if (!ok) {
        int saved_errno = errno;
        remove(temp);
        errno = saved_errno;
    }
    return ok ? 0 : -1;
}

int ss_payload_write(const char* path, const void* data, size_t size)
{
    return payload_write(path, data, size, 1);
}

int ss_payload_create(const char* path, const void* data, size_t size)
{
    return payload_write(path, data, size, 0);
}

int ss_payload_read(const char* path, size_t limit, unsigned char** data, size_t* size)
{
    FILE* f = fopen(path, "rb");
    long n;
    unsigned char* buf = NULL;

    if (!f)
        return -1;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || (size_t)n > limit || (size_t)n == SIZE_MAX
        || fseek(f, 0, SEEK_SET)
        || !(buf = malloc((size_t)n + 1)) || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);
    buf[n] = 0;
    *data = buf;
    *size = (size_t)n;
    return 0;
}
