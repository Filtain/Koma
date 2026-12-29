#include "koma_external.hpp"
#include "koma_snapshot.hpp"
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include "koma_catalog_files.hpp"

namespace koma::catalog::external {
namespace fs=std::filesystem;
using namespace sql;
using std::string;
namespace {
struct Copy {
    fs::path dir;
    sqlite3* db=nullptr;
    ~Copy() {
        if (db) sqlite3_close_v2(db);
        if (dir.empty()) return;
        std::error_code ec;
        fs::remove_all(dir,ec);
    }
    void load(const fs::path& source) {
        unsigned char nonce[16];
        sqlite3_randomness(sizeof(nonce),nonce);
        string id="koma-import-";
        for (auto n:nonce) {
            id+="0123456789abcdef"[n>>4];
            id+="0123456789abcdef"[n&15];
        }
        auto folder=fs::temp_directory_path()/id;
        require(fs::create_directory(folder),"Cannot reserve private catalog directory");
        dir=std::move(folder);
#ifndef _WIN32
        fs::permissions(dir,fs::perms::owner_all,fs::perm_options::replace);
#endif
        auto file=dir/"catalog.sqlite";
        snapshot::copyStable(source,file);
        auto wal=snapshot::sidecar(file,"-wal");
        auto bytes=snapshot::missing(wal)?0:fs::file_size(wal);
        sql::open(db,file.u8string(),SQLITE_OPEN_READWRITE | SQLITE_OPEN_PRIVATECACHE);
        sqlite3_limit(db,SQLITE_LIMIT_LENGTH,16*1024*1024);
#ifdef SQLITE_DBCONFIG_DEFENSIVE
        check(db,sqlite3_db_config(db,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr));
#endif
#ifdef SQLITE_DBCONFIG_ENABLE_VIEW
        check(db,sqlite3_db_config(db,SQLITE_DBCONFIG_ENABLE_VIEW,0,nullptr));
#endif
        // Opening a connection is lazy. Read the private header and schema
        // before asking SQLite for WAL frame counts or the real page size.
        Query(db,"SELECT count(*) FROM sqlite_master").scalar();
        snapshot::checkpoint(db,bytes);
        exec(db,"PRAGMA query_only=ON");
    }
};
using Columns=std::set<string>;
Columns columns(sqlite3* db,const char* table) {
    // All SQL identifiers are compile-time literals. Reject views, virtual
    // tables and foreign schema code, even on old SQLite versions.
    Query q(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name=? COLLATE NOCASE "
               "AND upper(ltrim(sql)) LIKE 'CREATE TABLE%'");
    if (!q.bind(1,table).next()) return {};
    Query info(db,("PRAGMA table_info("+string(table)+")").c_str());
    Columns fields;
    while (info.next()) {
        auto name=info.text(1);
        for (auto& c:name) c=char(std::toupper(static_cast<unsigned char>(c)));
        fields.insert(std::move(name));
    }
    return fields;
}
string option(const Columns& columns,const char* name,const char* field,const char* fallback="0") {
    return columns.count(name)?field:fallback;
}
int lrColor(string name) {
    static constexpr const char* labels[]={"","red","orange","yellow","green","cyan","blue","purple"};
    static constexpr const char* local[]={"","红","橙","黄","绿","青","蓝","紫"};
    for (auto& c:name) c=char(std::tolower(static_cast<unsigned char>(c)));
    for (int i=1;i<=7;++i)
        if (name.find(labels[i])!=string::npos || name.find(local[i])!=string::npos) return i;
    return 0;
}
int c1Color(int64_t tag) { return tag<1 || tag>7?0:tag==5?6:tag>=6?7:int(tag); }

bool normalize(string& part) {
    if (part.size()>32767 || part.find('\0')!=string::npos) return false;
    std::replace(part.begin(),part.end(),'\\','/');
    if (part.compare(0,2,"//")==0 || part.find("://")!=string::npos) return false;
    const bool drive=part.size()>2 && std::isalpha((unsigned char)part[0]) && part[1]==':' && part[2]=='/';
    if (part.find(':',drive?2:0)!=string::npos) return false;
    auto segments=fs::u8path(part);
    return std::none_of(segments.begin(),segments.end(),[](const fs::path& s) { return s==".."; });
}

fs::path locate(const fs::path& base,const std::vector<fs::path>& mounts,const string& r,
                const string& relative,const fs::path& file,bool c1,bool& moved) {
    auto root=fs::u8path(r),rel=fs::u8path(relative);
    if (c1 && root.empty()) root=base/"Originals";
#ifndef _WIN32
    if (c1 && root.is_relative() && r.find(':')==string::npos) root=fs::path("/")/root;
#endif
    auto original=(root/rel/file).lexically_normal();
    if (files::localFile(original)) return original;
    // Do not guess between two different originals after a drive change.
    fs::path candidate;
    bool ambiguous=false;
    auto attempt=[&](const fs::path& parent) {
        auto path=(parent/file).lexically_normal();
        if (!files::localFile(path)) return;
        if (!candidate.empty() && !fs::equivalent(candidate,path)) ambiguous=true;
        else candidate=path;
    };
    auto leaf=root.filename();
    if (leaf.empty()) leaf=root.parent_path().filename();
    auto sub=rel.relative_path();
    if (!sub.empty()) {
        attempt(base/sub);
        attempt(base/"Originals"/sub);
    }
    attempt(base/"Originals");
    if (!leaf.empty() && leaf!="." && leaf!="..") {
        attempt(base/leaf/sub);
        attempt(base.parent_path()/leaf/sub);
    }
    for (const auto& mount:mounts) {
        if (!leaf.empty()) attempt(mount/leaf/sub);
        if (r.compare(0,9,"/Volumes/")==0) {
            auto tail=r.find('/',9);
            if (tail!=string::npos) attempt(mount/fs::u8path(r.substr(tail+1)).relative_path()/sub);
        }
    }
    if (ambiguous || candidate.empty()) return {};
    moved=true;
    return candidate;
}

struct Reader {
    const fs::path base;
    const Supported& supported;
    const std::vector<fs::path>& mounts;
    Catalog result;
    std::unordered_map<int64_t,string> byId;
    std::unordered_set<string> seen,missing;
    void add(int64_t id,string root,string rel,string name,int64_t stars,int color,bool favorite,bool c1) {
        if (name.empty() || !normalize(name) || name.find('/')!=string::npos ||
            !normalize(root) || !normalize(rel) || (!c1 && root.empty())) { ++result.offline; return; }
        auto filename=fs::u8path(name);
        auto ext=filename.extension().u8string();
        if (ext.size()<2) return;
        ext.erase(0,1);
        for (auto& c:ext) c=char(std::tolower(static_cast<unsigned char>(c)));
        if (!supported(ext)) return;
        bool moved=false;
        auto path=locate(base,mounts,root,rel,filename,c1,moved);
        if (path.empty()) {
            if (missing.insert(root+'\0'+rel+'\0'+name).second) ++result.offline;
            return;
        }
        Photo p;
        p.path=path.u8string();
        byId[id]=p.path;
        if (!seen.insert(p.path).second) return;
        p.filename=std::move(name);
        p.folder=path.parent_path().u8string();
        p.ext=std::move(ext);
        p.rating=int(std::clamp<int64_t>(stars,0,5));
        p.colorTag=color;
        p.favorite=favorite;
        result.entries.push_back(std::move(p));
        if (moved) ++result.relocated;
    }
    void albums(sqlite3* db,const char* statement) {
        Query q(db,statement);
        std::map<string,std::set<string>> groups;
        while (q.next()) {
            auto item=byId.find(q.number(1));
            auto name=q.text();
            if (item!=byId.end() && !name.empty() && name.find('\0')==string::npos)
                groups[name].insert(item->second);
        }
        for (const auto& item:groups)
            result.collections.push_back({item.first,{item.second.begin(),item.second.end()},{}});
    }
    void lightroom(sqlite3* db,const Columns& images) {
        result.kind="Lightroom Classic";
        require(!columns(db,"AgLibraryFile").empty() && !columns(db,"AgLibraryFolder").empty() &&
                !columns(db,"AgLibraryRootFolder").empty(),"Unsupported Lightroom file layout");
        auto select="SELECT i.id_local,r.absolutePath,f.pathFromRoot,a.baseName,a.extension,"+
            option(images,"RATING","i.rating")+","+option(images,"COLORLABELS","i.colorLabels","''")+","+
            option(images,"PICK","i.pick")+
            " FROM Adobe_images i JOIN AgLibraryFile a ON i.rootFile=a.id_local "
            "JOIN AgLibraryFolder f ON a.folder=f.id_local JOIN AgLibraryRootFolder r ON f.rootFolder=r.id_local";
        Query q(db,select.c_str());
        while (q.next()) {
            auto stem=q.text(3),ext=q.text(4);
            if (!stem.empty() && !ext.empty())
                add(q.number(),q.text(1),q.text(2),stem+"."+ext,q.number(5),lrColor(q.text(6)),q.real(7)>=.5,false);
        }
        if (columns(db,"AgLibraryCollection").count("NAME") && columns(db,"AgLibraryCollectionImage").count("IMAGE"))
            albums(db,"SELECT c.name,i.image FROM AgLibraryCollection c JOIN AgLibraryCollectionImage i ON c.id_local=i.collection");
    }
    void captureOne(sqlite3* db,const Columns& images,const Columns& locations) {
        result.kind="Capture One";
        auto fk=option(images,"ZIMAGELOCATION","i.ZIMAGELOCATION",images.count("ZPATHLOCATION")?"i.ZPATHLOCATION":"");
        auto file=option(images,"ZIMAGEFILENAME","i.ZIMAGEFILENAME",images.count("ZDISPLAYNAME")?"i.ZDISPLAYNAME":"");
        require(!fk.empty() && !file.empty(),"Unsupported Capture One image schema");
        auto win=option(locations,"ZWINROOT","NULLIF(p.ZWINROOT,'')","NULL");
        auto mac=option(locations,"ZMACROOT","NULLIF(p.ZMACROOT,'')","NULL");
        auto root=option(locations,"ZROOT","NULLIF(p.ZROOT,'')","NULL");
#ifdef _WIN32
        auto roots="COALESCE("+win+","+root+","+mac+",'')";
#else
        auto roots="COALESCE("+mac+","+root+","+win+",'')";
#endif
        auto select="SELECT i.Z_PK,"+file+","+roots+","+option(locations,"ZRELATIVEPATH","p.ZRELATIVEPATH","''")+
            " FROM ZIMAGE i LEFT JOIN ZPATHLOCATION p ON "+fk+"=p.Z_PK";
        auto variants=columns(db,"ZVARIANT");
        std::unordered_map<int64_t,std::pair<int64_t,int>> meta;
        if (variants.count("ZIMAGE") && (variants.count("ZRATING") || variants.count("ZCOLORTAGINDEX"))) {
            auto sql="SELECT ZIMAGE,MAX("+option(variants,"ZRATING","ZRATING")+"),MAX("+
                option(variants,"ZCOLORTAGINDEX","ZCOLORTAGINDEX")+") FROM ZVARIANT GROUP BY ZIMAGE";
            Query v(db,sql.c_str());
            while (v.next()) meta[v.number()]={v.number(1),c1Color(v.number(2))};
        }
        Query q(db,select.c_str());
        while (q.next()) {
            auto id=q.number();
            auto value=meta[id];
            add(id,q.text(2),q.text(3),q.text(1),value.first,value.second,value.first>=4,true);
        }
        auto links=columns(db,"ZCOLLECTIONIMAGE");
        if (columns(db,"ZCOLLECTION").count("ZNAME") && links.count("ZIMAGE") && links.count("ZCOLLECTION"))
            albums(db,"SELECT c.ZNAME,i.ZIMAGE FROM ZCOLLECTION c JOIN ZCOLLECTIONIMAGE i ON c.Z_PK=i.ZCOLLECTION");
    }
};
} // namespace

Catalog inspect(const fs::path& database,const Supported& supported,const std::vector<fs::path>& mounts) {
    require(database.is_absolute() && supported,"Select an external catalog file");
    Copy copy;
    copy.load(database);
    Reader reader{database.parent_path(),supported,mounts,{},{},{},{}};
    reader.result.name=database.stem().u8string();
    auto db=copy.db;
    auto lr=columns(db,"Adobe_images");
    if (!lr.empty()) reader.lightroom(db,lr);
    else {
        auto c1=columns(db,"ZIMAGE"),locations=columns(db,"ZPATHLOCATION");
        require(!c1.empty() && !locations.empty(),"Unrecognized Lightroom or Capture One catalog");
        reader.captureOne(db,c1,locations);
    }
    return std::move(reader.result);
}
} // namespace koma::catalog::external
