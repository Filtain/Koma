#pragma once
#include "koma_library.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct sqlite3;

namespace koma::catalog {

constexpr int schemaVersion = 1;  // Version zero is the original unnumbered catalog.

struct Change {
    std::string photo, variant, json;
    std::string request;  // Unique per request, also used for replay after an interrupted commit.
};

struct Revision {
    int64_t number = 0;
    std::string photo, variant, json, request;
    int64_t created = 0;
};

enum class Save { committed, pending, rejected };

// One owner serializes calls, including native extensions using connection().
// Each catalog has an independent recovery log with the same lifetime as its DB.
class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store();
    bool open(const std::string& path);
    void close();
    sqlite3* connection() const { return db_; }
    const std::string& error() const { return error_; }
    const std::string& migrationBackup() const { return backup_; }
    int recovered() const { return recovered_; }
    static std::string newId();
    static bool schemaReadable(sqlite3* db);

    // Library commands are transactional, including re-import and batch changes.
    bool importPhotos(const std::vector<Photo>& rows, const std::string& batch, Ids& ids,
                      const std::vector<ImportAlbum>& albums={}, size_t* created=nullptr);
    bool query(const Filter& filter, Library& result);
    std::optional<Photo> photo(const std::string& id);
    std::string idForPath(const std::string& path);
    bool relink(const Photo& original, const Photo& replacement);
    bool updateMeta(const Ids& ids, const Metadata& update);
    std::string createAlbum(const std::string& name);
    bool deleteAlbum(const std::string& id);
    bool membership(const Ids& ids, const std::string& album, bool add);
    bool removePhotos(const Ids& ids);
    std::vector<Variant> variants(const std::string& photo);

    // Continuous edits are journalled before updating the photo and its active
    // copy together. Replaying a committed request is a no-op.
    Save submit(Change change);
    bool retry();
    bool pending() const { return !outbox_.empty() || !unstaged_.empty() || unreadable_; }
    bool durable() const { return unstaged_.empty() && !unreadable_; }
    std::string pendingJson(const std::string& photo, const std::string& variant = {}) const;
    std::string activeCopy(const std::string& photo) const;
    std::vector<Revision> history(const std::string& photo, int limit = 51) const;
    int64_t revision(const std::string& photo) const;

    // Explicit commands are synchronous and fail as a unit. They never queue
    // an operation in the background after reporting failure to the caller.
    bool batch(const std::vector<Change>& changes);
    bool createCopy(const Change& copy, const std::string& name,
                    const std::string& primaryName, const std::string& primaryJson);
    bool renameCopy(const std::string& photo, const std::string& variant, const std::string& name);
    bool deleteCopy(const std::string& photo, const std::string& variant);
    bool backupTo(const std::string& newPath);
    std::string id() const;
    bool backupDaily(const std::string& directory, const std::string& day);
    // Opens SQLite only on a private copy. The source and its WAL stay untouched.
    static void restoreCopy(const std::string& source, const std::string& newPath,
                            const std::function<void(const std::string&)>& checkEdit = {});
    static void checkPending(const std::string& source, const std::string& privateDirectory, sqlite3* copy);

private:
    struct Staged { Change change; std::string parent; };
    std::intptr_t owner_ = -1;
    sqlite3* db_ = nullptr;
    sqlite3* log_ = nullptr;
    std::string logPath_, backup_, error_;
    std::vector<Staged> outbox_;
    std::vector<Change> unstaged_;
    int recovered_ = 0;
    bool unreadable_ = false;
    void connectLog();
    void readLog();
    void stage();
    bool drain();
    void apply(const Change& change, const std::string* parent);
    bool copyAction(const std::string& photo, const std::string& variant, const std::string* name);
};

} // namespace koma::catalog
