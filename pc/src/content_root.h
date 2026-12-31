/* The per-user content root: content generated from the player's disc, never committed, shared by every build and
 * worktree of one user. Under the root, `<disc id>/<format>/` is one content tree with its own manifest.json; every
 * path below is relative to that tree. Writers hold a TreeLock; documents and the manifest are written atomically.
 * pc/docs/ContentCatalogs.md describes the folders. */
#ifndef ROOD_CONTENT_ROOT_H
#define ROOD_CONTENT_ROOT_H

#include "light_prefabs.h"

#include <filesystem>
#include <map>
#include <string>

namespace content {

/* $ROOD_CONTENT; else $XDG_DATA_HOME/rood-boi/content (default ~/.local/share) on Linux,
 * %LOCALAPPDATA%\rood-boi\content on Windows, ~/Library/Application Support/rood-boi/content on macOS. */
std::filesystem::path root();
/* The user's folder for this game, the parent of the default root() above (no variable moves it); not made by asking. */
std::filesystem::path user_dir();
/* The executable's disc name plus the first 12 hex digits of its sha256 ("SLUS_010.40-1a2b3c4d5e6f"); "SLUS_010.40-no-disc"
 * when the executable cannot be read. */
std::string disc_id();
/* Bumps whenever a codec or schema change makes old trees unreadable. */
constexpr char kFormat[] = "v1";
/* root() / disc_id() / kFormat. */
std::filesystem::path tree();

/* A path as UTF-8 text, for messages and logs (C++17 and C++20 alike). */
inline std::string utf8(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

/* Tests only: the disc id without reading the disc ("" goes back to the disc). */
void set_test_disc_id(const std::string& id);

/* An environment variable as a path ("" unset): the wide environment on Windows, so a profile such as
 * C:\Users\J\u00fcrgen survives. */
std::filesystem::path env_path(const char* name);

/* Puts `temp` in place of `path` in one step (rename; MoveFileExW on Windows, retried briefly while a scanner holds
 * the fresh file). False with why; `path` is then untouched. */
bool replace_file(const std::filesystem::path& temp, const std::filesystem::path& path, std::string* error);

/* An exclusive lock on `<tree>/.lock` (flock; LockFileEx on Windows), waiting up to 30 s; released by the destructor.
 * One per process at a time: the lock is per open file, so a second TreeLock in the same process waits on the first.
 * When it is not held, error() says why: the folder or the lock file could not be made (a read-only root), or another
 * game held it for 30 s. A file system without locks (flock's ENOLCK) counts as held. */
class TreeLock {
public:
    explicit TreeLock(const std::filesystem::path& tree);
    ~TreeLock();
    TreeLock(const TreeLock&) = delete;
    TreeLock& operator=(const TreeLock&) = delete;
    bool held() const { return held_; }
    const std::string& error() const { return error_; }

private:
    bool held_ = false;
    std::string error_;
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};

struct ManifestEntry {
    std::string path;   /* relative to the tree ("events/evt-0041.json") */
    std::string source; /* a disc path ("EVENT/0041.EVT") */
    std::string source_sha256;
    std::string codec;
    int schema_version = 1;
};

/* tree()/manifest.json: {"schema": "rood.content-manifest", "schema_version": 1, "disc", "format", "entries": {<path>:
 * {source, source_sha256, codec, schema_version}}}. Save it while holding the TreeLock. */
class Manifest {
public:
    /* Missing, unreadable, or written for another disc or format: empty. */
    static Manifest load();
    const ManifestEntry* find(const std::string& path) const;
    /* An entry with that path has the same source, sha256, codec and schema_version, and its file exists. */
    bool current(const ManifestEntry& want) const;
    void put(const ManifestEntry& entry);
    void drop_prefix(const std::string& prefix);
    bool save(std::string* error) const;

private:
    std::map<std::string, ManifestEntry> entries_;
};

/* Writes `doc` at tree()/path, creating folders, atomically (a temp file, then a rename). Hold the TreeLock. */
bool write_document(const std::string& path, const prefab::Json& doc, std::string* error);

} // namespace content

#endif
