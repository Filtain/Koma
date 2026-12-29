#pragma once
#include "sqlite.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>

namespace koma::catalog::snapshot {
namespace fs=std::filesystem;
using sql::require;

inline fs::path sidecar(fs::path file,const char* suffix) {
    file+=suffix;
    return file;
}
inline bool missing(const fs::path& path) {
    return fs::symlink_status(path).type()==fs::file_type::not_found;
}
inline bool sameBytes(const fs::path& a,const fs::path& b) {
    if (fs::file_size(a)!=fs::file_size(b)) return false;
    std::ifstream left(a,std::ios::binary),right(b,std::ios::binary);
    if (!left || !right) return false;
    std::array<char,32768> l{},r{};
    do {
        left.read(l.data(),l.size());
        right.read(r.data(),r.size());
        if (left.gcount()!=right.gcount() || !std::equal(l.begin(),l.begin()+left.gcount(),r.begin()))
            return false;
    } while (left && right);
    return left.eof() && right.eof() && !left.bad() && !right.bad();
}

// SQLite may create shared memory or truncate a WAL even during inspection.
// Only use filesystem reads on the source. A checkpoint or append racing this
// operation must fail the import, never silently select the older main file.
inline void copyStable(const fs::path& source,const fs::path& dest) {
    const auto journal=sidecar(source,"-journal");
    require(missing(journal),"Close the source catalog and retry");
    for (auto suffix:{"","-wal"}) {
        auto from=sidecar(source,suffix),to=sidecar(dest,suffix);
        if (*suffix && missing(from)) continue;
        require(fs::is_regular_file(fs::symlink_status(from)) && fs::copy_file(from,to),
                "Cannot take a private catalog snapshot");
#ifdef _WIN32
        fs::permissions(to,fs::perms::owner_write,fs::perm_options::add);
#else
        fs::permissions(to,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
#endif
    }
    const auto wal=sidecar(source,"-wal"),copyWal=sidecar(dest,"-wal");
    require(fs::file_size(dest)>0 && sameBytes(source,dest) &&
            ((missing(wal) && missing(copyWal)) || (!missing(wal) && !missing(copyWal) && sameBytes(wal,copyWal))) &&
            sameBytes(source,dest) && missing(journal),"Catalog changed while copying");
}

// Reject a damaged or partial tail which SQLite would otherwise ignore.
inline void checkpoint(sqlite3* db,uint64_t walBytes) {
    if (!walBytes) return;
    const auto page=sql::Query(db,"PRAGMA page_size").scalar();
    int frames=-1,written=-1;
    sql::exec(db,"PRAGMA query_only=OFF");
    require(page>0 && sqlite3_wal_checkpoint_v2(db,"main",SQLITE_CHECKPOINT_FULL,&frames,&written)==SQLITE_OK &&
            frames>=0 && frames==written && walBytes==32+uint64_t(frames)*(page+24),
            "Incomplete WAL. Close the source app and retry");
}
} // namespace koma::catalog::snapshot
