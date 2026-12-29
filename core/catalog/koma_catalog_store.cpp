#include "koma_catalog_store.hpp"
#include "sqlite.hpp"
#include "koma_snapshot.hpp"
#include "../../engine/include/koma_engine.h"
#include <cmath>
#include <cstdlib>
#include <limits>
#include <set>
#include <string_view>
#include <chrono>
#include <algorithm>
#include <utility>

namespace koma::catalog {
using namespace sql;
namespace {
int64_t now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
std::string head(sqlite3* db, const std::string& photo) {
    Query q(db,"SELECT request FROM edit_history WHERE photo_id=? ORDER BY revision DESC LIMIT 1");
    if (q.bind(1,photo).next()) return q.text();
    return "initial:" + Query(db,"SELECT edit_json FROM photos WHERE id=?").bind(1,photo).string();
}
std::string activeVariant(sqlite3* db, const std::string& photo) {
    Query q(db,"SELECT v.id FROM edit_history h JOIN photos p ON p.id=h.photo_id "
               "JOIN variants v ON v.photo_id=h.photo_id AND v.id=h.variant_id "
               "WHERE h.photo_id=?1 AND h.revision=(SELECT MAX(revision) FROM edit_history WHERE photo_id=?1) "
               "AND h.edit_json=p.edit_json AND v.edit_json=p.edit_json");
    if (q.bind(1,photo).next()) return q.text();
    return {};
}
bool committed(sqlite3* db,const Change& change) {
    Query q(db,"SELECT photo_id,variant_id,edit_json FROM edit_history WHERE request=?");
    if (!q.bind(1,change.request).next()) return false;
    require(q.text()==change.photo && q.text(1)==change.variant && q.text(2)==change.json,
            "Revision identifier reused for another edit");
    return true;
}
// This guard also runs on recovery, where input may not have passed a host
// parser. Treat future render versions as read-only, never as current edits.
bool document(sqlite3* db, const std::string& json) {
    if (json.empty() || json.find('\0')!=std::string::npos ||
        !Query(db, "SELECT CASE WHEN json_valid(?1) THEN json_type(?1)='object' ELSE 0 END")
            .bind(1,json).scalar()) return false;
    static const std::set<std::string_view> numbers{
        "renderVersion","userExposureEv","pushStops","formatMm","enableGrain","grainAmount",
        "halationAmount","outputMode","printExposureEv","userWarmth","jpegDisabled","filmDisabled",
        "withMat","filmBorder","dateBack","dateStyle","frameNumber","rawTemp","rawTint","rawHighlightMode"
    };
    std::set<std::string> seen;
    Query fields(db,"SELECT key,type,value FROM json_each(?)");
    fields.bind(1,json);
    while (fields.next()) {
        const auto k=fields.text(), type=fields.text(1);
        if (!seen.emplace(k).second || k.find('\0')!=std::string::npos) return false;
        if (numbers.count(k)) {
            double value=fields.real(2);
            if (type=="text") {
                const auto text=fields.text(2);
                char* end=nullptr;
                value=std::strtod(text.c_str(),&end);
                if (end==text.c_str() || end!=text.c_str()+text.size()) return false;
            } else if (type!="integer" && type!="real" && type!="true" && type!="false") return false;
            if (!std::isfinite(value) || std::abs(value)>std::numeric_limits<float>::max()) return false;
            if (k=="renderVersion" && (value>CF_RENDER_VERSION || value<0 || std::floor(value)!=value)) return false;
        } else if (k=="grading" || k=="mount") {
            if (type!="object") return false;
        } else if (k=="rawGray") {
            if (type!="array") return false;
            Query card(db,"SELECT type,value FROM json_each(?)");
            card.bind(1,fields.text(2));
            int count=0;
            while (card.next()) {
                if ((card.text()!="real" && card.text()!="integer") ||
                    !(card.real(1)>=.012 && card.real(1)<=.95) || ++count>3) return false;
            }
            if (count && count!=3) return false;
        } else if (k=="recipeId" || k=="filmCode" || k=="filmMood" || k=="stockCalibration" || k=="scannerHead") {
            if (type!="text") return false;
            if (k=="recipeId") {
                const auto id=fields.text(2);
                if (id.find_first_of("/\\:")!=std::string::npos || id.find('\0')!=std::string::npos ||
                    id=="." || id=="..") return false;
            }
        }
    }
    return true;
}

bool valid(sqlite3* db,const Change& change) {
    if (change.photo.empty() || change.request.size()>128 || change.request.find('\0')!=std::string::npos ||
        !document(db,change.json)) return false;
    return Query(db,"SELECT EXISTS(SELECT 1 FROM photos WHERE id=?1) AND "
                    "(?2='' OR EXISTS(SELECT 1 FROM variants WHERE id=?2 AND photo_id=?1))")
        .bind(1,change.photo).bind(2,change.variant).scalar()==1;
}
void record(sqlite3* db, const Change& change, int64_t number) {
    Query(db,"INSERT INTO edit_history(photo_id,revision,request,variant_id,edit_json,created_at)"
             " VALUES(?,?,?,?,?,?)").bind(1,change.photo).bind(2,number).bind(3,change.request)
        .bind(4,change.variant).bind(5,change.json).bind(6,now()).write();
}
void insertCopy(sqlite3* db,const std::string& pid,const std::string& id,
                const std::string& name,const std::string& json) {
    require(!id.empty() && !name.empty() && !json.empty(), "Incomplete virtual copy");
    Query(db,"INSERT INTO variants(id,photo_id,name,edit_json,created_at,updated_at)"
             " VALUES(?1,?2,?3,?4,?5,?5)").bind(1,id).bind(2,pid).bind(3,name)
        .bind(4,json).bind(5,now()).write();
}
}

void Store::connectLog() {
    if (log_) return;
    try {
        auto file=std::filesystem::u8path(logPath_);
        auto existing=!snapshot::missing(file);
        if (existing) require(std::filesystem::is_regular_file(std::filesystem::symlink_status(file)) &&
                              std::filesystem::hard_link_count(file)==1,"Invalid recovery log file");
        for (auto suffix:{"-journal","-wal","-shm"}) {
            auto item=snapshot::sidecar(file,suffix);
            require(snapshot::missing(item) || (existing && std::filesystem::is_regular_file(std::filesystem::symlink_status(item)) &&
                    std::filesystem::hard_link_count(item)==1),"Invalid recovery sidecar");
        }
        sql::open(log_,logPath_,SQLITE_OPEN_READWRITE|(existing?0:SQLITE_OPEN_CREATE));
        exec(log_,"PRAGMA synchronous=FULL;");
        require(Query(log_,"PRAGMA quick_check").string()=="ok","Damaged recovery log");
        require(!Query(log_,"SELECT 1 FROM sqlite_master WHERE type IN ('view','trigger') OR "
                         "(type='table' AND name NOT IN ('pending','recovery_owner')) LIMIT 1").next(),
                "Unexpected recovery database");
        auto version=Query(log_,"PRAGMA user_version").scalar();
        require(version==0 || version==1,"Unsupported recovery log version");
        const auto owner=id();
        if (version==0) {
            // v0 logs had only a pending table. Adopt a legacy log only when
            // its schema is recognizable, including after a failed first save.
            Tx init(log_);
            exec(log_,"CREATE TABLE IF NOT EXISTS pending (seq INTEGER PRIMARY KEY, request TEXT UNIQUE NOT NULL,"
                      " photo TEXT NOT NULL, variant TEXT NOT NULL, edit_json TEXT NOT NULL, parent TEXT NOT NULL);");
            Query(log_,"SELECT seq,request,photo,variant,edit_json,parent FROM pending LIMIT 0");
            exec(log_,"CREATE TABLE recovery_owner (catalog_id TEXT PRIMARY KEY NOT NULL);");
            Query(log_,"INSERT INTO recovery_owner VALUES(?)").bind(1,owner).write();
            exec(log_,"PRAGMA user_version=1;");
            init.commit();
        }
        require(Query(log_,"SELECT count(*)=1 AND min(catalog_id)=? FROM recovery_owner")
                .bind(1,owner).scalar()==1,"Recovery log belongs to a different catalog");
    } catch (...) {
        if (log_) sqlite3_close_v2(log_);
        log_ = nullptr;
        throw;
    }
}

void Store::readLog() {
    unreadable_ = true;
    std::vector<Staged> items;
    Query q(log_,"SELECT photo,variant,edit_json,request,parent FROM pending ORDER BY seq");
    while (q.next()) items.push_back({{q.text(),q.text(1),q.text(2),q.text(3)},q.text(4)});
    outbox_ = std::move(items);
    unreadable_ = false;
}

void Store::stage() {
    connectLog();
    Tx tx(log_);
    readLog();
    for (const Change& c : unstaged_) {
        if (committed(db_,c)) continue;
        auto parent = head(db_,c.photo);
        auto prior = std::find_if(outbox_.rbegin(),outbox_.rend(),
                                 [&](const Staged& item){return item.change.photo==c.photo;});
        if (prior != outbox_.rend()) parent = prior->change.request;
        Query(log_,"INSERT INTO pending(request,photo,variant,edit_json,parent) VALUES(?,?,?,?,?)")
            .bind(1,c.request).bind(2,c.photo).bind(3,c.variant).bind(4,c.json).bind(5,parent).write();
        outbox_.push_back({c,parent});
    }
    tx.commit();
    unstaged_.clear();
}

void Store::apply(const Change& c, const std::string* parent) {
    if (committed(db_,c)) return;
    require(valid(db_,c), "Invalid edit or virtual copy");
    if (parent) require(head(db_,c.photo)==*parent, "A newer edit exists. Recovery requires review");
    auto previous = Query(db_,"SELECT COALESCE(MAX(revision),-1) FROM edit_history WHERE photo_id=?")
                    .bind(1,c.photo).scalar();
    if (previous<0) {
        auto prior = Query(db_,"SELECT edit_json FROM photos WHERE id=?").bind(1,c.photo).string();
        if (!prior.empty()) record(db_,{c.photo,{},prior,newId()+newId()},0);
        previous = 0;
    }
    Query(db_,"UPDATE photos SET edit_json=?, edited=1 WHERE id=?").bind(1,c.json).bind(2,c.photo).write();
    if (!c.variant.empty()) {
        Query(db_,"UPDATE variants SET edit_json=?,updated_at=? WHERE id=? AND photo_id=?")
            .bind(1,c.json).bind(2,now()).bind(3,c.variant).bind(4,c.photo).write();
    }
    record(db_,c,previous+1);
}

// Lock ordering is always recovery log -> catalog. Committing the main write
// first leaves a replayable request if the process stops before log cleanup.
bool Store::drain() {
    Tx logTx(log_);
    readLog();
    if (!outbox_.empty()) {
        Tx tx(db_);
        for (const auto& staged:outbox_) apply(staged.change, &staged.parent);
        tx.commit();
        exec(log_,"DELETE FROM pending");
    }
    logTx.commit();
    outbox_.clear();
    return true;
}

bool Store::retry() {
    if (!db_) return false;
    try {
        error_.clear();
        if (!unstaged_.empty()) stage();
        if (pending()) {
            connectLog();
            return drain();
        }
        return true;
    } catch (const std::exception& e) {
        error_ = e.what();
        return false;
    }
}

Save Store::submit(Change c) {
    if (!db_) return Save::rejected;
    try {
        if (c.request.empty()) c.request = newId()+newId();
        if (!valid(db_,c)) { error_ = "Invalid edit or virtual copy"; return Save::rejected; }
        if (committed(db_,c)) return Save::committed;
        auto same = [&](const Change& v) {
            if (v.request!=c.request) return false;
            require(v.photo==c.photo && v.variant==c.variant && v.json==c.json, "Conflicting request");
            return true;
        };
        for (const auto& item : outbox_) if (same(item.change)) return retry()?Save::committed:Save::pending;
        for (const auto& v : unstaged_) if (same(v)) return retry()?Save::committed:Save::pending;
        unstaged_.push_back(std::move(c));
        return retry()?Save::committed:Save::pending;
    } catch (const std::exception& e) {
        error_ = e.what();
        return Save::rejected;
    }
}

std::string Store::pendingJson(const std::string& photo,const std::string& variant) const {
    auto matches=[&](const Change& v){return v.photo==photo && (variant.empty() || variant==v.variant);};
    for (auto it=unstaged_.rbegin();it!=unstaged_.rend();++it) if(matches(*it)) return it->json;
    for (auto it=outbox_.rbegin();it!=outbox_.rend();++it) if(matches(it->change)) return it->change.json;
    return {};
}

std::string Store::activeCopy(const std::string& photo) const {
    if (!db_) return {};
    for (auto it=unstaged_.rbegin(); it!=unstaged_.rend(); ++it)
        if (it->photo==photo) return it->variant;
    for (auto it=outbox_.rbegin(); it!=outbox_.rend(); ++it)
        if (it->change.photo==photo) return it->change.variant;
    try { return activeVariant(db_,photo); }
    catch (const std::exception&) { return {}; }
}

bool Store::batch(const std::vector<Change>& changes) {
    if (changes.empty() || !retry()) return false;
    try {
        Tx tx(db_);
        for (auto c:changes) {
            if (c.variant.empty()) c.variant=activeVariant(db_,c.photo);
            if (c.request.empty()) c.request=newId()+newId();
            apply(c,nullptr);
        }
        tx.commit();
        return true;
    } catch (const std::exception& e) { error_ = e.what(); return false; }
}

bool Store::createCopy(const Change& copy, const std::string& name,
                       const std::string& primaryName, const std::string& primaryJson) {
    if (!retry()) return false;
    try {
        Tx tx(db_);
        if (!primaryJson.empty() && !Query(db_,"SELECT 1 FROM variants WHERE photo_id=? LIMIT 1")
                                      .bind(1,copy.photo).next()) {
            require(valid(db_,{copy.photo,{},primaryJson,{}}),"Invalid primary copy");
            insertCopy(db_,copy.photo,newId(),primaryName,primaryJson);
        }
        insertCopy(db_,copy.photo,copy.variant,name,copy.json);
        auto c=copy;
        if(c.request.empty()) c.request=newId()+newId();
        apply(c,nullptr);
        tx.commit();
        return true;
    } catch (const std::exception& e) { error_ = e.what(); return false; }
}

bool Store::copyAction(const std::string& photo,const std::string& variant,const std::string* name) {
    if (!retry()) return false;
    try {
        Tx tx(db_);
        const bool active = !name && activeVariant(db_,photo)==variant;
        Query q(db_,name ? "UPDATE variants SET name=?3,updated_at=?4 WHERE photo_id=?1 AND id=?2"
                         : "DELETE FROM variants WHERE photo_id=?1 AND id=?2");
        q.bind(1,photo).bind(2,variant);
        if (name) q.bind(3,*name).bind(4,now());
        q.write();
        if (active) {
            Query first(db_,"SELECT id,edit_json FROM variants WHERE photo_id=? ORDER BY created_at,rowid LIMIT 1");
            if (first.bind(1,photo).next())
                apply({photo,first.text(),first.text(1),newId()+newId()},nullptr);
        }
        tx.commit();
        return true;
    } catch (const std::exception& e) { error_ = e.what(); return false; }
}

bool Store::renameCopy(const std::string& photo,const std::string& variant,const std::string& name) {
    return !name.empty() && copyAction(photo,variant,&name);
}

bool Store::deleteCopy(const std::string& photo,const std::string& variant) {
    return copyAction(photo,variant,nullptr);
}

std::vector<Revision> Store::history(const std::string& photo,int limit) const {
    std::vector<Revision> result;
    if (!db_) return result;
    try {
        Query q(db_,"SELECT revision,variant_id,edit_json,request,created_at FROM edit_history"
                    " WHERE photo_id=? ORDER BY revision DESC LIMIT ?");
        q.bind(1,photo).bind(2,std::clamp(limit,1,1000));
        while(q.next()) result.push_back({q.number(),photo,q.text(1),q.text(2),q.text(3),q.number(4)});
    } catch (const std::exception&) { return {}; }
    return result;
}

int64_t Store::revision(const std::string& photo) const {
    if (!db_) return -1;
    try {
        return Query(db_,"SELECT COALESCE(MAX(revision),0) FROM edit_history WHERE photo_id=?").bind(1,photo).scalar();
    } catch (const std::exception&) { return -1; }
}
} // namespace koma::catalog
