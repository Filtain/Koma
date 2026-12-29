#include "koma_catalog_store.hpp"
#include "sqlite.hpp"
#include "koma_xmp.hpp"
#include "koma_external.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdlib>
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace koma::catalog;
using namespace koma::catalog::sql;
namespace fs = std::filesystem;
#define CHECK(cond) do { if (!(cond)) throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) + ": " #cond); } while(false)

namespace {
struct Temporary {
    fs::path dir = fs::temp_directory_path() / ("koma catalog " + Store::newId());
    Temporary() { CHECK(fs::create_directory(dir)); }
    ~Temporary() { std::error_code ec; fs::remove_all(dir,ec); }
};
void sidecars(const fs::path& dir) {
    auto src=dir/fs::u8path(u8"花 001.dng"),side=src;
    side.replace_extension(".XMP");
    auto put=[](const fs::path& file,const std::string& bytes) {
        std::ofstream out(file,std::ios::binary); out<<bytes; CHECK(out.good());
    };
    auto get=[](const fs::path& file) {
        std::ifstream in(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    put(src,"ORIGINAL");
    xmp::Data data;
    CHECK(!xmp::read(src.u8string(),data));
    data.rating=5; data.favorite=1; data.colorTag=5; data.version=9;
    data.recipe="Koma & Test"; data.film="P400";
    for(const std::string invalid:{"","<rdf:Description","<empty/>","<root/><other/>"}) {
        put(side,invalid);
        CHECK(!xmp::read(src.u8string(),data));
        CHECK(!xmp::write(src.u8string(),data));
        CHECK(get(side)==invalid);
    }
    const std::string before=R"xml(<?xpacket begin=""?>
<rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#"
 xmlns:xap="http://ns.adobe.com/xap/1.0/" xmlns:crs="http://ns.adobe.com/camera-raw-settings/1.0/">
<rdf:Description xap:Rating="-1" xap:CreatorTool="Lightroom" crs:Temperature="5600">
<xap:Label>Red</xap:Label><crs:Rating>7</crs:Rating></rdf:Description>
<rdf:Description xap:Rating="1"><rdf:li>Street</rdf:li></rdf:Description>
</rdf:RDF><?xpacket end="w"?>)xml";
    put(side,before);
    xmp::Data found;
    CHECK(xmp::read(src.u8string(),found) && found.rejected && found.rating==0 && found.colorTag==1);
    std::string path;
    CHECK(xmp::write(src.u8string(),data,&path) && fs::equivalent(fs::u8path(path),side));
    CHECK(xmp::read(src.u8string(),found) && found.favorite==1 && found.rating==5 && found.colorTag==5);
    CHECK(found.recipe==data.recipe && found.film==data.film && found.version==9);
    auto result=get(side);
    for(auto item:{"Lightroom","5600","<crs:Rating>7</crs:Rating>","<rdf:li>Street</rdf:li>","xpacket end"})
        CHECK(result.find(item)!=std::string::npos);
    CHECK(result.find("xap:Rating")==std::string::npos && result.find("xap:Label")==std::string::npos);
    CHECK(xmp::write(src.u8string(),data));
    int copies=0;
    for(const auto& f:fs::recursive_directory_iterator(dir/".koma-xmp-backups"))
        if(f.is_regular_file()) { CHECK(get(f.path())==before); ++copies; }
    CHECK(copies==1 && get(src)=="ORIGINAL");
    auto other=dir/"new.jpg"; put(other,"PHOTO");
    CHECK(xmp::write(other.u8string(),data) && xmp::read(other.u8string(),found) && found.rating==5);
    CHECK(get(other)=="PHOTO" && !xmp::write((dir/"new.xmp").u8string(),data));
    CHECK(!xmp::write((dir/"absent.jpg").u8string(),data));
#ifndef _WIN32
    auto linked=dir/"link.jpg"; put(linked,"PIC");
    fs::create_symlink(side,dir/"link.xmp");
    CHECK(!xmp::write(linked.u8string(),data) && get(side)==result);
#endif
}
struct Connection {
    sqlite3* db=nullptr;
    explicit Connection(const std::string& path) { sql::open(db,path,SQLITE_OPEN_READWRITE); }
    ~Connection() { sqlite3_close_v2(db); }
};
void testLibrary(const fs::path& folder) {
    Store lib;
    CHECK(lib.open((folder/"library.sqlite").u8string()));
    Store contender;
    CHECK(!contender.open((folder/"."/"library.sqlite").u8string()) && !contender.connection());
    Photo a;
    a.path=u8"C:\\Album\\暗房.jpg"; a.folder="C:\\Album"; a.filename=u8"暗房.jpg"; a.ext="jpg";
    a.width=128; a.height=74; a.camera="Camera"; a.lens="24-70"; a.focalMm=35.3; a.aperture=2.8; a.iso=1600;
    auto b=a; b.path="/Pictures/film.dng"; b.filename="film.dng"; b.folder="/Pictures"; b.ext="dng"; b.raw=true;
    auto bad=a; bad.path="../wrong";
    Ids ids;
    CHECK(!lib.importPhotos({a,bad},"batch0",ids) && ids.empty());
    CHECK(lib.idForPath(a.path).empty());
    CHECK(lib.importPhotos({a,b},"batch1",ids) && ids.size()==2);
    auto pid=ids.front();
    CHECK(pid==lib.idForPath(a.path));
    CHECK(!lib.updateMeta({pid,"invalid"},{4,1,true}));
    CHECK(lib.photo(pid)->rating==0);
    CHECK(lib.updateMeta(ids,{4,1,true}));
    CHECK(lib.updateMeta({pid},{9,{},false}));
    auto album=lib.createAlbum("proofs");
    CHECK(!album.empty() && !lib.membership({pid,"invalid"},album,true));
    Library view;
    Filter f;
    f.scope="album"; f.album=album;
    CHECK(lib.query(f,view) && view.photos.empty() && view.albums[0].count==0);
    CHECK(lib.membership(ids,album,true) && lib.membership(ids,album,true));
    f.search="24-70"; f.format="jpg"; f.minRating=5; f.minFocal=35; f.maxFocal=36; f.maxAperture=2.8;
    CHECK(lib.query(f,view) && view.photos.size()==1 && view.photos[0].id==pid);
    CHECK(view.albums.front().count==2 && view.favorites==1 && view.all==2);
    CHECK(view.folders.size()==2 && view.folders[1].name=="Album");
    for (auto invalid : {"[]","null","{","{\"renderVersion\":999}","{\"rawGray\":[1]}",
            "{\"renderVersion\":1,\"renderVersion\":2}","{\"grading\":false}",
            "{\"userExposureEv\":1e555}","{\"recipeId\":\"..\\\\file\"}"}) {
        CHECK(lib.submit({pid,{},invalid,"bad"})==Save::rejected && !lib.pending() && lib.history(pid).empty());
    }
    CHECK(lib.submit({pid,{},R"({"renderVersion":9,"formatMm":65})","film"})==Save::committed);
    Ids again;
    CHECK(lib.importPhotos({a},"batch2",again) && again.front()==pid);
    CHECK(lib.query({},view) && view.recent==1 && view.edited==1 && view.all==2);
    CHECK(lib.photo(pid)->formatMm==65 && lib.photo(pid)->rating==5 && lib.photo(pid)->colorTag==1);
    auto replacement=a; replacement.path="/Pictures/relocated.jpg"; replacement.width++;
    CHECK(!lib.relink(*lib.photo(pid),replacement));
    replacement.width--; replacement.filename="relocated.jpg"; replacement.folder="/Pictures";
    CHECK(lib.relink(*lib.photo(pid),replacement));
    CHECK(lib.idForPath(a.path).empty() && lib.idForPath(replacement.path)==pid);
    CHECK(lib.history(pid).size()==1 && lib.photo(pid)->edited);
    CHECK(lib.membership({pid},album,false) && lib.deleteAlbum(album));
    CHECK(!lib.removePhotos({pid,"invalid"}) && lib.photo(pid).has_value());
    CHECK(lib.removePhotos({pid}) && !lib.photo(pid) && lib.history(pid).empty());
    lib.close();
    CHECK(contender.open((folder/"library.sqlite").u8string()));
    std::cout << "PASS single catalog owner, import rollback, reimport, EXIF filters, metadata, albums, relink, removal\n";
}

void testExternal(const fs::path& folder) {
    auto support=[](auto& type){return type=="jpg" || type=="dng";};
    auto external=folder/"External.lrcat",raw=folder/"Photos";
    CHECK(fs::create_directory(raw));
    std::ofstream(raw/"Test.jpg")<<"PHOTO";
    std::ofstream(raw/"Test2.dng")<<"PHOTO2";
    std::ofstream(external).close();
    std::string name=external.u8string();
    Connection lr(name);
    exec(lr.db,R"(
        CREATE TABLE AgLibraryRootFolder(id_local INTEGER PRIMARY KEY,absolutePath TEXT);
        CREATE TABLE AgLibraryFolder(id_local INTEGER PRIMARY KEY,rootFolder INTEGER,pathFromRoot TEXT);
        CREATE TABLE AgLibraryFile(id_local INTEGER PRIMARY KEY,folder INTEGER,baseName TEXT,extension TEXT);
        CREATE TABLE Adobe_images(id_local INTEGER PRIMARY KEY,rootFile INTEGER,rating REAL,colorLabels TEXT,pick REAL);
        CREATE TABLE AgLibraryCollection(id_local INTEGER PRIMARY KEY,name TEXT);
        CREATE TABLE AgLibraryCollectionImage(collection INTEGER,image INTEGER);
        INSERT INTO AgLibraryFolder VALUES(1,1,''),(2,2,''),(3,3,'');
        INSERT INTO AgLibraryFile VALUES(1,1,'Test','jpg'),(2,2,'Test2','dng'),(3,1,'offline','jpg'),
            (4,1,'../Test','jpg'),(5,3,'Test','jpg');
        INSERT INTO Adobe_images VALUES(1,1,2,'Red',1),(2,2,4,'Blue',0),(3,3,2,'Green',0),(4,4,5,'',1),(5,5,5,'',1);
        INSERT INTO AgLibraryCollection VALUES(1,'Proofs');
        INSERT INTO AgLibraryCollectionImage VALUES(1,1),(1,2),(1,3),(1,2);
    )");
    Query(lr.db,"INSERT INTO AgLibraryRootFolder VALUES(1,?)").bind(1,raw.u8string()).write();
    exec(lr.db,"INSERT INTO AgLibraryRootFolder VALUES(2,'/Volumes/OldDisk/Photos'),(3,'//offline.invalid/Photos');"
               "PRAGMA journal_mode=WAL;PRAGMA wal_autocheckpoint=0;UPDATE Adobe_images SET rating=5 WHERE id_local=1;");
    auto read=[](const fs::path& file) {
        std::ifstream in(file,std::ios::binary); CHECK(in.good());
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    fs::path wal=external; wal+="-wal";
    auto before=read(external),walBefore=read(wal);
    auto data=koma::catalog::external::inspect(external,support);
    CHECK(before==read(external) && walBefore==read(wal));
    CHECK(data.entries.size()==2 && data.offline==3 && data.relocated==1);
    CHECK(data.entries[0].rating==5 && data.entries[0].colorTag==1 && data.entries[0].favorite);
    CHECK(data.collections.size()==1 && data.collections[0].paths.size()==2);
    Store lib;
    CHECK(lib.open((folder/"external-target.sqlite").u8string()));
    Ids ids; size_t count=99;
    auto db=lib.connection();
    exec(db,"CREATE TEMP TRIGGER fail_import BEFORE INSERT ON album_photos BEGIN SELECT RAISE(ABORT,'test'); END;");
    CHECK(!lib.importPhotos(data.entries,"import",ids,data.collections,&count));
    CHECK(ids.empty() && count==0 && !Query(db,"SELECT 1 FROM photos").next() && !Query(db,"SELECT 1 FROM albums").next());
    CHECK(!Query(db,"SELECT 1 FROM koma_meta WHERE key LIKE 'external-album:%'").next());
    exec(db,"DROP TRIGGER fail_import");
    CHECK(lib.importPhotos(data.entries,"import",ids,data.collections,&count));
    CHECK(count==1 && ids.size()==2 && lib.photo(ids.front())->favorite);
    CHECK(lib.updateMeta(ids,{0,0,false}));
    CHECK(lib.importPhotos(data.entries,"again",ids,data.collections,&count));
    CHECK(!count && !lib.photo(ids.front())->favorite && lib.photo(ids.front())->rating==0 &&
          lib.photo(ids.front())->colorTag==0 && Query(db,"SELECT count(*) FROM album_photos").scalar()==2);
    auto damaged=folder/"damaged.lrcat"; fs::copy_file(external,damaged);
    auto cutWal=damaged; cutWal+="-wal";
    std::ofstream(cutWal,std::ios::binary)<<walBefore.substr(0,walBefore.size()-3);
    bool refused=false;
    try { koma::catalog::external::inspect(damaged,support); } catch (...) { refused=true; }
    CHECK(refused && read(damaged)==before && read(cutWal)==walBefore.substr(0,walBefore.size()-3));

    auto c1=folder/"Studio.cocatalogdb";
    std::ofstream(c1).close();
    fs::create_directory(folder/"Originals");
    std::ofstream(folder/"Originals"/"frame.jpg")<<"ORIGINAL";
    Connection co(c1.u8string());
    exec(co.db,"CREATE TABLE ZIMAGE(Z_PK INTEGER,ZIMAGELOCATION INTEGER,ZIMAGEFILENAME TEXT);"
               "CREATE TABLE ZPATHLOCATION(Z_PK INTEGER,ZWINROOT TEXT,ZRELATIVEPATH TEXT);"
               "CREATE TABLE ZVARIANT(ZIMAGE INTEGER,ZRATING INTEGER,ZCOLORTAGINDEX INTEGER);"
               "INSERT INTO ZIMAGE VALUES(1,1,'frame.jpg');INSERT INTO ZPATHLOCATION VALUES(1,'','');"
               "INSERT INTO ZVARIANT VALUES(1,2,0),(1,4,5);");
    auto studio=koma::catalog::external::inspect(c1,support);
    CHECK(studio.entries.size()==1 && studio.entries[0].rating==4 && studio.entries[0].colorTag==6);
    CHECK(studio.entries[0].favorite && !studio.relocated && !studio.offline);
    std::cout<<"PASS Lightroom WAL snapshot, Capture One, safe relocation and atomic album import\n";
}

void seed(sqlite3* db) {
    exec(db, "INSERT INTO photos(id,path,folder,filename,ext,imported_at) VALUES"
             " ('p','/no/one.jpg','/no','one.jpg','jpg',1), ('q','/no/two.jpg','/no','two.jpg','jpg',2);");
}
void testLogOwnership(const fs::path& folder) {
    auto path=(folder/"log-a.sqlite").u8string();
    auto other=(folder/"log-b.sqlite").u8string();
    auto lost=(folder/"lost.sqlite").u8string();
    Store a,b;
    CHECK(a.open(path) && b.open(other));
    seed(a.connection()); seed(b.connection());
    auto log=fs::u8path(path+".pending-"+a.id());
    auto wrong=fs::u8path(other+".pending-"+b.id());
    auto orphan=fs::u8path(lost+".pending-"+a.id());
    CHECK(a.submit({"p",{},"{\"renderVersion\":9}","local-owner"})==Save::committed);
    a.close(); b.close();
    fs::copy_file(log,wrong); fs::copy_file(log,orphan);
    CHECK(!b.open(other) && !b.connection() && fs::file_size(log)==fs::file_size(wrong));
    CHECK(!b.open(lost) && !fs::exists(fs::u8path(lost)) && fs::exists(orphan));
    CHECK(a.open(path) && a.revision("p")==1 && !a.pending());
    auto linked=(folder/"linked.sqlite").u8string();
    CHECK(b.open(linked));
    auto side=fs::u8path(linked+".pending-"+b.id());
    b.close();
    std::ofstream(side).close();
    {
        Connection unrelated(side.u8string());
        exec(unrelated.db,"CREATE TABLE unrelated(value);INSERT INTO unrelated VALUES(10)");
    }
    CHECK(!b.open(linked));
    {
        Connection unrelated(side.u8string());
        CHECK(!Query(unrelated.db,"SELECT 1 FROM sqlite_master WHERE name='pending'").next());
    }
    std::cout<<"PASS catalog-bound recovery log, missing primary and unrelated database protections\n";
}

void legacy(const std::string& path) {
    Store st;
    CHECK(st.open(path));
    seed(st.connection());
    exec(st.connection(),"DROP TABLE edit_history; DROP TABLE koma_meta; PRAGMA user_version=0;"
                         "ALTER TABLE photos DROP COLUMN shutter; ALTER TABLE photos DROP COLUMN aperture;"
                         "UPDATE photos SET edited=1,edit_json='{\"renderVersion\":8}' WHERE id='p';");
}
void migration(const fs::path& dir) {
    auto path=(dir/"legacy.sqlite").u8string();
    legacy(path);
    const auto clone=(dir/"restored-legacy.sqlite").u8string();
    Store::restoreCopy(path,clone);
    Store fork;
    CHECK(fork.open(clone) && fork.photo("p")->edited);
    fork.close();
    Store lib;
    {
        Connection blocker(path);
        exec(blocker.db,"BEGIN IMMEDIATE");
        CHECK(!lib.open(path) && !lib.connection());
        CHECK(Query(blocker.db,"PRAGMA user_version").scalar()==0);
        CHECK(Query(blocker.db,"SELECT count(*) FROM pragma_table_info('photos') WHERE name='shutter'").scalar()==0);
        exec(blocker.db,"ROLLBACK");
        // Force a late failure after the ALTERs. Even the first change must roll back.
        exec(blocker.db,"DROP INDEX idx_photos_iso; CREATE TABLE idx_photos_iso(id TEXT)");
        CHECK(!lib.open(path));
        CHECK(Query(blocker.db,"PRAGMA user_version").scalar()==0);
        CHECK(Query(blocker.db,"SELECT count(*) FROM pragma_table_info('photos') WHERE name='aperture'").scalar()==0);
        exec(blocker.db,"DROP TABLE idx_photos_iso");
    }
    CHECK(lib.open(path) && fs::exists(fs::u8path(lib.migrationBackup())));
    Connection before(lib.migrationBackup());
    CHECK(Query(before.db,"PRAGMA user_version").scalar()==0);
    CHECK(Query(before.db,"SELECT count(*) FROM photos").scalar()==2);
    CHECK(Query(before.db,"SELECT count(*) FROM pragma_table_info('photos') WHERE name='shutter'").scalar()==0);
    CHECK(Query(lib.connection(),"PRAGMA user_version").scalar()==schemaVersion);
    CHECK(Query(lib.connection(),"SELECT count(*) FROM photos WHERE shutter='' AND aperture=0").scalar()==2);
    CHECK(lib.submit({"p","","{\"renderVersion\":9}","upgraded"})==Save::committed);
    CHECK(lib.history("p").size()==2 && lib.history("p")[1].json=="{\"renderVersion\":8}");
    lib.close();
    CHECK(lib.open(path) && lib.migrationBackup().empty());
    exec(lib.connection(),"PRAGMA user_version=9876");
    lib.close();
    CHECK(!lib.open(path));
    Connection future(path);
    CHECK(Query(future.db,"PRAGMA user_version").scalar()==9876);
    { std::ofstream empty(dir/"empty"); }
    CHECK(!lib.open((dir/"empty").u8string()));
    auto damaged=(dir/"bad").u8string();
    std::ofstream(fs::u8path(damaged)) << "not a catalog";
    CHECK(!lib.open(damaged) && fs::file_size(fs::u8path(damaged))==13);
    std::cout << "PASS migration lock, transaction rollback, pre-upgrade snapshot, future and damaged catalogs\n";
}

void atomicSaves(const fs::path& dir) {
    auto path=(dir/"test.sqlite").u8string();
    Store lib;
    CHECK(lib.open(path));
    auto* db=lib.connection();
    seed(db);
    Change first{"p","v","{\"x\":1}","first"};
    exec(db,"CREATE TRIGGER reject_photo BEFORE UPDATE OF edit_json ON photos BEGIN SELECT RAISE(ABORT,'test'); END");
    CHECK(!lib.createCopy(first,"copy","primary","{}"));
    CHECK(Query(db,"SELECT count(*) FROM variants").scalar()==0);
    exec(db,"DROP TRIGGER reject_photo");
    CHECK(lib.createCopy(first,"copy","primary","{}"));
    CHECK(Query(db,"SELECT count(*) FROM variants").scalar()==2);
    CHECK(!lib.deleteCopy("q","v") && !lib.renameCopy("q","v","other"));
    CHECK(lib.submit({"q","v","{}","wrong"})==Save::rejected);
    CHECK(lib.submit({"p","","[1]","invalid"})==Save::rejected);
    CHECK(lib.submit({"p","","{","invalid"})==Save::rejected);
    CHECK(lib.submit({"p","v","{\"x\":2}","first"})==Save::rejected);
    CHECK(!lib.pending());
    auto matches=[&](const std::string& expected) {
        CHECK(Query(db,"SELECT edit_json FROM photos WHERE id='p'").string()==expected);
        CHECK(Query(db,"SELECT edit_json FROM variants WHERE id='v'").string()==expected);
    };
    exec(db,"CREATE TRIGGER reject_variant BEFORE UPDATE OF edit_json ON variants BEGIN SELECT RAISE(ABORT,'test'); END");
    Change next{"p","v","{\"x\":2}","second"};
    CHECK(lib.submit(next)==Save::pending && lib.pending() && lib.durable());
    CHECK(lib.pendingJson("p")==next.json && lib.pendingJson("p","v")==next.json);
    CHECK(!lib.retry() && !lib.backupTo((dir/"stale.sqlite").u8string()));
    matches(first.json);
    CHECK(lib.revision("p")==1);
    exec(db,"DROP TRIGGER reject_variant");
    CHECK(lib.retry() && !lib.pending());
    matches(next.json);
    CHECK(lib.submit(next)==Save::committed && lib.revision("p")==2);
    CHECK(!lib.batch({{"p","","{}","batch-a"},{"missing","","{}","batch-b"}}));
    matches(next.json);
    CHECK(lib.revision("p")==2);
    CHECK(lib.batch({{"p","","{\"x\":3}","batch-a"},{"q","","{}","batch-b"}}));
    auto copy=(dir/"copy.sqlite").u8string();
    CHECK(lib.backupTo(copy) && !lib.backupTo(copy));
    const auto daily=(dir/"auto").u8string();
    CHECK(lib.backupDaily(daily,"2026-12-27") && lib.backupDaily(daily,"2026-12-27"));
    CHECK(!lib.backupDaily(daily,"../x"));
    const auto automatic=dir/"auto"/"Auto-2026-12-27.sqlite";
    const auto clone=(dir/"fork.sqlite").u8string();
    auto before=fs::last_write_time(automatic);
    bool checked=false;
    Store::restoreCopy(automatic.u8string(),clone,[&](const auto&){checked=true;});
    Store fork;
    CHECK(checked && fork.open(clone) && fork.id()!=lib.id() && fork.revision("p")==lib.revision("p"));
    CHECK(!fork.backupDaily(daily,"2026-12-27"));
    CHECK(fs::last_write_time(automatic)==before);
    auto bad=(dir/"never-publish.sqlite").u8string();
    bool denied=false;
    try { Store::restoreCopy(copy,bad,[](const auto&){throw std::runtime_error("bad edit");}); }
    catch (...) { denied=true; }
    CHECK(denied && !fs::exists(fs::u8path(bad)));
    std::ofstream(dir/"auto"/"Auto-2026-12-28.sqlite")<<"damaged";
    CHECK(!lib.backupDaily(daily,"2026-12-28"));
    CHECK(fs::file_size(dir/"auto"/"Auto-2026-12-28.sqlite")==7);
    const auto partial=dir/"sidecar.sqlite";
    std::ofstream(dir/"sidecar.sqlite-wal")<<"old";
    CHECK(!lib.backupTo(partial.u8string()) && !fs::exists(partial));
    CHECK(!lib.backupTo(copy+char(0)+"ignored"));
    Store missing;
    CHECK(!missing.open(partial.u8string()) && !fs::exists(partial));
    CHECK(fs::file_size(dir/"sidecar.sqlite-wal")==3);
    const auto broken=dir/"broken.sqlite";
#ifndef _WIN32
    std::error_code symlinkError;
    fs::create_symlink(dir/"never-create.sqlite",broken,symlinkError);
    if (!symlinkError) {
        CHECK(!lib.backupTo(broken.u8string()) && !fs::exists(dir/"never-create.sqlite"));
    }
#endif
    for (const auto& entry:fs::directory_iterator(dir))
        CHECK(entry.path().filename().u8string().find(".koma-backup-")!=0);
    Store restored;
    CHECK(restored.open(copy) && restored.history("p").size()==3 && restored.revision("q")==1);
    std::cout << "PASS virtual copy and batch rollback, request ownership, retry, history, backup and restore\n";
}

void recovery(const fs::path& dir) {
    auto path=(dir/"crash.sqlite").u8string();
    Store lib;
    CHECK(lib.open(path));
    seed(lib.connection());
    CHECK(lib.createCopy({"p","A","{}","start"},"A","",""));
    CHECK(lib.createCopy({"p","B","{}","next"},"B","",""));
    exec(lib.connection(),"CREATE TRIGGER fail_writes BEFORE UPDATE OF edit_json ON variants BEGIN SELECT RAISE(ABORT,'failed'); END");
    lib.close();
    auto edits=[&]{
        Store child;
        CHECK(child.open(path));
        CHECK(child.submit({"p","A","{\"x\":10}","reqA"})==Save::pending);
        CHECK(child.submit({"p","B","{\"x\":20}","reqB"})==Save::pending);
        CHECK(child.submit({"p","A","{\"x\":30}","reqC"})==Save::pending);
        CHECK(child.pendingJson("p","B")=="{\"x\":20}" && child.durable());
#ifndef _WIN32
        std::_Exit(0); // skip destructors to simulate a killed writer
#endif
    };
#ifndef _WIN32
    auto pid=fork();
    CHECK(pid>=0);
    if (!pid) { try { edits(); } catch (...) { std::_Exit(2); } }
    int status=-1;
    CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
#else
    edits();
#endif
    {
        Connection fix(path);
        exec(fix.db,"DROP TRIGGER fail_writes");
    }
    CHECK(lib.open(path) && lib.recovered()==3 && !lib.pending());
    CHECK(Query(lib.connection(),"SELECT edit_json FROM variants WHERE id='A'").string()=="{\"x\":30}");
    CHECK(Query(lib.connection(),"SELECT edit_json FROM variants WHERE id='B'").string()=="{\"x\":20}");
    CHECK(Query(lib.connection(),"SELECT edit_json FROM photos WHERE id='p'").string()=="{\"x\":30}");
    CHECK(lib.revision("p")==5 && lib.activeCopy("p")=="A");
    auto id=Query(lib.connection(),"SELECT value FROM koma_meta WHERE key='catalog_id'").string();
    lib.close();
    {
        // Recreate a crash between catalog COMMIT and cleanup of the recovery row.
        Connection log(path+".pending-"+id);
        exec(log.db,"INSERT INTO pending(request,photo,variant,edit_json,parent)"
                    " VALUES('reqB','p','B','{\"x\":20}','reqA')");
    }
    CHECK(lib.open(path) && !lib.pending() && lib.revision("p")==5);
    CHECK(Query(lib.connection(),"SELECT edit_json FROM photos WHERE id='p'").string()=="{\"x\":30}");
    {
        Connection lock(path);
        exec(lock.db,"BEGIN IMMEDIATE");
        CHECK(lib.submit({"p","","{\"x\":40}","busy"})==Save::pending && lib.durable());
        exec(lock.db,"ROLLBACK");
        CHECK(lib.retry() && lib.revision("p")==6);
    }
    exec(lib.connection(),"PRAGMA max_page_count=1");
    auto big="{\"x\":\""+std::string(500000,'x')+"\"}";
    CHECK(lib.submit({"p","A",big,"full"})==Save::pending && lib.durable());
    const auto pendingCopy=(dir/"missing-edits.sqlite").u8string();
    bool failed=false;
    try { Store::restoreCopy(path,pendingCopy); } catch (...) { failed=true; }
    CHECK(failed && !fs::exists(fs::u8path(pendingCopy)));
    CHECK(lib.revision("p")==6 && !lib.retry());
    exec(lib.connection(),"PRAGMA max_page_count=2147483646");
    CHECK(lib.retry() && lib.revision("p")==7);
    CHECK(lib.submit({"p","B",big,"same-settings"})==Save::committed);
    lib.close();
    CHECK(lib.open(path) && lib.activeCopy("p")=="B");
    CHECK(lib.batch({{"p","","{}","new-batch"}}));
    CHECK(Query(lib.connection(),"SELECT edit_json FROM variants WHERE id='B'").string()=="{}");
    CHECK(lib.deleteCopy("p","B") && lib.activeCopy("p")=="A");
    CHECK(Query(lib.connection(),"SELECT edit_json FROM photos WHERE id='p'").string()==big);
    std::cout << "PASS interrupted saves, ordered cross-copy recovery, duplicate replay, busy and full catalog\n";
}
}
int main() {
    try {
        Temporary tmp;
        sidecars(tmp.dir);
        testLibrary(tmp.dir);
        testExternal(tmp.dir);
        testLogOwnership(tmp.dir);
        migration(tmp.dir);
        atomicSaves(tmp.dir);
        recovery(tmp.dir);
    } catch(const std::exception& e) {
        std::cerr << "Failure: " << e.what() << '\n';
        return 1;
    }
}
