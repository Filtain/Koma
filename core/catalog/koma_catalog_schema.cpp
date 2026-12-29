#include "koma_catalog_store.hpp"
#include "koma_schema.hpp"
#include "koma_snapshot.hpp"
#include "sqlite.hpp"
#include <filesystem>
#include "koma_catalog_files.hpp"

namespace koma::catalog {
using namespace sql;
namespace fs = std::filesystem;
namespace {
struct LocalDB {
    sqlite3* db = nullptr;
    ~LocalDB() { sqlite3_close_v2(db); }
};

void verify(sqlite3* db) {
    require(Query(db,"PRAGMA quick_check").string() == "ok" &&
            !Query(db,"PRAGMA foreign_key_check").next(), "Catalog integrity check failed");
}

std::string identity(sqlite3* db) {
    auto id = Query(db, "SELECT value FROM koma_meta WHERE key='catalog_id'").string();
    require(id.size() == 32 && id.find_first_not_of("0123456789abcdef") == std::string::npos,
            "Invalid catalog identity");
    return id;
}

// Compile queries against the columns used by both hosts. Opening the database
// must fail here rather than allowing a later query to look like an empty list.
void validate(sqlite3* db, int64_t version) {
    require(version >= 0 && version <= schemaVersion, "Unsupported catalog version");
    Query(db, "SELECT id,path,folder,filename,ext,is_raw,width,height,captured_at,camera,"
              "imported_at,import_batch,rating,color_tag,favorite,edited,edit_json FROM photos LIMIT 0");
    Query(db, "SELECT id,name,created_at FROM albums LIMIT 0");
    Query(db, "SELECT album_id,photo_id,added_at FROM album_photos LIMIT 0");
    if (version || Query(db,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='variants'").scalar())
        Query(db, "SELECT id,photo_id,name,edit_json,created_at,updated_at FROM variants LIMIT 0");
    if (version >= 1) {
        Query(db, "SELECT lens,focal_mm,aperture,iso,shutter FROM photos LIMIT 0");
        Query(db, "SELECT photo_id,revision,request,variant_id,edit_json,created_at FROM edit_history LIMIT 0");
        identity(db);
    }
}

void writeSnapshot(sqlite3* source, const std::string& path, bool fork) {
    LocalDB dst;
    sql::open(dst.db, path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
    exec(dst.db, "PRAGMA synchronous=FULL");
    auto* task = sqlite3_backup_init(dst.db, "main", source, "main");
    require(task != nullptr, "Cannot start catalog backup");
    int rc = sqlite3_backup_step(task, -1);
    int finish = sqlite3_backup_finish(task);
    require(rc == SQLITE_DONE && finish == SQLITE_OK, "Catalog backup failed");
    require(Query(dst.db,"PRAGMA journal_mode=DELETE").string()=="delete", "Incomplete backup");
    verify(dst.db);
    const auto version=Query(dst.db,"PRAGMA user_version").scalar();
    validate(dst.db,version);
    if (fork && version) {
        Query(dst.db,"UPDATE koma_meta SET value=lower(hex(randomblob(16))) WHERE key='catalog_id'").write();
        identity(dst.db);
    }
}

// The destination must never point to an incomplete backup. Keep the SQLite
// database and any transient journal in our own directory on the target volume.
// Publish only after verification and sqlite3_close, without replacing a file
// created by another process between validation and publication.
struct BackupWork {
    const fs::path dir;
    explicit BackupWork(fs::path value) : dir(std::move(value)) {
        require(fs::create_directory(dir), "Cannot create backup working directory");
#ifndef _WIN32
        fs::permissions(dir,fs::perms::owner_all,fs::perm_options::replace);
#endif
    }
    ~BackupWork() {
        std::error_code ec;
        fs::remove_all(dir,ec);
    }
};
void vacant(const fs::path& target) {
    // A missing primary file can still have edits awaiting recovery. Starting
    // a different catalog here would strand them under the old catalog ID.
    auto parent=target.has_parent_path()?target.parent_path():fs::path(".");
    const auto prefix=target.filename().u8string()+".pending-";
    for (const auto& file:fs::directory_iterator(parent)) {
        auto name=file.path().filename().u8string();
        require(name.compare(0,prefix.size(),prefix)!=0,"Destination has a recovery log. Restore to a new location");
    }
    for (const auto* suffix : {"","-wal","-shm","-journal"}) {
        auto file=target;
        file+=suffix;
        require(fs::symlink_status(file).type()==fs::file_type::not_found,
                "Backup destination or SQLite sidecar already exists");
    }
}

void copyDatabase(sqlite3* source, const std::string& path, bool fork=false) {
    require(!path.empty() && path.find(char(0))==std::string::npos,"Invalid backup path");
    auto target=fs::u8path(path);
    require(!target.filename().empty(), "Missing backup filename");
    vacant(target);
    const auto parent=target.has_parent_path()?target.parent_path():fs::path(".");
    BackupWork work(parent/(".koma-backup-"+Store::newId()));
    const auto temp=work.dir/"verified.sqlite";
    writeSnapshot(source,temp.u8string(),fork);
#ifndef _WIN32
    fs::permissions(temp,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
#endif
    vacant(target);
    files::publish(temp,target,false);
}

void upgrade(sqlite3* db, const std::string& path, bool existing, std::string& backup) {
    Tx migration(db);
    if (Query(db,"PRAGMA user_version").scalar() == schemaVersion) {
        validate(db, schemaVersion);
        migration.commit();
        return;
    }
    require(Query(db,"PRAGMA user_version").scalar()==0, "Unsupported migration source");
    if (existing) {
        validate(db,0);
        // The reservation on the writer covers the snapshot and every ALTER.
        // Use a separate reader because SQLite cannot back up its own write txn.
        LocalDB reader;
        sql::open(reader.db,path,SQLITE_OPEN_READONLY);
        auto folder = fs::u8path(path).parent_path() / "MigrationBackups" /
                      ("before-v1-" + Store::newId());
        require(fs::create_directories(folder), "Cannot create migration backup directory");
        auto target = (folder / "library.sqlite").u8string();
        copyDatabase(reader.db,target);
        backup = target;
    }
    exec(db,schema);
    struct Column { const char* name; const char* type; };
    constexpr Column extra[] = {
        {"lens","TEXT NOT NULL DEFAULT ''"}, {"focal_mm","REAL NOT NULL DEFAULT 0"},
        {"aperture","REAL NOT NULL DEFAULT 0"}, {"iso","INTEGER NOT NULL DEFAULT 0"},
        {"shutter","TEXT NOT NULL DEFAULT ''"}
    };
    for (auto col : extra) {
        if (Query(db,"SELECT count(*) FROM pragma_table_info('photos') WHERE name=?").bind(1,col.name).scalar())
            continue;
        exec(db, (std::string("ALTER TABLE photos ADD COLUMN ") + col.name + " " + col.type).c_str());
    }
    exec(db, "CREATE INDEX IF NOT EXISTS idx_photos_lens ON photos(lens);"
             "CREATE INDEX IF NOT EXISTS idx_photos_iso ON photos(iso);"
             "INSERT INTO koma_meta(key,value) VALUES('catalog_id',lower(hex(randomblob(16))));"
             "PRAGMA user_version=1;");
    validate(db, schemaVersion);
    verify(db);
    migration.commit();
}
} // namespace

bool Store::schemaReadable(sqlite3* db) {
    if (!db) return false;
    try {
        validate(db,Query(db,"PRAGMA user_version").scalar());
        return true;
    } catch (const std::exception&) { return false; }
}

Store::~Store() { close(); }

bool Store::open(const std::string& path) {
    if (db_) return false;
    error_.clear();
    backup_.clear();
    recovered_ = 0;
    try {
        require(!path.empty() && path.find(char(0))==std::string::npos,"Invalid catalog path");
        auto file = fs::u8path(path);
        bool existing = fs::exists(file);
        if (!existing) {
            vacant(file);
            owner_=files::claim(file);
            vacant(file);
        }
        require(!existing || (fs::is_regular_file(fs::symlink_status(file)) && fs::file_size(file) &&
                              fs::hard_link_count(file)==1),"Empty, linked or missing catalog");
        for (const auto* suffix:{"-journal","-wal","-shm"}) {
            auto aux=snapshot::sidecar(file,suffix);
            require(snapshot::missing(aux) || (fs::is_regular_file(fs::symlink_status(aux)) &&
                    fs::hard_link_count(aux)==1),"Invalid catalog sidecar");
        }
        sql::open(db_,path,SQLITE_OPEN_READWRITE | (existing ? 0 : SQLITE_OPEN_CREATE));
        auto version = Query(db_,"PRAGMA user_version").scalar();
        if (existing) {
            validate(db_, version);
            verify(db_);
            owner_=files::claim(file);
        }
        require(Query(db_,"PRAGMA journal_mode=WAL").string()=="wal","Catalog WAL unavailable");
        exec(db_,"PRAGMA synchronous=FULL;");
        if (version < schemaVersion) upgrade(db_,path,existing,backup_);
        logPath_ = path + ".pending-" + identity(db_);
        auto logFile=fs::u8path(logPath_);
        if (snapshot::missing(logFile)) {
            require(snapshot::missing(snapshot::sidecar(logFile,"-journal")) &&
                    snapshot::missing(snapshot::sidecar(logFile,"-wal")),"Incomplete recovery log");
        } else {
            connectLog();
            readLog();
            const int count = static_cast<int>(outbox_.size());
            if (count && retry()) recovered_ = count;
        }
        return true;
    } catch (const std::exception& e) {
        error_ = e.what();
        close();
        return false;
    }
}

std::string Store::id() const {
    require(db_!=nullptr,"No open catalog");
    return identity(db_);
}

bool Store::backupDaily(const std::string& directory,const std::string& day) {
    try {
        require(db_ && retry(),"Pending changes prevent backup");
        if (!Query(db_,"SELECT 1 FROM photos UNION ALL SELECT 1 FROM albums LIMIT 1").next()) return true;
        require(day.size()==10 && day[4]=='-' && day[7]=='-' &&
                day.find_first_not_of("0123456789-")==std::string::npos,"Invalid backup date");
        auto dir=fs::u8path(directory);
        fs::create_directories(dir);
        auto path=dir/("Auto-"+day+".sqlite");
        if (snapshot::missing(path)) copyDatabase(db_,path.u8string());
        else {
            require(fs::is_regular_file(fs::symlink_status(path)), "Invalid automatic backup");
            LocalDB prior;
            sql::open(prior.db,path.u8string(),SQLITE_OPEN_READONLY);
            verify(prior.db);
            validate(prior.db,Query(prior.db,"PRAGMA user_version").scalar());
            require(identity(prior.db)==id(), "Automatic backup belongs to a different catalog");
        }
        return true;
    } catch (const std::exception& e) { error_=e.what(); return false; }
}

void Store::checkPending(const std::string& source,const std::string& privateDirectory,sqlite3* copy) {
    if (Query(copy,"PRAGMA user_version").scalar()<1) return;
    const auto log=fs::u8path(source+".pending-"+identity(copy));
    if (snapshot::missing(log)) {
        require(snapshot::missing(snapshot::sidecar(log,"-journal")) &&
                snapshot::missing(snapshot::sidecar(log,"-wal")),"Incomplete recovery log");
        return;
    }
    BackupWork work(fs::u8path(privateDirectory)/(".recovery-check-"+newId()));
    const auto scratch=work.dir/"pending.sqlite";
    snapshot::copyStable(log,scratch);
    LocalDB saved;
    sql::open(saved.db,scratch.u8string(),SQLITE_OPEN_READWRITE);
    verify(saved.db);
    require(!Query(saved.db,"SELECT 1 FROM pending LIMIT 1").next(),
            "Unsaved edits in source catalog. Recover them before importing");
}

void Store::restoreCopy(const std::string& source,const std::string& newPath,
                        const std::function<void(const std::string&)>& checkEdit) {
    const auto target=fs::u8path(newPath);
    vacant(target);
    const auto parent=target.has_parent_path()?target.parent_path():fs::path(".");
    BackupWork work(parent/(".restore-"+newId()));
    const auto temp=work.dir/"source.sqlite";
    snapshot::copyStable(fs::u8path(source),temp);
    auto wal=snapshot::sidecar(temp,"-wal");
    auto walBytes=snapshot::missing(wal)?0:fs::file_size(wal);
    LocalDB reader;
    sql::open(reader.db,temp.u8string(),SQLITE_OPEN_READWRITE);
    auto db=reader.db;
    exec(db,"PRAGMA query_only=ON");
    verify(db);
    const auto version=Query(db,"PRAGMA user_version").scalar();
    validate(db,version);
    require(!Query(db,"SELECT 1 FROM sqlite_master WHERE type IN ('trigger','view') OR "
                     "(type='table' AND name NOT IN ('photos','albums','album_photos','variants','koma_meta','edit_history')) LIMIT 1").next(),
            "Unexpected objects in source catalog");
    checkPending(source,work.dir.u8string(),db);
    for (const auto* table:{"photos","variants","edit_history"}) {
        if (!Query(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name=?").bind(1,table).next()) continue;
        const auto entries=std::string("SELECT edit_json FROM ")+table+" WHERE length(edit_json)>0";
        Query rows(db,entries.c_str());
        while (rows.next()) {
            auto value=rows.text();
            require(Query(db,"SELECT CASE WHEN json_valid(?1) THEN json_type(?1)='object' ELSE 0 END")
                       .bind(1,value).scalar()!=0,"Invalid edit in source catalog");
            if (checkEdit) checkEdit(value);
        }
    }
    snapshot::checkpoint(db,walBytes);
    copyDatabase(db,newPath,true);
}

bool Store::backupTo(const std::string& newPath) {
    try {
        require(db_ && retry(), "Pending changes prevent backup");
        copyDatabase(db_,newPath);
        return true;
    } catch (const std::exception& e) { error_ = e.what(); return false; }
}

void Store::close() {
    if (log_) sqlite3_close_v2(log_);
    if (db_) sqlite3_close_v2(db_);
    log_ = db_ = nullptr;
    files::release(owner_);
    owner_=-1;
    outbox_.clear();
    unstaged_.clear();
    unreadable_ = false;
}

std::string Store::newId() {
    unsigned char bytes[8];
    sqlite3_randomness(sizeof(bytes),bytes);
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (auto b:bytes) { result += digits[b >> 4]; result += digits[b & 15]; }
    return result;
}
} // namespace koma::catalog
