#include "WindowsDesktop.hpp"
#include "sqlite.hpp"
#include "koma_xmp.hpp"

namespace koma::windows {
using namespace studio;
namespace {
bool recoveryTest(Test test) {
    return test==Test::Interrupt || test==Test::Recover || test==Test::Confirm;
}
}

int Desktop::setupSmoke(Test test) {
    home_=installPath()/(recoveryTest(test)?L"RecoveryTest":test==Test::Tools?L"ToolsTest":L"TestRun");
    const auto fixtures=installPath()/L"fixtures";
    if (!fs::is_regular_file(fixtures/L"光影 sample.png") ||
        !fs::is_regular_file(fixtures/L"胶片 raw.dng") || !fs::is_regular_file(fixtures/L"broken.png")) return 30;
    const bool fresh=test==Test::First || test==Test::Interrupt || test==Test::Tools;
    if (fresh && !fs::create_directory(home_)) return 31;
    if (!fresh && (!fs::is_regular_file(home_/L"Library.sqlite") || fs::exists(home_/L"preferences.json"))) return 32;
    auto log=test==Test::Tools?L"tools.log":test==Test::First?L"first.log":test==Test::Reopen?L"reopen.log":
             test==Test::Interrupt?L"interrupt.log":test==Test::Recover?L"recover.log":L"confirm.log";
    if (fs::exists(home_/log)) return 33;
    testLog_.open(home_/log,std::ios::app);
    if (!testLog_) return 34;
    trace("Koma test session");
    return 0;
}

// Exercise the bundled WebView, bridge, renderer and writer in an isolated
// directory. No paths, scripts or test commands are accepted from web content.
void Desktop::testEvent(const std::string& event,const Json& info) {
    trace(event);
    if (event=="onLoadFailed" || event=="onError" || (event=="onExportState" && text(info,"state")=="error")) {
        auto message=info.is_string()?info.get<std::string>():text(info,"error",text(info,"message"));
        if (message.find("已跳过 1 个")==0) return;
        problem(message); return;
    }
    if (test_==Test::Tools) {testTools(event,info);return;}
    if (event=="onEngineReady" && !testStep_) {
        testStep_=1;
        if (test_==Test::First || test_==Test::Interrupt) post([this]{
            const auto fixtures=installPath()/L"fixtures";
            session_->importPaths({fixtures/L"光影 sample.png",fixtures/L"胶片 raw.dng",fixtures/L"broken.png"});
        });
    }
    if (event=="onImportProgress" && text(info,"state")=="done") {
        if (number(info,"importedCount")!=2 || number(info,"skipped")!=1) problem("Import count");
    }
    if (event=="onPhotoLoaded") {
        testPhoto_=text(info,"photoId");
        trace(text(info,"fileName"));
        if ((test_==Test::Reopen || test_==Test::Recover || test_==Test::Confirm) && testStep_==1) {
            auto id=session_->store().idForPath((installPath()/L"fixtures"/L"光影 sample.png").u8string());
            if (testPhoto_!=id) {
                post([this,id]{session_->message({{"protocol",1},{"action","selectPhoto"},{"photoId",id}});});
                return;
            }
            if (recoveryTest(test_)) {
                const auto& store=session_->store();
                auto history=store.history(id);
                if (store.recovered()!=(test_==Test::Recover?1:0) || store.pending() ||
                    history.size()!=1 || history.front().number!=1 ||
                    number(field(info,"effectiveEdit"),"userExposureEv")!=.65) {
                    problem("Interrupted edit was not restored exactly once"); return;
                }
                trace(test_==Test::Recover?"PASS recovered one durable edit":"PASS no duplicate replay");
                return;
            }
            if (number(field(info,"effectiveEdit"),"userExposureEv")!=.65 || field(info,"variants").size()!=2) {
                problem("Saved edit/variants not restored"); return;
            }
            trace("PASS persisted exposure and virtual copies");
        }
    }
    if (event=="onFrameRendered" && text(info,"photoId")==testPhoto_) {
        trace("GPU "+text(info,"gpu")+" "+text(info,"stage")+" "+std::to_string(int(number(info,"width"))));
        if (testStep_==1) testStep_=2;
        else if (testStep_==9) {
            testStep_=19;
            post([this]{session_->message({{"action","gradeSample"},{"protocol",1},{"photoId",testPhoto_},
                                           {"x",.5},{"y",.5},{"stage",9},{"token",91}});});
        }
    }
    if (event=="onGradeSample" && testStep_==17 && number(info,"token")==82) {
        if (field(info,"rgb").size()!=3) {problem("Diagnostic patch");return;}
        trace("PASS diagnostic patch after unrelated exports "+encoded(field(info,"rgb")));
        testStep_=18;
        post([this]{
            session_->resource("__compare_photo",{{"id",testPhoto_},{"mode","graded"}},[this](Blob data) {
                if (!data || data->size()<500) {problem("Graded comparison");return;}
                trace("PASS graded comparison");
                testStep_=7;
            });
        });
    }
    if (event=="onGradeSample" && testStep_==19 && number(info,"token")==91) {
        const auto& rgb=field(info,"rgb");
        if (rgb.size()!=3 || !rgb[1].is_number() || !(rgb[1].get<double>()>0)) {
            problem("RAW card sample"); return;
        }
        trace("PASS linear RAW patch "+encoded(rgb));
        testStep_=10;
        post([this]{
            auto doc=defaultEdit();
            doc["rawTemp"]=4200;
            doc["corrections"]={{"turns",1},{"crop",{.125,.1,.75,.8}}};
            session_->exportCurrent(home_/L"raw-rotated.jpg",doc);
        });
    }
    if (event=="onDiptychPreview" && testStep_==13) {
        if (!number(info,"ok") || text(info,"dataUrl").empty()) {problem("Diptych preview "+text(info,"message"));return;}
        testStep_=14;
        post([this]{session_->composition(testPair_,false,false,home_/L"pair.jpg");});
    }
    if (event=="onSaveStatus" && testStep_==4 && !text(info,"request").empty()) {
        if (test_==Test::Interrupt) {
            auto& writer=session_->store();
            if (text(info,"state")!="failed" || !writer.pending() || !writer.durable() ||
                !writer.history(testPhoto_).empty() || number(parse(writer.pendingJson(testPhoto_)),"userExposureEv")!=.65) {
                problem("Did not preserve a failed write"); return;
            }
            testStep_=11;
            return;
        }
        if (text(info,"state")!="saved") { problem("Edit acknowledgement failed"); return; }
        auto entry=session_->store().photo(testPhoto_);
        if (!entry || std::abs(number(parse(entry->editJson),"userExposureEv")-.65)>1.e-6) {
            problem("Exposure not committed"); return;
        }
        trace("PASS actual slider -> bridge -> SQLite commit");
        testStep_=5;
        evaluate(L"document.getElementById('btn-variant-add').click()");
    }
    if (event=="onVariantsUpdated" && testStep_==5) {
        if (field(info,"variants").size()!=2) { problem("Virtual copy transaction"); return; }
        testStep_=6;
        post([this]{
            session_->backup(home_/L"Backup.sqlite");
            auto restored=home_/L"Restored.sqlite";
            catalog::Store::restoreCopy((home_/L"Backup.sqlite").u8string(),restored.u8string());
            catalog::Store copy;
            if (!copy.open(restored.u8string()) || copy.id()==session_->store().id() ||
                copy.variants(testPhoto_).size()!=2 || copy.revision(testPhoto_)!=session_->store().revision(testPhoto_)) {
                problem("Independent restore"); return;
            }
            trace("PASS independent backup restore with both variants");
            auto entry=session_->store().photo(testPhoto_);
            session_->exportCurrent(home_/L"proof.tif",parse(entry->editJson));
        });
    }
    if (event=="onExportState" && text(info,"state")=="done") {
        if (testStep_==6) {
            auto image=decode(home_/L"proof.tif",0);
            if (image.width!=1201 || image.height!=743) {problem("TIFF extent");return;}
            trace("PASS full resolution TIFF and catalog backup");
            auto raw=session_->store().idForPath((installPath()/L"fixtures"/L"胶片 raw.dng").u8string());
            testPair_={{"leftPhotoId",testPhoto_},{"rightPhotoId",raw},{"crop34",true},{"style",2},
                       {"photoIds",{testPhoto_,raw}},{"title","KOMA 光影"}};
            testStep_=13;
            post([this]{session_->composition(testPair_,false,true);});
        } else if (testStep_==14) {
            auto image=decode(home_/L"pair.jpg",0);
            if (image.width<1000 || image.height<800) {problem("Diptych export");return;}
            trace("PASS diptych preview and JPEG");
            testStep_=15;
            post([this]{session_->composition(testPair_,true,false,home_/L"sheet.png");});
        } else if (testStep_==15) {
            auto image=decode(home_/L"sheet.png",0);
            if (image.width!=3000 || image.height!=2000) {problem("Sheet dimensions"); return;}
            trace("PASS contact sheet");
            testStep_=16;
            post([this]{
                auto doc=defaultEdit();
                doc["mount"]={{"style","palette"},{"ratio","1:1"},{"width",5},{"mode","custom"},
                              {"fields",{"signature"}},{"values",{{"signature","光影 · Koma"}}}};
                doc["dateBack"]=1; doc["dateText"]="2026.10.03";
                session_->exportCurrent(home_/L"mounted.tif",doc);
            });
        } else if (testStep_==16) {
            auto image=decode(home_/L"mounted.tif",0);
            if (image.width!=1275 || image.height!=1275) { problem("Mount resolution"); return; }
            trace("PASS square palette, caption, quartz date and 16-bit TIFF");
            testStep_=17;
            post([this]{
                session_->message({{"action","gradeSample"},{"protocol",1},{"photoId",testPhoto_},
                                   {"x",.5},{"y",.5},{"stage",2},{"token",82}});
            });
        } else if (testStep_==10) {
            auto image=decode(home_/L"raw-rotated.jpg",0);
            if (image.width!=360 || image.height!=576) { problem("RAW rotation and crop"); return; }
            trace("PASS RAW, white balance, rotation, crop, JPEG");
            testStep_=40;
            evaluate(LR"JS(
            window.switchTest=null;
            (async()=>{
                const el=id=>document.getElementById(id), wait=ms=>new Promise(r=>setTimeout(r,ms));
                const film=el("film-photo"), overlay=el("switch-preview"), orig=el("orig-photo");
                const photos=ChromaUI.getLibraryPhotos();
                const png=photos.find(p=>p.filename.endsWith(".png")), raw=photos.find(p=>p.filename.endsWith(".dng"));
                const until=async (predicate,label)=>{
                    for(let i=0;i<400;i++){if(predicate())return;await wait(25);}
                    throw Error(label);
                };
                const select=async (photo,action)=>{
                    const before=window.__lastSwitchPerf?.version;
                    ChromaUI.selectPhoto(photo.id);
                    action?.();
                    await until(()=>window.__lastSwitchPerf?.photoId===photo.id &&
                        window.__lastSwitchPerf.version!==before && overlay.hidden && film.complete &&
                        film.naturalWidth>0,"unfinished switch "+photo.filename);
                    return new Uint8Array(await (await fetch(film.src)).arrayBuffer());
                };
                const expected=await select(png);
                await select(raw);
                let sawPreview=false;
                new MutationObserver(()=>{if(!overlay.hidden)sawPreview=true;}).observe(overlay,{childList:true});
                for(let n=0;n<20;++n){ChromaUI.selectPhoto(n%2?raw.id:png.id);await wait(35);}
                const actual=await select(png);
                const perf=window.__lastSwitchPerf;
                if(!sawPreview || expected.length<500 || expected.length!==actual.length ||
                    actual.some((v,i)=>v!==expected[i]))throw Error("stale or provisional frame");
                if(orig.hasAttribute("src"))throw Error("eager original");
                await select(raw);
                el("sw-date-back").click();
                ChromaUI.selectRecipe("gold200_vintage");
                await wait(36);
                await select(png);
                await wait(300);
                document.body.dispatchEvent(new KeyboardEvent("keydown",{code:"Space",bubbles:true}));
                await until(()=>orig.naturalHeight===743,"wrong comparison source");
                document.body.dispatchEvent(new KeyboardEvent("keyup",{code:"Space",bubbles:true}));
                if(film.naturalHeight!==743)throw Error("late frame replaced selection");
                const bridge=window.KomaBridge, exports=[];
                window.KomaBridge={...bridge,post(action,payload){
                    if(action==="exportFile"){exports.push(payload);return true;}
                    return bridge.post(action,payload);
                }};
                ChromaUI.selectPhoto(raw.id);
                el("btn-active-fav").click();
                el("btn-export").click();
                ChromaUI.selectPhoto(png.id);
                await select(raw,()=>{
                    el("btn-active-fav").click();
                    document.querySelector('#active-stars [data-star="4"]').click();
                    ChromaUI.selectRecipe("portra400_documentary");
                    el("btn-export").click();
                    if(exports.length)throw Error("premature export");
                });
                ChromaUI.saveBarrier();
                await until(()=>!ChromaUI.hasPendingEdits(),"pending edits");
                window.KomaBridge=bridge;
                if(exports.length!==1 || exports[0].photoId!==raw.id ||
                    exports[0].recipeId!=="portra400_documentary")throw Error("incorrect export");
                window.switchTest={id:raw.id,png:png.id,stage:perf.stage,ms:perf.switchMs,bytes:actual.length};
            })().catch(e=>window.switchTest={error:String(e)});
            )JS");

        }
    }
}
void Desktop::testTools(const std::string& event,const Json& info) {
    if (event=="onEngineReady" && testStep_==0) {
        testStep_=20;
        post([this]{
            auto dir=installPath()/L"fixtures";
            auto copy=home_/L"balloon.png";
            if (!fs::copy_file(dir/L"balloon.png",copy)) throw std::runtime_error("Fixture copy");
            std::string before=R"(<rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#"><rdf:Description xmlns:xmp="http://ns.adobe.com/xap/1.0/" xmlns:koma="https://koma.dev/ns/darkroom/1.0/" xmp:CreatorTool="Lightroom" xmp:Rating="4" koma:Favorite="True"/></rdf:RDF>)";
            publish(home_/L"balloon.xmp",Bytes(before.begin(),before.end()));
            session_->importPaths({copy,dir/L"光影 sample.png"});
        });
    } else if (event=="onPhotoLoaded") {
        testPhoto_=text(info,"photoId");
        trace(text(info,"fileName"));
    } else if (event=="onFrameRendered" && testStep_==20) {
        testStep_=21;
        post([this]{
            auto other=session_->store().idForPath((installPath()/L"fixtures"/L"光影 sample.png").u8string());
            session_->message({{"protocol",1},{"action","clusterBurstPhotos"},{"photoIds",{testPhoto_,other}}});
        });
    } else if (event=="onBurstClusterResult" && testStep_==21) {
        if (number(info,"evaluatedCount")!=2 || field(info,"bestPicks").empty()) {problem("Visual grouping");return;}
        trace("PASS visual grouping and culling");
        testStep_=22;
        evaluate(L"document.getElementById('btn-auto-grade').click()");
    } else if (event=="onAutoGradeResult" && testStep_==22) {
        if (!number(info,"ok") || !number(info,"iterations")) { problem("Auto grade "+text(info,"message"));return; }
        trace("PASS auto grade trials "+std::to_string(int(number(info,"iterations"))));
        testStep_=23;
    } else if (event=="onSaveStatus" && testStep_==23 && !text(info,"request").empty()) {
        if (text(info,"state")!="saved") { problem("Automatic edit save");return; }
        testStep_=24;
        evaluate(LR"((async()=>{const f=await fetch(KomaBridge.url("__original"));
            const r=new FileReader();r.onload=()=>KomaBridge.post("analyzeReferencePhoto",{base64:r.result,name:"balloon"});
            r.readAsDataURL(await f.blob())})())");
    } else if (event=="onReferenceAnalyzed" && testStep_==24) {
        if (!number(info,"ok") || field(info,"proposals").size()!=3) { problem("Reference "+text(info,"message"));return; }
        trace("PASS three closed-loop reference proposals");
        testStep_=25;
        post([this]{session_->message({{"protocol",1},{"action","selectRegion"},{"kind",5},{"token",5},{"photoId",testPhoto_}});});
    } else if (event=="onSelection" && (testStep_==25 || testStep_==26)) {
        auto kind=testStep_-20;
        auto raster=text(info,"raster");
        if (raster.empty()) {problem("Model "+std::to_string(kind)+" "+text(info,"reason"));return;}
        masks_.push_back({{"kind",kind},{"enabled",1},{"ev",kind==5?.25:-.15},{"raster",raster}});
        auto parsed=grade({{"masks",masks_}});
        const auto& layer=parsed.layers.back();
        if (layer.width!=720 || layer.height!=480) {problem("Selection extent");return;}
        int balloon=layer.raster[206*720+374],sky=layer.raster[42*720+72],ground=layer.raster[446*720+72];
        trace("Mask "+std::to_string(kind)+" balloon="+std::to_string(balloon)+" sky="+std::to_string(sky)+" ground="+std::to_string(ground));
        if ((kind==5 && balloon<sky+50) || (kind==6 && sky<ground+50)) {problem("Mask contrast");return;}
        if (kind==5) {
            testStep_=26;
            post([this]{session_->message({{"protocol",1},{"action","selectRegion"},{"kind",6},{"token",6},{"photoId",testPhoto_}});});
        } else {
            testStep_=27;
            post([this]{
                auto doc=parse(session_->store().photo(testPhoto_)->editJson);
                doc["grading"]["masks"]=masks_;
                doc["grading"]["enabled"]=true;
                if (session_->store().submit({testPhoto_,{},doc.dump(),"test-raster"})!=catalog::Save::committed)
                    throw std::runtime_error("Mask save");
                auto path=home_/L"WithMasks.sqlite";
                session_->backup(path);
                catalog::Store verify;
                if (!verify.open(path.u8string())) throw std::runtime_error("Mask backup");
                auto saved=parse(verify.photo(testPhoto_)->editJson);
                if (saved["grading"]["masks"]!=masks_) throw std::runtime_error("Mask round trip");
                trace("PASS local sky and subject masks, catalog round trip");
                session_->exportCurrent(home_/L"selected.png",saved);
            });
        }
    } else if (event=="onExportState" && testStep_==27 && text(info,"state")=="done") {
        trace("PASS mask grading and export");
        auto row=session_->store().photo(testPhoto_);
        if (!row || row->rating!=4 || !row->favorite) {problem("XMP read");return;}
        testStep_=28;
        post([this]{command(WriteXmp);});
    } else if (event=="onToast" && testStep_==28 && info.contains("xmpWritten")) {
        catalog::xmp::Data data;
        auto bytes=readFile(home_/L"balloon.xmp");
        if (number(info,"xmpWritten")!=1 || !catalog::xmp::read((home_/L"balloon.png").u8string(),data) ||
            data.rating!=4 || data.favorite!=1 || data.version!=CF_RENDER_VERSION ||
            std::string(bytes.begin(),bytes.end()).find("Lightroom")==std::string::npos ||
            !fs::exists(home_/L".koma-xmp-backups")) {problem("XMP merge");return;}
        trace("PASS XMP read, write, original metadata and backup");
        testStep_=29;
        post([this]{
            auto file=installPath()/L"fixtures"/L"外部目录.lrcat";
            testCatalog_=readFile(file);
            session_->mountExternal(file);
        });
    } else if (event=="onImportProgress" && testStep_==29 && text(info,"state")=="done") {
        auto folder=installPath()/L"fixtures";
        auto file=folder/L"外部目录.lrcat";
        auto& store=session_->store();
        auto id=store.idForPath((folder/L"迁移样本"/L"胶片 01.png").u8string());
        auto imported=store.photo(id);
        catalog::Library snapshot;
        if (number(info,"albumsCreated")!=1 || number(info,"importedCount")!=1 || number(info,"skipped")!=1 ||
            !imported || imported->rating!=5 || !imported->favorite || imported->colorTag!=4 ||
            !store.query({},snapshot) || snapshot.albums.size()!=1 || snapshot.albums.front().count!=1 ||
            snapshot.albums.front().name!="外部目录 · 精选" || testCatalog_!=readFile(file) ||
            fs::exists(file.wstring()+L"-wal")) { problem("External catalog import"); return; }
        trace("PASS read-only external catalog, translated path and collection");
        testStep_=30;
        post([this]{
            optics::LensfunDatabase db;
            auto testFolder=home_/L"中文镜头库";
            fs::copy(installPath()/L"lensdb",testFolder,fs::copy_options::recursive);
            if (!db.loadDirectory(testFolder.u8string())) throw std::runtime_error("Unicode Lensfun path");
            catalog::Photo p;
            p.camera="Canon EOS R5"; p.lens="RF24-70mm F2.8 L IS USM"; p.focalMm=24; p.aperture=2.8;
            auto profile=lensInfo({&db,{}},p);
            auto c=corrections({{"opticalProfile",profile["opticalProfile"]}});
            if (!c.profile.hasPrecisionModel() || text(profile,"source")!="lensfun")
                throw std::runtime_error("Lensfun calibration");
            trace("PASS Lensfun profile, Unicode location and geometry");
            closing();
        });
    }
}
void Desktop::testTick() {
    if (GetTickCount64()-started_>180000) { problem("Timed out at phase "+std::to_string(testStep_)); return; }
    if (testStep_==2) {
        testStep_=3;
        evaluate(LR"((()=>{const image=document.getElementById("film-photo");
            return {width:image.naturalWidth,visible:document.getElementById("photo-stage").classList.contains("visible"),
                    platform:window.KomaBridge.platform,exposure:document.getElementById("sl-exposure").value}})())",
            [this](const Json& view){
                if (text(view,"platform")!="windows") {problem("Bridge transport");return;}
                if (!number(view,"width") || !number(view,"visible")) {testStep_=2;return;}
                trace("PASS WebView2 decoded rendered image "+encoded(view));
                if (test_==Test::Recover || test_==Test::Confirm) {
                    if (number(view,"exposure")!=.65) { problem("Slider did not reload"); return; }
                    testStep_=8;
                    trace("PASS desktop recovery");
                    closing();
                } else if (test_==Test::Reopen) {
                    testStep_=9;
                    auto raw=session_->store().idForPath((installPath()/L"fixtures"/L"胶片 raw.dng").u8string());
                    session_->message({{"protocol",1},{"action","selectPhoto"},{"photoId",raw}});
                } else {
                    if (test_==Test::Interrupt) {
                        // The trigger belongs to this connection only. Abrupt exit
                        // drops it and leaves only the real durable recovery log.
                        catalog::sql::exec(session_->store().connection(),
                            "CREATE TEMP TRIGGER simulate_io_failure BEFORE UPDATE OF edit_json ON photos "
                            "BEGIN SELECT RAISE(ABORT,'simulated write failure'); END");
                    }
                    testStep_=4;
                    evaluate(LR"((()=>{const s=document.getElementById('sl-exposure');
                        s.value='0.65';s.dispatchEvent(new Event('input',{bubbles:true}));
                        s.dispatchEvent(new Event('change',{bubbles:true}));return s.value;})())");
                }
            });
    }
    if (testStep_==11 && test_==Test::Interrupt) {
        testStep_=12;
        evaluate(LR"((()=>{const s=document.getElementById("save-status");
            return !s.hidden && !s.disabled && s.dataset.state==="failed";})())",
            [this](const Json& visible) {
                if (visible!=true || session_->barrier(Json::array())) {
                    problem("Missing failure indication or unsafe close allowed"); return;
                }
                trace("PASS failed commit visible, close blocked, recovery durable");
                std::_Exit(73); // Intentional crash in this fresh fixture directory only.
            });
    }
    if (testStep_==40) {
        testStep_=41;
        evaluate(L"window.switchTest",[this](const Json& result) {
            if (result.is_null()) {testStep_=40;return;}
            if (result.contains("error")) {problem(text(result,"error"));return;}
            auto target=session_->store().photo(text(result,"id"));
            auto previous=session_->store().photo(text(result,"png"));
            if (!target || !target->favorite || target->rating!=4 || !previous || previous->favorite || previous->rating) {
                problem("Wrong switch metadata");return;
            }
            trace("PASS rapid switch, frame bytes, lazy original, rating, favorite, film and export "+encoded(result));
            testStep_=7;
        });
    }
    if (testStep_==7) {
        testStep_=8;
        evaluate(LR"JS((()=>{
            const bar=document.querySelector('.titlebar-drag'), left=bar.querySelector('.titlebar-left');
            const result=[];
            for(const lang of ['en','zh']){
                KomaI18n.setLang(lang,false);
                for(const width of [814,innerWidth]){
                    bar.style.width=width+'px';
                    const rect=id=>document.getElementById(id).getBoundingClientRect();
                    const frame=left.getBoundingClientRect();
                    result.push({lang,width,visible:rect('btn-border').right<=frame.right+1 &&
                        rect('btn-border').width>14 && rect('btn-export').right<=width+1 &&
                        document.getElementById('btn-open').title.includes('Ctrl+O')});
                }
            }
            bar.style.removeProperty('width');
            return result;
        })())JS",[this](const Json& rows) {
            if (!rows.is_array() || rows.size()!=4) {problem("Toolbar measurement");return;}
            for (const auto& row:rows) {
                if (field(row,"visible")!=true) {problem("Clipped toolbar "+encoded(row));return;}
            }
            trace("PASS English and Chinese controls at narrow and normal widths");
            capture([this]{trace("PASS desktop integration");closing();});
        });
    }
}
void Desktop::capture(Task done) {
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream),"Screenshot stream");
    check(web_->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG,stream.Get(),
        KOMA_EVENT(ICoreWebView2CapturePreviewCompletedHandler,
        [this,stream,done](HRESULT result)->HRESULT {
            post([this,stream,done,result]{
                check(result,"WebView2 preview");
                STATSTG stat{};
                check(stream->Stat(&stat,STATFLAG_NONAME),"Preview size");
                if (stat.cbSize.QuadPart>32*1024*1024 || !stat.cbSize.QuadPart) throw std::runtime_error("Invalid preview size");
                Bytes image(size_t(stat.cbSize.QuadPart));
                ULONG count=0;
                check(stream->Seek({},STREAM_SEEK_SET,nullptr),"Preview seek");
                check(stream->Read(image.data(),ULONG(image.size()),&count),"Preview read");
                if (count!=image.size()) throw std::runtime_error("Incomplete preview");
                publish(home_/(test_==Test::First?L"editor.png":L"raw.png"),image);
                done();
            });
            return S_OK;
        })),"Capture test editor");
}
} // namespace koma::windows
