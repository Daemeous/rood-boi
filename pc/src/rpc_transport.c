/* The developer RPC's transport (T1 W2: pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md).
 *
 * The socket work runs on a thread of its own: the listener (ROOD_RPC: a Unix socket path, or tcp:PORT[:TOKEN] on the loopback
 * interface), accepting connections, reading them, cutting their bytes into request lines, a TCP connection's auth, and writing the
 * replies as each connection takes them. The requests themselves are dev_rpc.c's: a method that needs the game's state is served on
 * the game's thread at the field boundary (pc_rpc_poll), which takes the lines queued here and queues its replies back; one that needs
 * none is answered here, on this thread, as soon as it is read (T1 W3: pc_rpc_transport_host, dev_rpc.c's rpc_methods), unless its
 * connection still has requests the game has not served (it then waits its turn in the queue, so each connection's replies come in
 * the order it asked). A lock guards only the two queues and the connections' open state, never a request's handling, so neither
 * thread waits on the other's work: a client that stops reading a large reply, or sends half a line, holds its own connection and
 * nothing else.
 *
 * A host unit (build_boot.py HOST_UNITS): an engine reload keeps the thread, the connections and what is queued either way. */
#define _GNU_SOURCE
#include "rpc_transport.h"
#include "rpc_json.h"
#include "pc_paths.h"
#include "platform.h" /* pc_replace_file, pc_thread_name */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <sddl.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#endif

#define LINE_MAX_BYTES 262144 /* a request line (the rooms list and lighting layers fit) */
#define QUEUED_LINES_MAX 4096 /* a connection's requests not yet taken: more wait in its socket */
#define UNSENT_MAX ((size_t)64 << 20) /* a connection's replies not yet written: its requests wait in its socket meanwhile */

/* ---- socket calls: POSIX descriptors, or Winsock sockets (kept in ints; Windows socket handles fit 32 bits) ---- */
#ifdef _WIN32
static long sock_recv(int fd, char* buffer, size_t size) { return recv((SOCKET)fd, buffer, (int)size, 0); }
static long sock_send(int fd, const char* text, size_t size) { return send((SOCKET)fd, text, (int)size, 0); }
static void sock_close(int fd) { closesocket((SOCKET)fd); }
static int sock_retry(void) { return 0; }
static int sock_would_block(void) { return WSAGetLastError() == WSAEWOULDBLOCK; }
static void sock_nonblocking(int fd)
{
    u_long on = 1;
    ioctlsocket((SOCKET)fd, FIONBIO, &on);
}
static int sock_accept(int fd)
{
    SOCKET s = accept((SOCKET)fd, NULL, NULL);
    if (s == INVALID_SOCKET)
        return -1;
    sock_nonblocking((int)s);
    return (int)s;
}
#else
static long sock_recv(int fd, char* buffer, size_t size) { return recv(fd, buffer, size, 0); }
static long sock_send(int fd, const char* text, size_t size) { return send(fd, text, size, MSG_NOSIGNAL); }
static void sock_close(int fd) { close(fd); }
static int sock_retry(void) { return errno == EINTR; }
static int sock_would_block(void) { return errno == EAGAIN || errno == EWOULDBLOCK; }
static void sock_nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
static int sock_accept(int fd) { return accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC); }
#endif

/* ---- state ---- */
struct bytes {
    char* data;
    size_t used, size;
};
static int bytes_append(struct bytes* b, const char* text, size_t length)
{
    if (b->used + length > b->size) {
        size_t size = b->size ? b->size : 4096;
        while (size < b->used + length)
            size *= 2;
        char* grown = realloc(b->data, size);
        if (!grown)
            return 0;
        b->data = grown, b->size = size;
    }
    memcpy(b->data + b->used, text, length);
    b->used += length;
    return 1;
}
static void bytes_free(struct bytes* b)
{
    free(b->data);
    memset(b, 0, sizeof *b);
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t arrived = PTHREAD_COND_INITIALIZER; /* a request was queued */
static pthread_cond_t written = PTHREAD_COND_INITIALIZER; /* the RPC thread wrote what it could */
static struct slot {
    /* guarded by lock */
    int fd; /* -1: no connection (the RPC thread sets it) */
    unsigned serial;
    struct bytes pending; /* replies the game queued, not yet taken by the RPC thread */
    int queued;           /* its requests not yet taken by the game */
    int owed;             /* its requests queued to the game and not yet served (pc_rpc_transport_done) */
    size_t unsent;        /* pending + out, for the backpressure */
    /* the RPC thread's own */
    int authed;
    size_t used;
    char in[LINE_MAX_BYTES];
    struct bytes out;
    size_t sent;
} slots[PC_RPC_PEERS];
static struct request {
    pc_rpc_peer peer;
    char* line;
} * requests;
static size_t requests_head, requests_used, requests_size;
static int listener = -1, listener_tcp, started, running;
static char tcp_token[129]; /* explicit or securely generated; TCP always requires auth */
static unsigned serials;
static pthread_t thread;
static pthread_mutex_t host_lock = PTHREAD_MUTEX_INITIALIZER; /* held while a line is answered here, and to change answer */
static pc_rpc_host_answer host_answer;
#ifdef _WIN32
static int wake_socket = -1; /* a UDP socket connected to itself: a datagram wakes the thread's select */
#else
static int wake_pipe[2] = { -1, -1 };
#endif

static void wake(void)
{
    char c = 1;
#ifdef _WIN32
    send((SOCKET)wake_socket, &c, 1, 0);
#else
    ssize_t ignored = write(wake_pipe[1], &c, 1); /* (a full pipe has woken it already) */
    (void)ignored;
#endif
}
static void drain_wake(void)
{
    char buffer[64];
#ifdef _WIN32
    while (recv((SOCKET)wake_socket, buffer, sizeof buffer, 0) > 0) {
    }
#else
    while (read(wake_pipe[0], buffer, sizeof buffer) > 0) {
    }
#endif
}
static pc_rpc_peer peer_of(int slot) { return slots[slot].serial * PC_RPC_PEERS + (unsigned)slot; }

/* ROOD_TEST_RPC_IO_STALL=ms:every (tests: rpc_io_stall_smoke.py): the RPC thread sleeps ms every that many reads that got bytes,
 * as a slow socket would hold whoever does the socket work. Each stall is logged. */
static void io_stall(void)
{
    static int ms = -1, every, reads, stalls;
    if (ms < 0) {
        const char* v = getenv("ROOD_TEST_RPC_IO_STALL");
        ms = v && sscanf(v, "%d:%d", &ms, &every) == 2 && ms > 0 && every > 0 ? ms : 0;
    }
    if (ms && ++reads % every == 0) {
        struct timespec at = { ms / 1000, (long)(ms % 1000) * 1000000L };
        nanosleep(&at, NULL);
        fprintf(stderr, "[test] rpc transport stall %d (%d ms)\n", ++stalls, ms);
    }
}

/* ---- the queues ---- */
static void queue_request(int slot, const char* line, size_t length)
{
    char* copy = malloc(length + 1);
    if (!copy)
        return;
    memcpy(copy, line, length);
    copy[length] = 0;
    pthread_mutex_lock(&lock);
    if (requests_used == requests_size && requests_head) {
        memmove(requests, requests + requests_head, (requests_used - requests_head) * sizeof *requests);
        requests_used -= requests_head;
        requests_head = 0;
    }
    if (requests_used == requests_size) {
        size_t size = requests_size ? requests_size * 2 : 64;
        struct request* grown = realloc(requests, size * sizeof *requests);
        if (!grown) {
            pthread_mutex_unlock(&lock);
            free(copy);
            return;
        }
        requests = grown, requests_size = size;
    }
    requests[requests_used++] = (struct request) { peer_of(slot), copy };
    ++slots[slot].queued;
    ++slots[slot].owed;
    pthread_cond_broadcast(&arrived);
    pthread_mutex_unlock(&lock);
}
int pc_rpc_transport_take(pc_rpc_peer* peer, char** line)
{
    int got = 0;
    pthread_mutex_lock(&lock);
    if (requests_head < requests_used) {
        struct request r = requests[requests_head++];
        struct slot* s = &slots[pc_rpc_peer_slot(r.peer)];
        if (peer_of(pc_rpc_peer_slot(r.peer)) == r.peer && s->queued > 0
            && --s->queued == QUEUED_LINES_MAX - 1)
            got = 2; /* (the RPC thread reads that connection again) */
        *peer = r.peer, *line = r.line;
        if (requests_head == requests_used)
            requests_head = requests_used = 0;
        got |= 1;
    }
    pthread_mutex_unlock(&lock);
    if (got & 2)
        wake();
    return got & 1;
}
/* Queued by the RPC thread itself (auth, a refused line): no game involved. */
static void reply_here(int slot, const char* text)
{
    pthread_mutex_lock(&lock);
    if (bytes_append(&slots[slot].pending, text, strlen(text)))
        slots[slot].unsent += strlen(text);
    pthread_mutex_unlock(&lock);
}
void pc_rpc_transport_reply(pc_rpc_peer peer, const char* text, size_t length)
{
    int slot = pc_rpc_peer_slot(peer), queued = 0;
    pthread_mutex_lock(&lock);
    struct slot* s = &slots[slot];
    if (s->fd >= 0 && peer_of(slot) == peer && bytes_append(&s->pending, text, length)) {
        s->unsent += length;
        queued = 1;
    }
    pthread_mutex_unlock(&lock);
    if (queued)
        wake();
}
void pc_rpc_transport_done(pc_rpc_peer peer)
{
    int slot = pc_rpc_peer_slot(peer);
    pthread_mutex_lock(&lock);
    if (peer_of(slot) == peer && slots[slot].owed > 0)
        --slots[slot].owed;
    pthread_mutex_unlock(&lock);
}
void pc_rpc_transport_host(pc_rpc_host_answer answer)
{
    pthread_mutex_lock(&host_lock);
    host_answer = answer;
    pthread_mutex_unlock(&host_lock);
}
int pc_rpc_transport_on_thread(void) { return running && pthread_equal(pthread_self(), thread); }
/* The line answered on this thread (a method that needs no game state), when its connection owes nothing to the game. */
static int answer_here(int slot, const char* line)
{
    int answered = 0;
    pthread_mutex_lock(&host_lock);
    if (host_answer) {
        pthread_mutex_lock(&lock);
        int turn = !slots[slot].owed;
        pthread_mutex_unlock(&lock);
        answered = turn && host_answer(peer_of(slot), line);
    }
    pthread_mutex_unlock(&host_lock);
    return answered;
}
int pc_rpc_transport_open(pc_rpc_peer peer)
{
    int slot = pc_rpc_peer_slot(peer);
    pthread_mutex_lock(&lock);
    int open = slots[slot].fd >= 0 && peer_of(slot) == peer;
    pthread_mutex_unlock(&lock);
    return open;
}
static int requests_waiting(void) { return requests_head < requests_used; }
int pc_rpc_transport_wait(int ms)
{
    if (ms <= 0)
        return 0;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L)
        until.tv_sec++, until.tv_nsec -= 1000000000L;
    pthread_mutex_lock(&lock);
    while (!requests_waiting())
        if (pthread_cond_timedwait(&arrived, &lock, &until))
            break;
    int waiting = requests_waiting();
    pthread_mutex_unlock(&lock);
    return waiting;
}
void pc_rpc_transport_flush(int ms)
{
    if (!running)
        return;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L)
        until.tv_sec++, until.tv_nsec -= 1000000000L;
    pthread_mutex_lock(&lock);
    for (;;) {
        int unsent = 0;
        for (int i = 0; i < PC_RPC_PEERS; i++)
            unsent |= slots[i].fd >= 0 && slots[i].unsent;
        if (!unsent)
            break;
        wake();
        if (pthread_cond_timedwait(&written, &lock, &until))
            break;
    }
    pthread_mutex_unlock(&lock);
}
static void flush_at_exit(void) { pc_rpc_transport_flush(1000); }

/* ---- the connections (the RPC thread) ---- */
static void close_slot(int i)
{
    struct slot* s = &slots[i];
    pthread_mutex_lock(&lock);
    int fd = s->fd;
    s->fd = -1;
    bytes_free(&s->pending);
    s->unsent = 0;
    s->queued = 0; /* (its lines still queued are answered into nothing) */
    s->owed = 0;
    pthread_cond_broadcast(&written);
    pthread_mutex_unlock(&lock);
    if (fd >= 0)
        sock_close(fd);
    bytes_free(&s->out);
    s->sent = s->used = 0;
}

/* Equal strings, in a time that doesn't depend on where they differ. */
static int same_secret(const char* a, const char* b)
{
    size_t la = strlen(a), lb = strlen(b);
    unsigned char diff = (unsigned char)(la != lb);
    for (size_t i = 0; i < la; i++)
        diff |= (unsigned char)(a[i] ^ b[i % (lb ? lb : 1)]);
    return !diff;
}

/* A TCP connection's first request: auth {token}. 1 when it may go on. */
static int authenticate(int slot, const char* request)
{
    /* One extra byte ensures an overlong token cannot match by truncation. */
    char method[16] = "", token[sizeof tcp_token + 1] = "", id[64] = "null", line[256];
    const char* idv = member(request, "id");
    const char* e = idv ? value_end(idv) : NULL;
    if (e && (size_t)(e - idv) < sizeof id) {
        memcpy(id, idv, (size_t)(e - idv));
        id[e - idv] = 0;
    }
    const char* params = member(request, "params");
    string_value(member(request, "method"), method, sizeof method);
    const char* supplied = params ? member(params, "token") : NULL;
    string_value(supplied, token, sizeof token);
    if (!supplied || !value_end(supplied) || strcmp(method, "auth") || !same_secret(token, tcp_token)) {
        snprintf(line, sizeof line, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":-32001,\"message\":\"authentication "
            "required: send auth {token} first (ROOD_RPC=tcp:PORT:TOKEN)\"}}\n", id);
        reply_here(slot, line);
        return 0;
    }
    snprintf(line, sizeof line, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"ok\":true}}\n", id);
    reply_here(slot, line);
    return 1;
}

/* Writes what the connection takes now. 0 when it closed. */
static int write_slot(int i)
{
    struct slot* s = &slots[i];
    pthread_mutex_lock(&lock);
    if (s->pending.used) {
        if (s->sent == s->out.used)
            s->sent = s->out.used = 0;
        if (!bytes_append(&s->out, s->pending.data, s->pending.used)) {
            pthread_mutex_unlock(&lock);
            return 0;
        }
        s->pending.used = 0;
    }
    pthread_mutex_unlock(&lock);
    size_t before = s->sent;
    while (s->sent < s->out.used) {
        long n = sock_send(s->fd, s->out.data + s->sent, s->out.used - s->sent);
        if (n < 0 && sock_retry())
            continue;
        if (n < 0 && sock_would_block())
            break;
        if (n <= 0)
            return 0;
        s->sent += (size_t)n;
    }
    pthread_mutex_lock(&lock);
    s->unsent -= s->sent - before;
    pthread_cond_broadcast(&written);
    pthread_mutex_unlock(&lock);
    if (s->sent == s->out.used)
        s->sent = s->out.used = 0;
    return 1;
}

/* Reads what the connection has sent and queues its complete lines. 0 when it closed (or was closed). */
static int read_slot(int i)
{
    struct slot* s = &slots[i];
    long n = sock_recv(s->fd, s->in + s->used, LINE_MAX_BYTES - 1 - s->used);
    if (n == 0 || (n < 0 && !sock_retry() && !sock_would_block()))
        return 0;
    if (n > 0) {
        s->used += (size_t)n;
        io_stall();
    }
    size_t start = 0;
    char* newline;
    while ((newline = memchr(s->in + start, '\n', s->used - start))) {
        char* line = s->in + start;
        size_t length = (size_t)(newline - line);
        *newline = 0;
        start += length + 1;
        if (!*skip(line))
            continue;
        /* A TCP port can be reached by any local program, a web page's request included: a line that is not a JSON object (an HTTP
         * request line) closes the connection. */
        if (listener_tcp && *skip(line) != '{')
            return 0;
        if (!s->authed) {
            if (!authenticate(i, line)) {
                write_slot(i); /* (the refusal, as far as the socket takes it now) */
                return 0;
            }
            s->authed = 1;
            continue;
        }
        if (!answer_here(i, line))
            queue_request(i, line, length);
    }
    memmove(s->in, s->in + start, s->used - start);
    s->used -= start;
    if (s->used == LINE_MAX_BYTES - 1) {
        if (!s->authed)
            return 0; /* not yet authenticated: no reason to keep a slot for it */
        reply_here(i, "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"request line too long\"}}\n");
        s->used = 0;
    }
    return 1;
}

static void accept_all(void)
{
    int fd;
    while ((fd = sock_accept(listener)) >= 0) {
        int i = 0;
        pthread_mutex_lock(&lock);
        while (i < PC_RPC_PEERS && slots[i].fd >= 0)
            ++i;
        if (i < PC_RPC_PEERS) {
            slots[i].fd = fd;
            slots[i].serial = ++serials;
            slots[i].queued = 0;
            slots[i].owed = 0;
            slots[i].unsent = 0;
        }
        pthread_mutex_unlock(&lock);
        if (i == PC_RPC_PEERS) {
            sock_close(fd);
            continue;
        }
        slots[i].authed = !listener_tcp;
        slots[i].used = 0;
        slots[i].sent = slots[i].out.used = 0;
    }
}

static void* serve(void* unused)
{
    (void)unused;
    pc_thread_name("rood-rpc");
    for (;;) {
        /* What to wait for: the wake, new connections, each connection's bytes (unless it has too many requests or replies
         * outstanding: they wait in its socket, as a client that sends without reading waits) and its room to write. */
        int reading[PC_RPC_PEERS], writing[PC_RPC_PEERS], fds[PC_RPC_PEERS];
        pthread_mutex_lock(&lock);
        for (int i = 0; i < PC_RPC_PEERS; i++) {
            fds[i] = slots[i].fd;
            reading[i] = fds[i] >= 0 && slots[i].queued < QUEUED_LINES_MAX && slots[i].unsent < UNSENT_MAX;
            writing[i] = fds[i] >= 0 && slots[i].unsent;
        }
        pthread_mutex_unlock(&lock);
#ifdef _WIN32
        fd_set readable, writable;
        FD_ZERO(&readable);
        FD_ZERO(&writable);
        FD_SET((SOCKET)wake_socket, &readable);
        FD_SET((SOCKET)listener, &readable);
        for (int i = 0; i < PC_RPC_PEERS; i++) {
            if (reading[i])
                FD_SET((SOCKET)fds[i], &readable);
            if (writing[i])
                FD_SET((SOCKET)fds[i], &writable);
        }
        if (select(0, &readable, &writable, NULL, NULL) < 0)
            Sleep(1);
        for (int i = 0; i < PC_RPC_PEERS; i++) {
            reading[i] = reading[i] && FD_ISSET((SOCKET)fds[i], &readable);
            writing[i] = writing[i] && FD_ISSET((SOCKET)fds[i], &writable);
        }
        int accepting = FD_ISSET((SOCKET)listener, &readable);
#else
        struct pollfd polls[PC_RPC_PEERS + 2];
        int where[PC_RPC_PEERS], count = 0;
        polls[count++] = (struct pollfd) { .fd = wake_pipe[0], .events = POLLIN };
        polls[count++] = (struct pollfd) { .fd = listener, .events = POLLIN };
        for (int i = 0; i < PC_RPC_PEERS; i++) {
            where[i] = -1;
            if (reading[i] || writing[i]) {
                where[i] = count;
                polls[count++] = (struct pollfd) { .fd = fds[i], .events = (short)((reading[i] ? POLLIN : 0) | (writing[i] ? POLLOUT : 0)) };
            }
        }
        if (poll(polls, (nfds_t)count, -1) < 0 && errno != EINTR) {
            struct timespec pause = { 0, 1000000L };
            nanosleep(&pause, NULL);
        }
        for (int i = 0; i < PC_RPC_PEERS; i++) {
            short got = where[i] >= 0 ? polls[where[i]].revents : 0;
            reading[i] = reading[i] && (got & (POLLIN | POLLHUP | POLLERR));
            writing[i] = writing[i] && (got & (POLLOUT | POLLHUP | POLLERR));
        }
        int accepting = polls[1].revents & POLLIN;
#endif
        drain_wake();
        if (accepting)
            accept_all();
        for (int i = 0; i < PC_RPC_PEERS; i++) {
            if (fds[i] < 0 || slots[i].fd != fds[i])
                continue;
            if (reading[i] && !read_slot(i)) {
                close_slot(i);
                continue;
            }
            /* Replies queued since (the wake), or room to write the rest. */
            if (!write_slot(i))
                close_slot(i);
        }
    }
    return NULL;
}

/* ---- the listener ---- */

/* Publish a fresh 256-bit secret without ever exposing a world-readable file.
 * Failure is fatal to the listener, never a fallback to unauthenticated TCP. */
static int generate_tcp_token(void)
{
    unsigned char bytes[32];
#ifdef _WIN32
    HMODULE crypto = LoadLibraryA("bcrypt.dll");
    typedef LONG (WINAPI *random_fn)(void*, unsigned char*, ULONG, ULONG);
    random_fn random_bytes = crypto ? (random_fn)GetProcAddress(crypto, "BCryptGenRandom") : NULL;
    int random_ok = random_bytes && random_bytes(NULL, bytes, sizeof bytes, 2) == 0;
    if (crypto)
        FreeLibrary(crypto);
    if (!random_ok)
        return 0;
#else
    int random_fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (random_fd < 0)
        return 0;
    size_t used = 0;
    while (used < sizeof bytes) {
        ssize_t n = read(random_fd, bytes + used, sizeof bytes - used);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            close(random_fd);
            return 0;
        }
        used += (size_t)n;
    }
    close(random_fd);
#endif
    for (size_t i = 0; i < sizeof bytes; i++)
        snprintf(tcp_token + i * 2, 3, "%02x", bytes[i]);
    const char* path = getenv("ROOD_RPC_TOKEN_FILE");
    if (!path || !*path)
        path = pc_out_path("rpc.token");
    char line[65];
    memcpy(line, tcp_token, 64);
    line[64] = '\n';
#ifdef _WIN32
    /* CRT mode bits do not enforce privacy on Windows: use an owner-only DACL.
     * As on POSIX, the token goes to a new temporary file (CREATE_NEW refuses
     * existing files and reparse points) that then replaces the old token:
     * writing `path` itself with CREATE_NEW failed on every start after the
     * first, so the listener stayed off until the file was deleted by hand.
     * The moved file keeps its owner-only DACL. */
    char temporary[1024];
    int length = snprintf(temporary, sizeof temporary, "%s.%lu.tmp", path, (unsigned long)GetCurrentProcessId());
    if (length < 0 || (size_t)length >= sizeof temporary)
        return 0;
    HMODULE security = LoadLibraryA("advapi32.dll");
    typedef BOOL (WINAPI *descriptor_fn)(LPCSTR, DWORD, PSECURITY_DESCRIPTOR*, PULONG);
    descriptor_fn descriptor = security ? (descriptor_fn)GetProcAddress(security,
        "ConvertStringSecurityDescriptorToSecurityDescriptorA") : NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    int ok = 0;
    if (descriptor && descriptor("D:P(A;;GA;;;OW)", SDDL_REVISION_1, &sd, NULL)) {
        SECURITY_ATTRIBUTES attributes = { sizeof attributes, sd, FALSE };
        HANDLE file = CreateFileA(temporary, GENERIC_WRITE, 0, &attributes, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            ok = WriteFile(file, line, 65, &written, NULL) && written == 65;
            if (!CloseHandle(file))
                ok = 0;
            if (ok && pc_replace_file(temporary, path))
                ok = 0;
            if (!ok)
                DeleteFileA(temporary);
        }
        LocalFree(sd);
    }
    if (security)
        FreeLibrary(security);
#else
    char temporary[1024];
    int length = snprintf(temporary, sizeof temporary, "%s.XXXXXX", path);
    if (length < 0 || (size_t)length >= sizeof temporary)
        return 0;
    int file = mkstemp(temporary);
    if (file < 0)
        return 0;
    int ok = !fchmod(file, 0600);
    size_t written = 0;
    while (ok && written < 65) {
        ssize_t n = write(file, line + written, 65 - written);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            ok = 0;
        else
            written += (size_t)n;
    }
    if (close(file))
        ok = 0;
    if (ok && rename(temporary, path))
        ok = 0;
    if (!ok)
        unlink(temporary);
#endif
    if (ok) {
        fprintf(stderr, "[rpc] generated TCP token in %s\n", path);
        const char* print = getenv("ROOD_RPC_PRINT_TOKEN");
        if (print && !strcmp(print, "1")) {
            printf("[rpc] TCP token: %s\n", tcp_token);
            fflush(stdout);
        }
    }
    return ok;
}

/* ROOD_RPC=tcp:PORT[:TOKEN]: a TCP listener on the loopback interface only,
 * for Windows (whose Python has no AF_UNIX) or any client that prefers TCP. */
static void open_tcp_listener(const char* spec)
{
    char* end;
    unsigned long port = strtoul(spec + 4, &end, 10);
    if (*end == ':') {
        size_t length = strlen(end + 1);
        if (!length || length >= sizeof tcp_token) {
            fprintf(stderr, "[rpc] ROOD_RPC=tcp:PORT:TOKEN: the token takes 1-%d characters\n",
                (int)sizeof tcp_token - 1);
            return;
        }
        memcpy(tcp_token, end + 1, length + 1);
        end += length + 1;
    }
    if (*end || !port || port > 65535) {
        fprintf(stderr, "[rpc] ROOD_RPC=tcp:PORT: expected tcp:PORT or tcp:PORT:TOKEN\n");
        return;
    }
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    listener = s == INVALID_SOCKET ? -1 : (int)s;
#else
    listener = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    int reuse = 1;
    if (listener >= 0)
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
#endif
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (listener < 0 || bind(listener, (struct sockaddr*)&address, sizeof address)) {
        fprintf(stderr, "[rpc] cannot listen on 127.0.0.1:%lu\n", port);
        if (listener >= 0)
            sock_close(listener);
        listener = -1;
        return;
    }
    if ((!tcp_token[0] && !generate_tcp_token()) || listen(listener, PC_RPC_PEERS)) {
        fprintf(stderr, "[rpc] cannot securely start TCP listener; listener disabled\n");
        sock_close(listener);
        listener = -1;
        return;
    }
    sock_nonblocking(listener);
    listener_tcp = 1;
    fprintf(stderr, "[rpc] listening on tcp:127.0.0.1:%lu (token required)\n", port);
}

static void open_unix_listener(const char* path)
{
#ifdef _WIN32
    fprintf(stderr, "[rpc] ROOD_RPC=%s: Windows takes tcp:PORT (no Unix sockets)\n", path);
#else
    struct sockaddr_un address;
    if (strlen(path) >= sizeof address.sun_path) {
        fprintf(stderr, "[rpc] socket path too long: %s\n", path);
        return;
    }
    memset(&address, 0, sizeof address);
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, path);
    struct stat existing;
    if (!lstat(path, &existing)) {
        if (!S_ISSOCK(existing.st_mode)) {
            fprintf(stderr, "[rpc] %s exists and is not a socket; not replacing it\n", path);
            return;
        }
        unlink(path);
    }
    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    mode_t old = umask(077);
    int bound = listener >= 0 && !bind(listener, (struct sockaddr*)&address, sizeof address);
    umask(old);
    if (!bound || listen(listener, PC_RPC_PEERS)) {
        fprintf(stderr, "[rpc] cannot listen on %s: %s\n", path, strerror(errno));
        if (listener >= 0)
            close(listener);
        listener = -1;
        return;
    }
    fprintf(stderr, "[rpc] listening on %s\n", path);
#endif
}

static int open_wake(void)
{
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in address;
    int size = sizeof address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s == INVALID_SOCKET || bind(s, (struct sockaddr*)&address, sizeof address)
        || getsockname(s, (struct sockaddr*)&address, &size) || connect(s, (struct sockaddr*)&address, sizeof address)) {
        if (s != INVALID_SOCKET)
            closesocket(s);
        return 0;
    }
    wake_socket = (int)s;
    sock_nonblocking(wake_socket);
    return 1;
#else
    return !pipe2(wake_pipe, O_NONBLOCK | O_CLOEXEC);
#endif
}

int pc_rpc_transport_start(void)
{
    if (started)
        return listener >= 0;
    started = 1;
    for (int i = 0; i < PC_RPC_PEERS; i++)
        slots[i].fd = -1;
    const char* spec = getenv("ROOD_RPC");
    if (!spec || !*spec)
        return 0;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) {
        fprintf(stderr, "[rpc] Winsock unavailable\n");
        return 0;
    }
#endif
    if (!strncmp(spec, "tcp:", 4))
        open_tcp_listener(spec);
    else
        open_unix_listener(spec);
    if (listener < 0)
        return 0;
    if (!open_wake() || pthread_create(&thread, NULL, serve, NULL)) {
        fprintf(stderr, "[rpc] cannot start the RPC thread; RPC off\n");
        sock_close(listener);
        listener = -1;
        return 0;
    }
    running = 1;
    atexit(flush_at_exit);
    return 1;
}
