#include "WindowsSession.hpp"
#include "koma_external.hpp"
#include <algorithm>
#include <unordered_set>

namespace koma::windows {
using namespace studio;

void Session::mountExternal(const Path& sourceFile) {
    if (sourceFile.empty()) return;
    if (busy() || !barrier(Json::array())) throw std::runtime_error("请先完成当前任务和保存");
    importing_=true;
    notify_("onToast",{{"message","正在读取外部目录的只读快照…"}});
    decode_.push([this,sourceFile] {
        try {
            auto inspected=catalog::external::inspect(sourceFile,[](const std::string& ext) {
                return supported(fs::u8path("photo."+ext));
            });
            post_([this,source=std::move(inspected)]() mutable {
                if (source.entries.empty()) {
                    importing_=false;
                    report("目录中没有可用的本地原片。离线或无法匹配 "+std::to_string(source.offline)+" 张。");
                    return;
                }
                if (!testing_) {
                    auto question=L"从 "+wide(source.kind)+L"「"+wide(source.name)+L"」导入 "+
                        std::to_wstring(source.entries.size())+L" 张原片引用及 "+
                        std::to_wstring(source.collections.size())+L" 个相册？\n\n重新定位 "+
                        std::to_wstring(source.relocated)+L" 张，离线跳过 "+std::to_wstring(source.offline)+
                        L" 张。将保留已有照片的评分、色标和收藏。来源目录与原片均保持不变。";
                    if (MessageBoxW(owner_,question.c_str(),L"Koma",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) {
                        importing_=false;
                        return;
                    }
                }
                notify_("onImportProgress",{{"state","scanning"}});
                decode_.push([this,data=std::move(source)]() mutable {
                    try {
                        Apartment com;
                        std::vector<catalog::Photo> rows;
                        std::unordered_set<std::string> ok;
                        size_t skipped=data.offline;
                        for (auto& p:data.entries) {
                            if (stopping_) return;
                            try {
                                auto row=inspect(fs::u8path(p.path));
                                row.rating=p.rating; row.colorTag=p.colorTag; row.favorite=p.favorite;
                                ok.insert(row.path);
                                rows.push_back(std::move(row));
                            } catch (const std::runtime_error&) { ++skipped; }
                        }
                        std::vector<catalog::ImportAlbum> albums;
                        for (auto& group:data.collections) {
                            auto& paths=group.paths;
                            paths.erase(std::remove_if(paths.begin(),paths.end(),
                                [&](const auto& p){return !ok.count(p);}),paths.end());
                            if (paths.empty()) continue;
                            group.name=data.name+" · "+group.name;
                            albums.push_back(std::move(group));
                        }
                        post_([this,rows=std::move(rows),albums=std::move(albums),skipped] {
                            importing_=false;
                            if (rows.empty()) { report("原片离线或无法解码，未写入图库。"); return; }
                            catalog::Ids ids;
                            size_t created=0;
                            if (!store().importPhotos(rows,catalog::Store::newId(),ids,albums,&created)) {
                                report("导入未提交，已回滚本次图库和相册变更。"+store().error());
                                return;
                            }
                            filter_={};
                            auto first=active_.empty()?ids.front():std::string{};
                            notify_("onImportProgress",{{"state","done"},{"importedCount",ids.size()},
                                {"albumsCreated",created},{"firstPhotoId",first},{"skipped",skipped}});
                            query(first);
                            if (!first.empty()) select(first,defaultEdit(number(preferences_,"direct")!=0));
                            notify_("onToast",{{"message","已导入 "+std::to_string(ids.size())+" 张照片，新建 "+
                                std::to_string(created)+" 个相册，跳过 "+std::to_string(skipped)+" 张"}});
                        });
                    } catch (...) {
                        post_([this]{importing_=false; report("无法读取目录中的原片，未写入图库。");});
                    }
                });
            });
        } catch (const std::exception& e) {
            post_([this,message=std::string(e.what())] {
                importing_=false;
                report("外部目录读取失败，请关闭来源应用后重试。"+message);
            });
        }
    });
}
} // namespace koma::windows
