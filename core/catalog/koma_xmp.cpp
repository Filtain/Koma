#include "koma_xmp.hpp"
#include "koma_catalog_store.hpp"
#include "../../vendor/pugixml/pugixml.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string_view>
#include <vector>
#include <stdexcept>
#include "koma_catalog_files.hpp"

namespace koma::catalog::xmp {
namespace fs=std::filesystem;
namespace {
using namespace pugi;
using std::string;
using std::string_view;
constexpr const char* rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#";
constexpr const char* adobe="http://ns.adobe.com/xap/1.0/";
constexpr const char* komaUri="https://koma.dev/ns/darkroom/1.0/";
constexpr const char* names[]={"","Red","Orange","Yellow","Green","Cyan","Blue","Purple"};
constexpr const char* local[]={"","红","橙","黄","绿","青","蓝","紫"};

void check(bool ok) { if (!ok) throw std::runtime_error("XMP update refused"); }

fs::path pathFor(const string& photo) {
    check(!photo.empty() && photo.find(char(0))==string::npos);
    auto p=fs::u8path(photo);
    check(p.is_absolute() && p.has_extension() && fs::is_regular_file(fs::symlink_status(p)));
    auto lower=p,upper=p;
    lower.replace_extension(".xmp"); upper.replace_extension(".XMP");
    const auto hasLower=fs::exists(lower),hasUpper=fs::exists(upper);
    check(!hasLower || !hasUpper || fs::equivalent(lower,upper));
    auto path=hasLower?lower:hasUpper?upper:lower;
    auto type=fs::symlink_status(path).type();
    check(type==fs::file_type::not_found || (type==fs::file_type::regular && !fs::equivalent(p,path)));
    return path;
}

string content(const fs::path& path) {
    auto n=fs::file_size(path);
    check(n && n<=16*1024*1024);
    std::ifstream in(path,std::ios::binary);
    string data(size_t(n),'\0');
    check(in.read(data.data(),std::streamsize(n)) && in.peek()==EOF);
    return data;
}
string lower(string value) {
    for (char& ch:value) if ((unsigned char)ch<128) ch=char(std::tolower((unsigned char)ch));
    return value;
}
int color(string label) {
    label=lower(label);
    for(int i=1;i<=7;++i)
        if (label==lower(names[i]) || label.find(local[i])!=string::npos) return i;
    return label=="magenta"?7:0;
}
string_view ns(xml_node context,const string& prefix) {
    const string name=prefix.empty()?"xmlns":"xmlns:"+prefix;
    for (auto n=context;n;n=n.parent()) {
        auto value=n.attribute(name.c_str());
        if (value) return value.value();
    }
    return {};
}
bool field(xml_node context,string_view name,string_view uri,string_view key) {
    auto colon=name.find(':');
    return colon!=string_view::npos && name.substr(colon+1)==key && ns(context,string(name.substr(0,colon)))==uri;
}

std::vector<xml_node> descriptions(xml_document& doc,const string& raw) {
    constexpr auto options=parse_full|parse_ws_pcdata;
    check(bool(doc.load_buffer(raw.data(),raw.size(),options,encoding_auto)));
    xml_node root;
    for (auto child:doc.children()) {
        check(child.type()!=node_doctype);
        if (child.type()==node_element) { check(!root); root=child; }
    }
    check(bool(root));
    xml_node graph;
    if (field(root,root.name(),rdf,"RDF")) graph=root;
    else for (auto child:root.children())
        if (field(child,child.name(),rdf,"RDF")) { check(!graph); graph=child; }
    std::vector<xml_node> rows;
    for (auto child:graph.children())
        if (field(child,child.name(),rdf,"Description")) rows.push_back(child);
    check(!rows.empty());
    return rows;
}
string value(const std::vector<xml_node>& rows,const char* uri,const char* key) {
    for (auto row:rows) {
        for (auto a:row.attributes()) if (field(row,a.name(),uri,key)) return a.value();
        for (auto n:row.children()) if (field(n,n.name(),uri,key)) return n.child_value();
    }
    return {};
}
void set(std::vector<xml_node>& rows,const char* prefix,const char* uri,const char* key,const string& text) {
    check(text.find(char(0))==string::npos && text.size()<=4096);
    for (auto row:rows) {
        for (auto a=row.first_attribute();a;) {
            auto next=a.next_attribute();
            if (field(row,a.name(),uri,key)) check(row.remove_attribute(a));
            a=next;
        }
        for (auto n=row.first_child();n;) {
            auto next=n.next_sibling();
            if (field(n,n.name(),uri,key)) check(row.remove_child(n));
            n=next;
        }
    }
    if (text.empty()) return;
    auto first=rows.front();
    auto existing=ns(first,prefix);
    check(existing.empty() || existing==uri);
    if (existing.empty()) check(first.append_attribute(("xmlns:"+string(prefix)).c_str()).set_value(uri));
    check(first.append_attribute((string(prefix)+":"+key).c_str()).set_value(text.c_str()));
}

void syncFile(const fs::path& path,const string& text) {
    std::ofstream out(path,std::ios::binary);
    check(bool(out.write(text.data(),std::streamsize(text.size()))));
    out.close();
    check(!out.fail());
    files::sync(path);
}

struct Stage {
    fs::path dir, next;
    explicit Stage(const fs::path& parent)
        : dir(parent/(".koma-xmp-"+Store::newId())),next(dir/"next.xmp") {
        check(fs::create_directory(dir));
    }
    ~Stage() {
        std::error_code ec;
        fs::remove(next,ec);
        fs::remove(dir,ec);
    }
};
void publish(const fs::path& path,const string& original,const string& updated) {
    if (original==updated) return;
    Stage stage(path.parent_path());
    syncFile(stage.next,updated);
    check(content(stage.next)==updated);
    bool replace=!original.empty();
    if (replace) {
        auto backups=path.parent_path()/".koma-xmp-backups";
        fs::create_directory(backups);
        check(fs::symlink_status(backups).type()==fs::file_type::directory);
        auto version=backups/Store::newId();
        check(fs::create_directory(version));
        auto backup=version/path.filename();
        syncFile(backup,original);
        check(content(backup)==original);
        check(fs::symlink_status(path).type()==fs::file_type::regular && content(path)==original);
    }
    files::publish(stage.next,path,replace);
}
constexpr char emptyPacket[]=
    "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"
    "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
    "<rdf:Description rdf:about=\"\" xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\" "
    "xmp:CreatorTool=\"Koma\"/></rdf:RDF></x:xmpmeta>";
} // namespace

bool read(const string& photo,Data& values) noexcept {
    try {
        xml_document doc;
        auto rows=descriptions(doc,content(pathFor(photo)));
        Data result;
        auto rating=value(rows,adobe,"Rating");
        if (rating=="-1") { result.rejected=true; result.rating=0; }
        else if (rating.size()==1 && rating[0]>='0' && rating[0]<='5') result.rating=rating[0]-'0';
        auto label=value(rows,adobe,"Label");
        if (!label.empty()) result.colorTag=color(label);
        auto favorite=lower(value(rows,komaUri,"Favorite"));
        if (favorite=="1" || favorite=="true") result.favorite=1;
        else if (favorite=="0" || favorite=="false") result.favorite=0;
        result.recipe=value(rows,komaUri,"RecipeId");
        result.film=value(rows,komaUri,"FilmCode");
        auto version=value(rows,komaUri,"RenderVersion");
        if (!version.empty() && version.size()<9 && version.find_first_not_of("0123456789")==string::npos)
            result.version=std::stoi(version);
        values=std::move(result);
        return true;
    } catch (...) { return false; }
}

bool write(const string& photo,const Data& values,string* output) noexcept {
    try {
        auto path=pathFor(photo);
        auto original=fs::exists(path)?content(path):string{};
        xml_document doc;
        auto rows=descriptions(doc,original.empty()?emptyPacket:original);
        if (auto decl=doc.first_child();decl.type()==node_declaration && decl.attribute("encoding"))
            check(decl.attribute("encoding").set_value("UTF-8"));
        check(values.rating>=0 && values.rating<=5 && values.colorTag>=0 && values.colorTag<=7);
        check(values.favorite==0 || values.favorite==1);
        // Keep namespace declarations ahead of new attributes so repeated writes are stable.
        auto first=rows.front();
        if (ns(first,"xmp").empty()) check(first.append_attribute("xmlns:xmp").set_value(adobe));
        if (ns(first,"koma").empty()) check(first.append_attribute("xmlns:koma").set_value(komaUri));
        set(rows,"xmp",adobe,"Rating",values.rejected?"-1":std::to_string(values.rating));
        set(rows,"xmp",adobe,"Label",names[values.colorTag]);
        set(rows,"koma",komaUri,"Favorite",values.favorite?"True":"False");
        set(rows,"koma",komaUri,"RecipeId",values.recipe);
        set(rows,"koma",komaUri,"FilmCode",values.film);
        set(rows,"koma",komaUri,"RenderVersion",std::to_string(values.version));
        std::ostringstream encoded;
        doc.save(encoded,"",format_raw|format_no_declaration,encoding_utf8);
        check(encoded.good() && encoded.tellp()<=16*1024*1024);
        auto bytes=encoded.str();
        xml_document verification;
        descriptions(verification,bytes);
        auto name=path.u8string();
        publish(path,original,bytes);
        if (output) output->swap(name);
        return true;
    } catch (...) { return false; }
}
} // namespace koma::catalog::xmp
