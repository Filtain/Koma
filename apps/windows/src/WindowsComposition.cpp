#include "WindowsComposition.hpp"
#include "koma_catalog.hpp"
#include <charconv>
#include <iomanip>
#include <sstream>

namespace koma::windows {
using namespace studio;
namespace {
std::string decimal(double x,int precision,bool fixed=false) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (fixed) out<<std::fixed;
    out<<std::setprecision(precision)<<x;
    return out.str();
}
struct LabelMask {
    HDC context=nullptr;
    HBITMAP image=nullptr;
    HFONT font=nullptr;
    HGDIOBJ oldBitmap=nullptr,oldFont=nullptr;
    uint8_t* data=nullptr;
    LabelMask(int width,int height,int size,const std::string& style,bool bold) {
        context=CreateCompatibleDC(nullptr);
        if (!context) return;
        BITMAPINFO format{};
        auto& d=format.bmiHeader;
        d.biSize=sizeof(d); d.biWidth=width; d.biHeight=-height;
        d.biPlanes=1; d.biBitCount=32; d.biCompression=BI_RGB;
        image=CreateDIBSection(context,&format,DIB_RGB_COLORS,reinterpret_cast<void**>(&data),nullptr,0);
        if (!image || !data) return;
        oldBitmap=SelectObject(context,image);
        std::fill_n(data,size_t(width)*height*4,uint8_t(0));
        auto face=style=="mono"?L"Consolas":style=="serif"?L"Georgia":
                  style=="script"?L"Segoe Script":L"Microsoft YaHei UI";
        font=CreateFontW(-size,0,0,0,bold?FW_SEMIBOLD:FW_NORMAL,0,0,0,DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,face);
        if (font) oldFont=SelectObject(context,font);
        SetBkMode(context,TRANSPARENT);
        SetTextColor(context,RGB(255,255,255));
    }
    ~LabelMask() {
        if (oldFont) SelectObject(context,oldFont);
        if (oldBitmap) SelectObject(context,oldBitmap);
        if (font) DeleteObject(font);
        if (image) DeleteObject(image);
        if (context) DeleteDC(context);
    }
};
template<class T>
void label(Print<T>& photo,std::string value,Rect area,int size,Colour ink,
           const std::string& font="auto",const std::string& align="center",bool title=false) {
    if (value.empty() || area.h<3 || area.w<3) return;
    if (value.size()>4096 || uint64_t(area.w)*area.h>24000000) throw std::invalid_argument("文字范围过大");
    for (char& c:value) if ((unsigned char)c<32) c=' ';
    auto text=wide(value);
    LabelMask mask(area.w,area.h,std::clamp(size,3,area.h),font,title);
    if (!mask.data || !mask.font) throw std::runtime_error("无法创建装裱文字");
    RECT box{0,0,area.w,area.h};
    UINT alignment=align=="left"?DT_LEFT:align=="right"?DT_RIGHT:DT_CENTER;
    DrawTextW(mask.context,text.c_str(),int(text.size()),&box,DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS|DT_VCENTER|alignment);
    GdiFlush();
    for (int j=0;j<area.h;++j) for (int i=0;i<area.w;++i)
        photo.paint(area.x+i,area.y+j,ink,mask.data[(size_t(j)*area.w+i)*4+1]/255.);
}

std::string filmCode(const Json& doc) {
    if (number(doc,"filmDisabled")) return "ORIGINAL";
    const auto code=text(doc,"filmCode");
    if (!code.empty()) return code;
    auto stock=recipes::find_stock(text(doc,"recipeId"));
    return stock?stock->edge.top:"KOMA";
}
std::vector<std::string> captions(const Json& m,const catalog::Photo& p,const Json& doc) {
    auto mode=text(m,"mode","off");
    if (mode=="off") return {};
    auto meta=metadata(p);
    auto value=[&](const char* k)->std::string {
        if (mode=="custom") {
            const auto& fields=field(m,"fields");
            if (std::find(fields.begin(),fields.end(),Json(k))==fields.end()) return {};
        } else if (std::string_view(k)=="date" || std::string_view(k)=="signature" || std::string_view(k)=="recipe") return {};
        if (std::string_view(k)=="recipe") return filmCode(doc);
        auto override=text(field(m,"values"),k);
        return override.empty()?text(meta,k):override;
    };
    std::vector<std::string> rows;
    auto row=[&](std::initializer_list<const char*> keys,std::string sep="   ·   ") {
        std::string line;
        for (auto k:keys) {
            auto v=value(k);
            if (!v.empty()) { if (!line.empty()) line+=sep; line+=v; }
        }
        if (!line.empty()) rows.push_back(line);
    };
    if (mode=="compact") row({"camera","focal"});
    else { row({"camera"}); row({"lens"}); row({"focal","aperture","shutter","iso"},"   "); row({"date","recipe","signature"}); }
    return rows;
}

template<class T>
void filmEdge(Print<T>& src,Inset& inset,double format,const std::string& code,int frame) {
    auto spec=layout::filmLayout(src.w,src.h,float(format));
    const int w=int(spec.width),h=int(spec.height);
    int pad=(w-src.w)/2,top=format>75?pad:(h-src.h)/2;
    Print<T> canvas(w,h,rgb(0x151411));
    canvas.paste(src,pad,top,0,0);
    includeMargin(inset,{pad,top,src.w,src.h},w,h);
    const bool portrait=src.h>src.w;
    int band=int(spec.band);
    Colour ink=rgb(0xe79b58);
    if (format<=42) {
        int length=portrait?h:w;
        int count=format<=20?6:10;
        int pitch=length/count;
        int unit=std::max(1,std::min(int(.35*band),int(.48*pitch)));
        for (int i=0;i<count;++i) {
            int pos=int((i+.5)*length/count)-unit/2;
            for (int side:{0,1}) {
                int cross=side?(portrait?w:h)-int(.3*band)-unit/2:int(.3*band)-unit/2;
                Rect hole=portrait?Rect{cross,pos,unit,int(.82*unit)}:Rect{pos,cross,int(.82*unit),unit};
                canvas.rectangle(hole,rgb(0xf3efe4),.16*unit);
            }
        }
    }
    if (portrait && format<=75) {
        int height=std::max(7,top-2);
        label(canvas,code+"   ▸   "+std::to_string(frame),{0,0,w,height},int(.78*height),ink,"mono");
        for (int j=0;j<24;++j) {
            canvas.rectangle({int(w-.23*band),int(.46*h)+j*3,int(.13*band),j%3==1?1:2},ink);
        }
    } else {
        int height=std::max(6,int(.38*band));
        int y=format<=42?int(.535*band):int(.29*band);
        label(canvas,"KOMA     "+code+"     ▸    "+std::to_string(frame),{pad,y,src.w,height},int(.75*height),ink,"mono","left",true);
        label(canvas,std::to_string(frame)+"   ▸   "+code,{pad,top+src.h+int(.07*band),src.w,height},int(.75*height),ink,"mono","right");
    }
    src=std::move(canvas);
}
} // namespace

Json metadata(const catalog::Photo& p) {
    auto meta=studio::photo(p,true);
    if (p.focalMm>0) meta["focal"]=decimal(p.focalMm,4)+"mm";
    if (p.aperture>0) meta["aperture"]="f/"+decimal(p.aperture,1,true);
    if (p.iso>0) meta["iso"]="ISO "+std::to_string(p.iso);
    auto date=p.capturedAt.substr(0,10);
    std::replace(date.begin(),date.end(),':','.');
    meta["date"]=date;
    return meta;
}

template<class T>
Inset decorate(Print<T>& image,const catalog::Photo& photo,const Json& doc,bool onlyDate) {
    Inset inset{};
    if (number(doc,"dateBack")) {
        auto date=text(doc,"dateText");
        if (date.empty()) date=photo.capturedAt;
        date=layout::formatDate(date,int(std::clamp(number(doc,"dateStyle"),0.,2.)));
        int unit=std::max(1,int(.01*std::min(image.w,image.h)));
        Rect rect{2*unit,image.h-9*unit,image.w-6*unit,6*unit};
        label(image,date,{rect.x+1,rect.y+1,rect.w,rect.h},5*unit,rgb(0x7f301a),"mono","right",true);
        label(image,date,rect,5*unit,rgb(0xffac59),"mono","right",true);
    }
    if (onlyDate) return inset;
    const auto& mount=field(doc,"mount");
    const bool legacy=number(doc,"withMat")!=0;
    auto style=text(mount,"style",number(doc,"filmBorder")?"film":"none");
    if (style=="film") {
        uint32_t n=2166136261u;
        for (unsigned char c:photo.id) n=(n^c)*16777619u;
        auto frame=number(doc,"frameNumber");
        filmEdge(image,inset,number(doc,"formatMm",36),filmCode(doc),frame>0?int(std::min(9999.,frame)):int(n%34+2));
        if (mount.is_null() && !legacy) return inset;
    }
    if (style=="none") {
        if (!legacy) return inset;
        style="gallery";
    }
    if (style!="blur" && style!="gallery" && style!="instant" && style!="palette" && style!="film" && style!="gear")
        throw std::invalid_argument("未知的装裱格式");
    auto rows=captions(mount,photo,doc);
    if (legacy && rows.empty()) rows.push_back(filmCode(doc));
    const auto font=text(mount,"font"),align=text(mount,"align","auto");
    const bool split=style=="gear" && rows.size()>1 && align=="auto";
    const bool blurred=style=="blur";
    const auto l=layout::mount(image.w,image.h,style,text(mount,"ratio"),
        legacy?8:number(mount,"width",blurred?15:style=="instant"?6:style=="palette"?5:style=="gallery"?8:0),
        number(mount,"size",100),int(rows.size()),split);
    if (l.cw==image.w && l.ch==image.h) return inset;
    unsigned hex=blurred?0x06090f:style=="film"?0x161513:style=="gear"?0x191a1b:
                 style=="instant"?0xf9f6ed:style=="palette"?0xeff1f3:0xffffff;
    const auto color=text(mount,"color");
    if (style!="film" && !blurred && color.size()==7 && color.front()=='#') {
        unsigned custom=0;
        auto result=std::from_chars(color.data()+1,color.data()+7,custom,16);
        if (result.ec==std::errc{} && result.ptr==color.data()+7) hex=custom;
    }
    auto paper=rgb(hex);
    Print<T> out(int(l.cw),int(l.ch),paper);
    int x=l.left(image.w),y=l.top(image.h);
    if (blurred) out.backdrop(image,l.unit*std::clamp(number(mount,"blur",4),.5,12.));
    out.paste(image,x,y,l.unit*std::clamp(number(mount,"radius"),0.,12.),
              std::clamp(number(mount,"shadow"),0.,90.)*.01);
    includeMargin(inset,{x,y,image.w,image.h},out.w,out.h);
    int start=y+image.h;
    if (style=="palette") {
        Print<float> sample(64,64,rgb(0));
        sample.scale(image,{0,0,64,64},false);
        std::array<Colour,4096> points;
        for (int i=0;i<4096;++i) points[i]=sample.at(i%64,i/64);
        auto swatches=layout::palette(points);
        auto width=int(std::min(11*l.unit,double(image.w)/6));
        for (int i=0;i<5;++i) {
            out.rectangle({(out.w-5*width)/2+i*width,start+int(2*l.unit),std::max(1,width-int(.7*l.unit)),int(6*l.unit)},
                          swatches[i],l.unit*.35);
        }
        start+=int(l.swatches);
    }
    int leading=std::max(3,int(std::round(l.lineHeight)));
    int count=int(rows.size())-int(split);
    int margin=std::max(x,int(l.unit*3));
    int left=margin,available=out.w-2*margin;
    int base=start+std::max(0,(out.h-start-leading*count)/2);
    auto ink=luminance(paper)>.52?rgb(0x191a1c):rgb(0xf9f9f3);
    if (blurred && count) out.rectangle({0,base-int(l.unit),out.w,leading*count+int(2*l.unit)},rgb(0x05070a),0,.27);
    for (int i=0;i<int(rows.size());++i) {
        bool header=split && i==0;
        int row=header?0:i-int(split);
        auto alignment=split?(header?"left":"right"):align=="auto"?"center":align;
        int span=split?int(available*.48):available;
        int insetX=split && !header?available-span:0;
        label(out,rows[i],{left+insetX,base+row*leading,span,leading},int((!i?3:2.55)*l.size),
              ink,font,alignment,i==0);
    }
    image=std::move(out);
    return inset;
}

template<class T>
Print<T> join(const Print<T>& a,const Print<T>& b,const Json& options,const std::string& code) {
    const bool crop=number(options,"crop34",1)!=0;
    auto gate=[crop](const Print<T>& p) {
        return crop?std::pair{std::min(double(p.w),std::round(.75*p.h)),std::min(double(p.h),std::round(p.w/.75))}:
                    std::pair{double(p.w),double(p.h)};
    };
    auto l=gate(a),r=gate(b);
    auto pair=layout::diptych(l.first,l.second,r.first,r.second,number(options,"septum",.022));
    auto style=int(std::clamp(number(options,"style"),0.,2.));
    if (pair.width()>200000) throw std::invalid_argument("双联宽度超出限制");
    int height=int(pair.height),width=int(pair.width());
    Colour paper=style==2?rgb(0xf8f7f4):rgb(0x090807);
    Print<T> inside(width,height,paper);
    inside.scale(a,{0,0,int(pair.left),height});
    inside.scale(b,{int(pair.left+pair.septum),0,int(pair.right),height});
    if (!style) {
        Inset inset;
        filmEdge(inside,inset,36,code,2);
        return inside;
    }
    int edge=std::min(width,height);
    int pad=std::max(24,int(std::round(edge*.07)));
    int footer=pad+std::max(30,int(std::round(edge*.055)));
    Print<T> out(width+pad*2,height+pad+footer,paper);
    out.paste(inside,pad,pad,0,0);
    label(out,code,{pad,height+pad,width,footer},std::max(10,int(edge*.03)),style==2?rgb(0x242424):rgb(0xefece7),"mono");
    return out;
}

template<class T>
Print<T> contactSheet(const std::vector<catalog::Photo>& photos,const Json& options,
                      const std::function<Print<T>(size_t)>& imageAt) {
    struct Tile {double x,y,w,h;};
    std::vector<Tile> tiles;
    double x=14,y=32,rh=0;
    for (const auto& p:photos) {
        double w=0,h=0;
        layout::physicalGate(p.formatMm>0?float(p.formatMm):36.,double(p.width)/std::max(p.height,1),w,h);
        if (x>14 && x+w+5.2>226.01) { x=14; y+=rh+8; rh=0; }
        tiles.push_back({x,y,w,h});
        x+=w+13.2;
        rh=std::max(rh,h+10.2);
    }
    if (tiles.empty()) throw std::runtime_error("请选择照片");
    double height=std::max(160.,y+rh+28);
    double factor=std::min(12.5,4200./std::max(240.,height));
    auto px=[&](double mm){return int(std::round(mm*factor));};
    int theme=int(std::clamp(number(options,"theme"),0.,2.));
    auto paper=theme==1?rgb(0x16191b):theme==2?rgb(0xf4e7d6):rgb(0xf3f5f5);
    auto ink=theme==1?rgb(0xe8e8e8):rgb(0x1d1e20);
    Print<T> page(px(240),px(height),paper);
    label(page,text(options,"title","KOMA LIGHT TABLE"),{px(14),px(10),px(212),px(10)},px(5.5),ink,"mono","left",true);
    page.rectangle({px(14),px(23),px(212),std::max(1,px(.15))},ink);
    for (size_t i=0;i<tiles.size();++i) {
        auto t=tiles[i];
        auto frame=Rect{px(t.x),px(t.y),px(t.w+5.2),px(t.h+5.2)};
        page.rectangle(frame,rgb(0x171714),px(.6));
        auto photo=imageAt(i);
        page.scale(photo,{px(t.x+2.6),px(t.y+2.6),px(t.w),px(t.h)},false);
        label(page,std::to_string(i+1)+"  "+photos[i].filename,
              {frame.x,frame.y+frame.h,frame.w,px(5)},px(2.65),ink,"mono","left");
    }
    label(page,"KOMA   /   "+std::to_string(photos.size()),
          {px(14),px(height-18),px(212),px(8)},px(3),ink,"mono","right");
    return page;
}

#define KOMA_PRINT(T) \
    template Inset decorate<T>(Print<T>&,const catalog::Photo&,const Json&,bool); \
    template Print<T> join<T>(const Print<T>&,const Print<T>&,const Json&,const std::string&); \
    template Print<T> contactSheet<T>(const std::vector<catalog::Photo>&,const Json&,const std::function<Print<T>(size_t)>&)
KOMA_PRINT(uint8_t);
KOMA_PRINT(uint16_t);
template Inset decorate<float>(Print<float>&,const catalog::Photo&,const Json&,bool);
#undef KOMA_PRINT
} // namespace koma::windows
