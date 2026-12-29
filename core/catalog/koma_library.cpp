#include "koma_catalog_store.hpp"
#include "sqlite.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <variant>
#include <unordered_map>

namespace koma::catalog {
using namespace sql;
namespace {
int64_t clockMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
bool pathValid(const std::string& s) {
    if (s.empty() || s.find('\0') != std::string::npos) return false;
    if (s.front()=='/') return true;
    const bool drive=(s.front()>='a' && s.front()<='z') || (s.front()>='A' && s.front()<='Z');
    return drive && s.size()>=4 && s[1]==':' && (s[2]=='\\' || s[2]=='/');
}
const char columns[] =
    "SELECT id,path,folder,filename,ext,is_raw,width,height,captured_at,camera,imported_at,"
    "rating,color_tag,favorite,edited,lens,focal_mm,aperture,iso,shutter,"
    "CASE WHEN json_valid(edit_json) THEN json_extract(edit_json,'$.formatMm') END,";
Photo readPhoto(Query& q) {
    Photo p;
    p.id=q.text(); p.path=q.text(1); p.folder=q.text(2); p.filename=q.text(3); p.ext=q.text(4);
    p.raw=q.number(5)!=0; p.width=int(q.number(6)); p.height=int(q.number(7));
    p.capturedAt=q.text(8); p.camera=q.text(9); p.importedAt=q.number(10);
    p.rating=int(q.number(11)); p.colorTag=int(q.number(12)); p.favorite=q.number(13)!=0;
    p.edited=q.number(14)!=0; p.lens=q.text(15); p.focalMm=q.real(16); p.aperture=q.real(17);
    p.iso=int(q.number(18)); p.shutter=q.text(19); p.formatMm=q.real(20); p.editJson=q.text(21);
    return p;
}
template<class F>
bool command(sqlite3* db, std::string& error, F run, bool read=false) {
    if (!db) { error="No open catalog"; return false; }
    try {
        Tx tx(db, read);
        run();
        tx.commit();
        return true;
    } catch (const std::exception& e) { error=e.what(); return false; }
}
} // namespace

bool Store::importPhotos(const std::vector<Photo>& rows, const std::string& batch, Ids& ids,
                         const std::vector<ImportAlbum>& albums, size_t* created) {
    ids.clear();
    if (created) *created=0;
    size_t newAlbums=0;
    Ids loaded;
    if (rows.empty() || batch.empty()) return false;
    bool ok=command(db_,error_,[&] {
        Query insert(db_, R"SQL(
            INSERT INTO photos(id,path,folder,filename,ext,is_raw,width,height,captured_at,
                camera,imported_at,import_batch,rating,color_tag,lens,focal_mm,aperture,iso,shutter,favorite)
            VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
            ON CONFLICT(path) DO UPDATE SET imported_at=excluded.imported_at, import_batch=excluded.import_batch,
                lens=CASE WHEN photos.lens='' THEN excluded.lens ELSE photos.lens END,
                focal_mm=CASE WHEN photos.focal_mm=0 THEN excluded.focal_mm ELSE photos.focal_mm END,
                aperture=CASE WHEN photos.aperture=0 THEN excluded.aperture ELSE photos.aperture END,
                iso=CASE WHEN photos.iso=0 THEN excluded.iso ELSE photos.iso END,
                shutter=CASE WHEN photos.shutter='' THEN excluded.shutter ELSE photos.shutter END
            RETURNING id
        )SQL");
        // Re-importing a reference never resets the user's current flags, even
        // when an explicit zero rating disagrees with a stale external sidecar.
        const auto time=clockMs();
        loaded.reserve(rows.size());
        std::unordered_map<std::string,std::string> byPath;
        for (auto& p : rows) {
            require(pathValid(p.path) && !p.filename.empty() && !p.ext.empty(), "Invalid photo reference");
            insert.reset();
            insert.bind(1,newId()).bind(2,p.path).bind(3,p.folder).bind(4,p.filename).bind(5,p.ext)
                .bind(6,p.raw).bind(7,p.width).bind(8,p.height).bind(9,p.capturedAt).bind(10,p.camera)
                .bind(11,time).bind(12,batch).bind(13,std::clamp(p.rating,0,5)).bind(14,std::clamp(p.colorTag,0,7))
                .bind(15,p.lens).bindReal(16,p.focalMm).bindReal(17,p.aperture).bind(18,p.iso).bind(19,p.shutter).bind(20,p.favorite);
            loaded.push_back(insert.string());
            insert.write();
            if (!albums.empty()) byPath.emplace(p.path,loaded.back());
        }
        if (albums.empty()) return;
        Query find(db_,"SELECT value FROM koma_meta WHERE key=?");
        Query remember(db_,"INSERT INTO koma_meta(key,value) VALUES(?,?)");
        Query album(db_,"INSERT INTO albums(id,name,created_at) VALUES(?,?,?) ON CONFLICT(id) DO NOTHING");
        Query link(db_,"INSERT INTO album_photos(album_id,photo_id,added_at) VALUES(?,?,?) "
                       "ON CONFLICT(album_id,photo_id) DO UPDATE SET photo_id=excluded.photo_id");
        for (const auto& group:albums) {
            require(!group.name.empty() && group.name.size()<=4096 && group.name.find('\0')==std::string::npos &&
                    !group.paths.empty(),"Invalid external collection");
            auto key="external-album:"+group.name;
            find.reset();
            find.bind(1,key);
            std::string id;
            if (find.next()) id=find.text();
            else {
                id=group.legacyId.empty()?newId():group.legacyId;
                remember.reset();
                remember.bind(1,key).bind(2,id).write();
            }
            album.reset();
            require(!album.bind(1,id).bind(2,group.name).bind(3,time).next(),"Unable to create external album");
            if (sqlite3_changes(db_)) ++newAlbums;
            else require(Query(db_,"SELECT 1 FROM albums WHERE id=?").bind(1,id).next(),"Missing external album");
            for (const auto& path:group.paths) {
                auto row=byPath.find(path);
                require(row!=byPath.end(),"Missing external album member");
                link.reset();
                link.bind(1,id).bind(2,row->second).bind(3,time).write();
            }
        }
    });
    if (ok) {
        ids.swap(loaded);
        if (created) *created=newAlbums;
    }
    return ok;
}

bool Store::query(const Filter& f, Library& result) {
    Library next;
    bool ok=command(db_,error_,[&] {
        std::string batch;
        Query last(db_,"SELECT import_batch FROM photos ORDER BY imported_at DESC,rowid DESC LIMIT 1");
        if (last.next()) batch=last.text();
        Query count(db_,"SELECT count(*),sum(import_batch=? AND import_batch!=''),sum(favorite),sum(edited) FROM photos");
        count.bind(1,batch);
        require(count.next(),"Cannot read catalog counts");
        next.all=count.number(); next.recent=count.number(1); next.favorites=count.number(2); next.edited=count.number(3);
        auto groups=[&](const char* sql, std::vector<Group>& out) {
            Query q(db_,sql);
            while (q.next()) out.push_back({q.text(),q.text(1),q.number(2)});
        };
        groups("SELECT folder,'',count(*) FROM photos GROUP BY folder ORDER BY folder",next.folders);
        for (auto& group:next.folders) group.name=group.id.substr(group.id.find_last_of("/\\")+1);
        groups("SELECT a.id,a.name,count(ap.photo_id) FROM albums a LEFT JOIN album_photos ap ON a.id=ap.album_id "
               "GROUP BY a.id ORDER BY a.created_at,a.rowid",next.albums);
        groups("SELECT '',camera,count(*) FROM photos WHERE camera!='' GROUP BY camera ORDER BY count(*) DESC,camera",next.cameras);
        groups("SELECT '',lens,count(*) FROM photos WHERE lens!='' GROUP BY lens ORDER BY count(*) DESC,lens",next.lenses);

        // Never load mask rasters and full edit documents into the grid view.
        std::string sql=std::string(columns)+"'' FROM photos WHERE 1";
        using Arg=std::variant<std::string,double>;
        std::vector<Arg> args;
        auto add=[&](const char* clause, Arg value){ sql+=" AND "; sql+=clause; args.push_back(std::move(value)); };
        if (f.scope=="album") add("id IN (SELECT photo_id FROM album_photos WHERE album_id=?)",f.album);
        else if (f.scope=="folder") add("folder=?",f.folder);
        else if (f.scope=="recent") add("import_batch=? AND import_batch!=''",batch);
        else if (f.scope=="favorites") sql+=" AND favorite=1";
        else if (f.scope=="edited") sql+=" AND edited=1";
        if (f.format=="raw") sql+=" AND is_raw=1";
        else if (f.format=="jpg") sql+=" AND ext IN ('jpg','jpeg')";
        else if (f.format=="heic") sql+=" AND ext IN ('heic','heif')";
        if (f.minRating>0) add("rating>=?",double(f.minRating));
        if (f.colorTag>0) add("color_tag=?",double(f.colorTag));
        if (!f.camera.empty()) add("camera=?",f.camera);
        if (!f.lens.empty()) add("lens=?",f.lens);
        if (f.minFocal>0) add("focal_mm>=?",f.minFocal);
        if (f.maxFocal>0) add("focal_mm>0 AND focal_mm<=?",f.maxFocal);
        if (f.maxAperture>0) add("aperture>0 AND aperture<=?",f.maxAperture);
        if (f.minIso>0) add("iso>=?",double(f.minIso));
        if (!f.search.empty()) {
            const std::string pattern="%"+f.search+"%";
            add("(filename LIKE ? OR camera LIKE ? OR lens LIKE ?)",pattern);
            args.push_back(pattern); args.push_back(pattern);
        }
        sql+=" ORDER BY ";
        if (f.sortBy=="rating") sql+="rating DESC,";
        else if (f.sortBy=="captured") sql+="captured_at DESC,";
        else if (f.sortBy!="name") sql+="imported_at DESC,";
        sql+="filename COLLATE NOCASE,id";
        Query photos(db_,sql.c_str());
        int param=0;
        for (auto& arg:args) {
            ++param;
            if (auto value=std::get_if<std::string>(&arg)) photos.bind(param,*value);
            else photos.bindReal(param,std::get<double>(arg));
        }
        while (photos.next()) next.photos.push_back(readPhoto(photos));
    },true);
    if (ok) result=std::move(next);
    return ok;
}

std::optional<Photo> Store::photo(const std::string& id) {
    if (!db_) return {};
    try {
        std::string sql=std::string(columns)+"edit_json FROM photos WHERE id=?";
        Query q(db_,sql.c_str());
        if (q.bind(1,id).next()) {
            auto p=readPhoto(q);
            auto pendingEdit=pendingJson(id);
            if (!pendingEdit.empty()) p.editJson=std::move(pendingEdit);
            return p;
        }
    } catch (const std::exception& e) { error_=e.what(); }
    return {};
}

std::string Store::idForPath(const std::string& path) {
    if (!db_) return {};
    try {
        Query q(db_,"SELECT id FROM photos WHERE path=?");
        if (q.bind(1,path).next()) return q.text();
    } catch (const std::exception& e) { error_=e.what(); }
    return {};
}

bool Store::relink(const Photo& old, const Photo& p) {
    return command(db_,error_,[&] {
        require(pathValid(p.path) && p.ext==old.ext && p.width>0 && p.height>0 &&
            (!old.width || (p.width==old.width && p.height==old.height)) &&
            (old.camera.empty() || p.camera.empty() || p.camera==old.camera), "Original metadata mismatch");
        Query(db_,"UPDATE photos SET path=?,folder=?,filename=? WHERE id=? AND path=?")
            .bind(1,p.path).bind(2,p.folder).bind(3,p.filename).bind(4,old.id).bind(5,old.path).write();
    });
}

bool Store::updateMeta(const Ids& ids, const Metadata& m) {
    if (ids.empty()) return false;
    if (!m.rating && !m.colorTag && !m.favorite) return true;
    return command(db_,error_,[&] {
        Query q(db_,"UPDATE photos SET rating=coalesce(?2,rating),color_tag=coalesce(?3,color_tag),"
                    "favorite=coalesce(?4,favorite) WHERE id=?1");
        for (const auto& id : ids) {
            q.reset();
            q.bind(1,id);
            if (m.rating) q.bind(2,std::clamp(*m.rating,0,5));
            if (m.colorTag) q.bind(3,std::clamp(*m.colorTag,0,7));
            if (m.favorite) q.bind(4,*m.favorite);
            q.write();
        }
    });
}

std::string Store::createAlbum(const std::string& name) {
    if (name.empty()) return {};
    auto id=newId();
    if (!command(db_,error_,[&] {
        Query(db_,"INSERT INTO albums(id,name,created_at) VALUES(?,?,?)").bind(1,id).bind(2,name).bind(3,clockMs()).write();
    })) return {};
    return id;
}
bool Store::deleteAlbum(const std::string& id) {
    return command(db_,error_,[&] { Query(db_,"DELETE FROM albums WHERE id=?").bind(1,id).write(); });
}
bool Store::membership(const Ids& ids, const std::string& album, bool add) {
    if (ids.empty() || album.empty()) return false;
    return command(db_,error_,[&] {
        Query q(db_,add ? "INSERT INTO album_photos(photo_id,album_id,added_at) VALUES(?,?,?) "
                          "ON CONFLICT(album_id,photo_id) DO NOTHING"
                        : "DELETE FROM album_photos WHERE photo_id=? AND album_id=?");
        auto time=clockMs();
        for (auto& id : ids) {
            q.reset();
            q.bind(1,id).bind(2,album);
            if (add) require(!q.bind(3,time).next(), "Album update failed");
            else q.write();
        }
    });
}

bool Store::removePhotos(const Ids& ids) {
    if (ids.empty() || !retry()) return false;
    return command(db_,error_,[&] {
        Query q(db_,"DELETE FROM photos WHERE id=?");
        for (auto& id : ids) { q.reset(); q.bind(1,id).write(); }
    });
}

std::vector<Variant> Store::variants(const std::string& photo) {
    if (!db_) return {};
    std::vector<Variant> result;
    try {
        Query q(db_,"SELECT id,name,edit_json,created_at,updated_at FROM variants "
                    "WHERE photo_id=? ORDER BY created_at,rowid");
        q.bind(1,photo);
        while(q.next()) {
            auto id=q.text();
            auto pendingEdit=pendingJson(photo,id);
            result.push_back({id,q.text(1),pendingEdit.empty()?q.text(2):pendingEdit,q.number(3),q.number(4)});
        }
    } catch (const std::exception& e) { error_=e.what(); return {}; }
    return result;
}
} // namespace koma::catalog
