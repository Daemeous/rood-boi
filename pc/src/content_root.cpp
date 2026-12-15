#include "content_root.h"
#include "lua/sha256.h"

extern "C" {
#include "asset_catalog.h"
}

#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using prefab::Json;

namespace content {
namespace {

/* The only executable the port boots. */
constexpr char kExecutable[] = "SLUS_010.40";

std::string& test_disc_id()
{
    static std::string id;
    return id;
}

bool write_atomic(const fs::path& path, const std::string& text, std::string* error)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) {
        if (error)
            *error = utf8(path.parent_path()) + ": " + ec.message();
        return false;
    }
    fs::path temporary = path;
    temporary += "." + std::to_string(getpid()) + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << text << '\n';
        file.close();
        if (file && replace_file(temporary, path, error))
            return true;
    }
    fs::remove(temporary, ec);
    if (error && error->empty())
        *error = utf8(path) + ": cannot write";
    return false;
}

std::string system_error(int code)
{
    return std::error_code(code, std::system_category()).message() + " (" + std::to_string(code) + ")";
}

std::string member_string(const Json& object, const char* key)
{
    const Json* value = object.get(key);
    return value && value->type == Json::String ? value->string : std::string();
}

} // namespace

fs::path env_path(const char* name)
{
#ifdef _WIN32
    const std::wstring wide(name, name + strlen(name));
    const wchar_t* value = _wgetenv(wide.c_str());
    return value && *value ? fs::path(value) : fs::path();
#else
    const char* value = getenv(name);
    return value && *value ? fs::path(value) : fs::path();
#endif
}

bool replace_file(const fs::path& temp, const fs::path& path, std::string* error)
{
#ifdef _WIN32
    for (int attempt = 0;; attempt++) {
        if (MoveFileExW(temp.wstring().c_str(), path.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        const DWORD code = GetLastError();
        const bool busy = code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION;
        if (!busy || attempt == 10) {
            if (error)
                *error = utf8(path) + ": " + system_error(static_cast<int>(code));
            return false;
        }
        Sleep(20);
    }
#else
    if (!rename(temp.c_str(), path.c_str()))
        return true;
    if (error)
        *error = utf8(path) + ": " + system_error(errno);
    return false;
#endif
}

fs::path root()
{
    if (fs::path override_root = env_path("ROOD_CONTENT"); !override_root.empty())
        return override_root;
#if defined(_WIN32)
    if (fs::path local = env_path("LOCALAPPDATA"); !local.empty())
        return local / "rood-boi" / "content";
#elif defined(__APPLE__)
    if (fs::path home = env_path("HOME"); !home.empty())
        return home / "Library" / "Application Support" / "rood-boi" / "content";
#else
    if (fs::path data = env_path("XDG_DATA_HOME"); !data.empty())
        return data / "rood-boi" / "content";
    if (fs::path home = env_path("HOME"); !home.empty())
        return home / ".local" / "share" / "rood-boi" / "content";
#endif
    /* No home folder at all: beside the working directory, never a shared system path. */
    return fs::path("rood-boi") / "content";
}

std::string disc_id()
{
    if (!test_disc_id().empty())
        return test_disc_id();
    /* Only a found disc is remembered: without one, a later call may find it (the image set up after startup). */
    static std::mutex lock;
    static std::string id;
    std::lock_guard<std::mutex> hold(lock);
    if (id.empty()) {
        unsigned size = 0;
        std::unique_ptr<unsigned char, decltype(&free)> exe(pc_asset_load(kExecutable, &size), free);
        if (!exe)
            return std::string(kExecutable) + "-no-disc";
        id = std::string(kExecutable) + "-" + rl::sha256_hex(exe.get(), size).substr(0, 12);
    }
    return id;
}

void set_test_disc_id(const std::string& id)
{
    test_disc_id() = id;
}

fs::path tree()
{
    return root() / disc_id() / kFormat;
}

TreeLock::TreeLock(const fs::path& tree)
{
    std::error_code ec;
    fs::create_directories(tree, ec);
    if (ec) {
        error_ = "cannot create " + utf8(tree) + ": " + ec.message();
        return;
    }
    const fs::path path = tree / ".lock";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
#ifdef _WIN32
    HANDLE handle = CreateFileW(path.wstring().c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error_ = "cannot open " + utf8(path) + ": " + system_error(static_cast<int>(GetLastError()));
        return;
    }
    handle_ = handle;
    for (;;) {
        OVERLAPPED at = {};
        if (LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at)) {
            held_ = true;
            return;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            error_ = utf8(path) + " stays locked by another game (30 s)";
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
#else
    fd_ = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (fd_ < 0) {
        error_ = "cannot open " + utf8(path) + ": " + system_error(errno);
        return;
    }
    for (;;) {
        if (!flock(fd_, LOCK_EX | LOCK_NB)) {
            held_ = true;
            return;
        }
        if (errno == ENOLCK) { /* a file system without locks (some network shares): go on unlocked */
            held_ = true;
            return;
        }
        if (errno != EWOULDBLOCK && errno != EINTR) {
            error_ = "cannot lock " + utf8(path) + ": " + system_error(errno);
            return;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            error_ = utf8(path) + " stays locked by another game (30 s)";
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
#endif
}

TreeLock::~TreeLock()
{
#ifdef _WIN32
    if (handle_) {
        if (held_) {
            OVERLAPPED at = {};
            UnlockFileEx(static_cast<HANDLE>(handle_), 0, 1, 0, &at);
        }
        CloseHandle(static_cast<HANDLE>(handle_));
    }
#else
    if (fd_ >= 0)
        close(fd_); /* releases the flock */
#endif
}

Manifest Manifest::load()
{
    Manifest manifest;
    std::ifstream file(tree() / "manifest.json", std::ios::binary);
    if (!file)
        return manifest;
    std::stringstream text;
    text << file.rdbuf();
    Json root;
    if (!prefab::json_parse(text.str().c_str(), root, nullptr, true) || root.type != Json::Object)
        return manifest;
    if (member_string(root, "schema") != "rood.content-manifest" || member_string(root, "disc") != disc_id() ||
        member_string(root, "format") != kFormat)
        return manifest;
    const Json* entries = root.get("entries");
    if (!entries || entries->type != Json::Object)
        return manifest;
    for (const auto& [path, value] : entries->members) {
        if (value.type != Json::Object)
            continue;
        ManifestEntry entry;
        entry.path = path;
        entry.source = member_string(value, "source");
        entry.source_sha256 = member_string(value, "source_sha256");
        entry.codec = member_string(value, "codec");
        const Json* version = value.get("schema_version");
        entry.schema_version = version && version->type == Json::Number ? static_cast<int>(version->number) : 0;
        manifest.entries_[path] = entry;
    }
    return manifest;
}

const ManifestEntry* Manifest::find(const std::string& path) const
{
    const auto it = entries_.find(path);
    return it == entries_.end() ? nullptr : &it->second;
}

bool Manifest::current(const ManifestEntry& want) const
{
    const ManifestEntry* have = find(want.path);
    if (!have || have->source != want.source || have->source_sha256 != want.source_sha256 ||
        have->codec != want.codec || have->schema_version != want.schema_version)
        return false;
    std::error_code ec;
    return fs::is_regular_file(tree() / want.path, ec);
}

void Manifest::put(const ManifestEntry& entry)
{
    entries_[entry.path] = entry;
}

void Manifest::drop_prefix(const std::string& prefix)
{
    for (auto it = entries_.begin(); it != entries_.end();)
        it = it->first.compare(0, prefix.size(), prefix) ? std::next(it) : entries_.erase(it);
}

bool Manifest::save(std::string* error) const
{
    Json entries = Json::object();
    for (const auto& [path, entry] : entries_) {
        Json value = Json::object();
        value.set("source", Json::str(entry.source));
        value.set("source_sha256", Json::str(entry.source_sha256));
        value.set("codec", Json::str(entry.codec));
        value.set("schema_version", Json::num(entry.schema_version));
        entries.set(path.c_str(), value);
    }
    Json root = Json::object();
    root.set("schema", Json::str("rood.content-manifest"));
    root.set("schema_version", Json::num(1));
    root.set("disc", Json::str(disc_id()));
    root.set("format", Json::str(kFormat));
    root.set("entries", entries);
    return write_atomic(tree() / "manifest.json", prefab::json_write(root), error);
}

bool write_document(const std::string& path, const Json& doc, std::string* error)
{
    return write_atomic(tree() / path, prefab::json_write(doc), error);
}

} // namespace content
