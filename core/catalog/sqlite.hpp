#pragma once
#include <sqlite3.h>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <limits>

namespace koma::catalog::sql {

inline void require(bool success, const char* what) {
    if (!success) throw std::runtime_error(what);
}
inline void check(sqlite3* db, int rc) {
    if (rc != SQLITE_OK) throw std::runtime_error(db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
}
inline void exec(sqlite3* db, const char* sql) {
    check(db, sqlite3_exec(db, sql, nullptr, nullptr, nullptr));
}
inline void open(sqlite3*& db, const std::string& path, int flags) {
    int rc = sqlite3_open_v2(path.c_str(), &db, flags, nullptr);
    check(db, rc);
    check(db, sqlite3_busy_timeout(db, 1000));
    exec(db, "PRAGMA trusted_schema=OFF; PRAGMA foreign_keys=ON;");
}
class Tx {
    sqlite3* db_;
public:
    explicit Tx(sqlite3* db, bool readOnly=false) : db_(db) { exec(db_, readOnly ? "BEGIN" : "BEGIN IMMEDIATE"); }
    Tx(const Tx&) = delete;
    Tx& operator=(const Tx&) = delete;
    void commit() {
        exec(db_, "COMMIT");
        db_ = nullptr;
    }
    ~Tx() {
        if (db_ && !sqlite3_get_autocommit(db_))
            sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
    }
};

class Query {
    sqlite3* db_;
    sqlite3_stmt* q_ = nullptr;
public:
    Query(sqlite3* db, const char* sql) : db_(db) {
        check(db_, sqlite3_prepare_v2(db_, sql, -1, &q_, nullptr));
    }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    ~Query() { sqlite3_finalize(q_); }
    Query& bind(int i, const std::string& v) {
        require(v.size() <= std::numeric_limits<int>::max(), "SQL input too long");
        check(db_, sqlite3_bind_text(q_, i, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT));
        return *this;
    }
    Query& bind(int i, int64_t v) { check(db_, sqlite3_bind_int64(q_, i, v)); return *this; }
    Query& bindReal(int i, double v) { check(db_, sqlite3_bind_double(q_, i, v)); return *this; }
    double real(int i) const { return sqlite3_column_double(q_, i); }
    void reset() {
        check(db_, sqlite3_reset(q_));
        check(db_, sqlite3_clear_bindings(q_));
    }
    bool next() {
        int rc = sqlite3_step(q_);
        if (rc == SQLITE_DONE) return false;
        if (rc != SQLITE_ROW) check(db_, rc);
        return true;
    }
    void write() {
        require(!next() && sqlite3_changes(db_) == 1, "Missing or changed catalog row");
    }
    int64_t number(int i = 0) const { return sqlite3_column_int64(q_, i); }
    std::string text(int i = 0) const {
        auto p = reinterpret_cast<const char*>(sqlite3_column_text(q_, i));
        if (!p && sqlite3_errcode(db_) == SQLITE_NOMEM) throw std::bad_alloc();
        return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(q_, i))) : std::string{};
    }
    int64_t scalar() { require(next(), "No query result"); return number(); }
    std::string string() { require(next(), "No query result"); return text(); }
};

} // namespace koma::catalog::sql
