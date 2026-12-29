"use strict";
function BuildPhotoInspector(pane){
  const icon=(name,path)=>`<svg aria-hidden="true" viewBox="0 0 24 24"><title>${name}</title><path d="${path}"/></svg>`;
  const control=(key,label,lo,hi,step=1,unit="")=>`<div class="photo-slide">
    <label for="pt-${key}" title="双击滑杆恢复默认值">${label}</label>
    <input type="range" id="pt-${key}" data-correction="${key}" min="${lo}" max="${hi}" step="${step}" aria-label="${label}">
    <input type="number" id="pt-number-${key}" min="${lo}" max="${hi}" step="${step}" aria-label="${label}${unit}数值">
  </div>`;
  const section=(title,reset)=>`<div class="photo-title">${title}<button id="pt-reset-${reset}" title="复位${title}">复位</button></div>`;
  pane.innerHTML=`
    <div class="photo-subtabs" role="group" aria-label="修整工具">
      <button id="tool-crop">${icon("裁剪","M6 3v13a2 2 0 002 2h13M3 6h13a2 2 0 012 2v13")}裁剪</button>
      <button id="tool-optics">${icon("校正","M6 4h12l3 16H3L6 4ZM12 2v20M4 12h16")}校正</button>
      <button id="tool-repair">${icon("修复","M4 14 14 4a4.2 4.2 0 016 6L10 20a4.2 4.2 0 01-6-6ZM9 9l6 6M7 16l.1.1M16 7l.1.1")}修复</button>
    </div>
    <div id="photo-empty" class="photo-empty">打开照片后即可裁剪、校正镜头或修复污点。</div>
    <div id="pt-crop" class="photo-block" hidden>
      <div class="photo-title">裁剪比例 <output id="crop-pixels"></output><button id="pt-reset-crop">重置选区</button></div>
      <div class="photo-row">
        <select id="crop-aspect" aria-label="裁剪比例">
          <option value="free">自由裁剪</option><option value="original">原始比例</option>
          <option>1:1</option><option>3:2</option><option>2:3</option><option>4:3</option><option>3:4</option>
          <option>5:4</option><option>4:5</option><option>7:5</option><option>5:7</option>
          <option>16:9</option><option>9:16</option><option>21:9</option><option>9:21</option>
          <option value="custom">自定比例…</option>
        </select>
        <button id="crop-flip" class="photo-icon" title="交换宽高比例" aria-label="交换宽高比例">${icon("横竖互换","M3 8h17l-4-4M21 16H4l4 4")}</button>
      </div>
      <div class="photo-number-row" id="crop-custom" hidden>
        <label for="crop-ratio-w">宽高比</label><input id="crop-ratio-w" type="number" min="1" max="999" aria-label="比例宽">∶
        <input id="crop-ratio-h" type="number" min="1" max="999" aria-label="比例高"><button id="crop-set">设定</button>
      </div>
      <div class="photo-axes">
        <button class="photo-icon" id="rotate-left">${icon("向左旋转","M3 11a9 9 0 119 10M3 4v7h7")}左转 90°</button>
        <button class="photo-icon" id="rotate-right">${icon("向右旋转","M21 11a9 9 0 10-9 10M21 4v7h-7")}右转 90°</button>
      </div>
      <div class="photo-rule"></div>
      ${control("angle","拉直 °",-45,45,.1,"度")}
      <div class="photo-row">
        <button id="straighten-line" class="photo-icon">${icon("沿线拉直","m3 17 18-9M2 14l3 6M19 5l3 6")}沿线拉直</button>
        <select id="crop-guides" aria-label="裁剪辅助线"><option value="3">三分线</option><option value="6">细网格</option><option value="2">中心线</option><option value="0">无辅助线</option></select>
      </div>
      <p class="photo-help" id="crop-hint"></p>
    </div>
    <div id="pt-optics" class="photo-block" hidden>
      <div class="lens-profile-card" id="lens-profile-card">
        <div class="lens-profile-head">
          <span class="lens-profile-badge" id="lens-profile-badge">光学配置</span>
          <span class="lens-profile-name" id="lens-profile-name">自动识别镜头 EXIF</span>
        </div>
        <div class="lens-profile-meta" id="lens-profile-meta"></div>
        <div class="lens-profile-toggles" id="lens-profile-toggles" hidden>
          <button type="button" id="lens-opt-dist" aria-pressed="true">畸变</button>
          <button type="button" id="lens-opt-vig" aria-pressed="true">暗角</button>
          <button type="button" id="lens-opt-ca" aria-pressed="true">色散</button>
        </div>
        <div class="lens-profile-actions">
          <button type="button" id="lens-auto-apply" class="photo-icon">一键匹配镜头校正</button>
        </div>
      </div>
      ${section("透视与畸变","perspective")}
      ${control("vertical","垂直透视",-100,100)}
      ${control("horizontal","水平透视",-100,100)}
      ${control("distortion","镜头畸变",-100,100)}
      ${control("lensVignette","光学暗角",-100,100)}
      <div class="photo-row"><button id="optics-grid">参考网格</button><small>自动收边，避免黑角 · 线性光补光</small></div>
      <div class="photo-rule"></div>
      ${section("横向色差","chromatic")}
      ${control("caRed","红通道 ‰",-10,10,.1)}
      ${control("caBlue","蓝通道 ‰",-10,10,.1)}
      <p class="photo-help" id="optics-help"></p>
    </div>
    <div id="pt-repair" class="photo-block" hidden>
      <div class="photo-title">污点修复 <output id="spot-count"></output><button id="repair-guides">标记</button></div>
      <div class="photo-mode"><button id="spot-heal">修复</button><button id="spot-clone">仿制</button></div>
      <div class="photo-row">
        <select id="repair-selector" aria-label="修复点"></select>
        <button id="repair-new">新增</button><button id="repair-delete">移除</button>
      </div>
      ${control("radius","半径 %",.1,15,.1)}
      ${control("feather","羽化 %",0,100)}
      ${control("opacity","不透明度 %",0,100)}
      <p class="photo-help"><span class="spot-key"></span>点击污点，拖动<span class="spot-key source"></span>取样圈换位置。按住 ⌥ 点选取样区。</p>
      <p id="spot-hint" class="photo-help"></p>
    </div>
    <div class="photo-controls" id="photo-controls">
      <output id="photo-readout"></output>
      <button id="photo-reset" class="photo-text" title="复位当前工具的所有参数">全部复位</button>
      <button id="photo-done" class="photo-done" title="返回成片 · Return">完成</button>
    </div>`;
}

window.KomaPhotoUI = function KomaPhotoUI({state,toast,render,develop,selectTab}) {
  const $=id=>document.getElementById(id);
  const {normalize,clamp,fit,current,plane}=window.KomaGeometry;
  const pane=$("pane-photo"),canvas=document.createElement("canvas");
  BuildPhotoInspector(pane);
  canvas.id="photo-tools-canvas";canvas.hidden=true;canvas.tabIndex=-1;
  canvas.setAttribute("aria-label","裁剪、拉直及污点修复画布");
  $("compare-box").append(canvas);
  const ctx=canvas.getContext("2d");
  const tools=["crop","optics","repair"];
  const repairKeys=["radius","feather","opacity"];
  let mode="crop",returnTab="film",line=false,grid=true,marks=true,custom=false,priorAspect="";
  let cursor=null,gesture=null,index=-1,W=0,H=0,ready=false,lastPhoto=null;
  let pin=null;
  const spotDefaults={radius:.023,feather:.4,opacity:1,mode:"heal"};
  const brush={...spotDefaults};
  const c=()=>state.corrections;
  const spots=()=>c().spots;
  const selected=()=>spots()[index];
  const opened=()=>state.inspectorTab==="photo" && state.hasPhoto && !state.loadingPhotoId;
  const view=()=>opened() && mode==="crop" ? 64:0;
  const active=()=>opened()&&!state.spaceHeld&&!state.splitCompare;
  const pressed=(el,v)=>el.setAttribute("aria-pressed",String(!!v));
  const proj=()=>current(state,mode==="crop");
  // Lock ratios to full resolution. A 1600 × 1067 preview of a 3:2 RAW
  // must not trim the original when the user chooses its native ratio.
  const sourceRatio=()=>c().turns%2 ? state.sourceHeight/state.sourceWidth : state.sourceWidth/state.sourceHeight;
  // A client can set just an aspect ratio or supply a larger enclosing crop.
  // Use the exact fitted box for the handles without changing the saved edit.
  const cropRect=()=>fit(c().crop,c().aspect,sourceRatio());
  const src=point=>proj().toSource([point[0]/W,point[1]/H]).map(v=>clamp(v));
  const screen=point=>{const [u,v]=proj().toView(point);return [u*W,v*H]};
  const rectPx=([x,y,w,h])=>[x*W,y*H,w*W,h*H];
  const stepRound=(key,v)=>+v.toFixed(["angle","caRed","caBlue"].includes(key)?1:4);

  function save(developSource=false) {
    if (!opened())return;
    sync();
    if(developSource)develop(true);
    else render(true);
  }
  function setMode(next){
    if(!tools.includes(next))return;
    const before=view();
    cancel();mode=next;line=false;cursor=pin=null;custom=false;pane.scrollTop=0;
    if(before!==view()){ready=false;render(false)}
    sync();
  }
  function tab(next,previous) {
    if(next!=="photo"&&previous!=="photo")return;
    if(previous!=="photo")returnTab=previous||"film";
    cancel();cursor=pin=null;line=false;
    if(next!==previous&&mode==="crop"&&state.hasPhoto){
      ready=false;render(false);
    }
    sync();
  }
  function restore(saved) {
    cancel();
    state.corrections=normalize(saved);
    if(lastPhoto!==state.photoId){
      lastPhoto=state.photoId;index=-1;cursor=pin=null;ready=false;line=false;custom=false;priorAspect="";
    }
    index=Math.min(index,spots().length-1);
    sync();
  }
  function sync() {
    document.body.classList.toggle("crop-open",view()===64);
    $("photo-empty").hidden=!!state.hasPhoto;
    $("photo-controls").hidden=!state.hasPhoto;
    for(const t of tools){
      pressed($("tool-"+t),t===mode);
      $("pt-"+t).hidden=t!==mode||!state.hasPhoto;
    }
    if(!state.hasPhoto){canvas.hidden=true;return}
    const a=c().aspect;
    const orig=state.sourceWidth&&state.sourceHeight?plane(state.sourceWidth,state.sourceHeight,c()):current(state);
    $("crop-pixels").textContent="约 "+orig.width+" × "+orig.height;
    $("photo-readout").textContent=mode==="crop"?[0,90,180,270][c().turns]+"°":mode==="repair"?
      (selected()?"修复点 "+(index+1):"新修复点"):"手动校正";
    const ratioList=$("crop-aspect");
    const match=[...ratioList.options].find(o=>{
      const [x,y]=o.value.split(":").map(Number);
      return y&&Math.abs(x/y-a)<1e-6;
    });
    const exactOriginal=Math.abs(a-sourceRatio())<1e-6;
    ratioList.value=custom?"custom":!a?"free":exactOriginal&&priorAspect==="original"?"original":
      match?.value||(exactOriginal?"original":"custom");
    $("crop-custom").hidden=ratioList.value!=="custom";
    if(!custom&&ratioList.value==="custom"){
      $("crop-ratio-w").value=+(a*10).toFixed(4);$("crop-ratio-h").value=10;
    }
    pressed($("straighten-line"),line);pressed($("optics-grid"),grid);pressed($("repair-guides"),marks);
    $("crop-hint").textContent=line?"沿地平线或建筑立边拖一条线，松开即可拉直。Esc 取消。":
      "拖动边角调整画幅，拖动框内移动选区。在框外拖动可重画，回车查看成片。";
    $("optics-help").textContent=pin?"已固定放大镜。调节红蓝通道，观察边缘色差。再次点击或按 Esc 解除。":
      "以绿色为基准，对齐红蓝色边。移动指针可放大检查，点击照片固定放大镜。";
    const lp = state.metadata?.lensProfile;
    const lpBadge = $("lens-profile-badge"), lpName = $("lens-profile-name"),
          lpMeta = $("lens-profile-meta"), lpBtn = $("lens-auto-apply"),
          lpToggles = $("lens-profile-toggles");
    const activeOpt = c().opticalProfile;
    const srcLabels = {
      embedded_dng: "DNG 原厂内嵌",
      embedded_sony: "RAW 原厂内嵌",
      custom_lcp: "自定义 LCP",
      lensfun: "Lensfun 光学库",
      database: "内置光学库",
      focal_estimate: "焦段估算",
    };
    if (lpName && lpMeta && lpBtn) {
      const displaySrc = activeOpt?.source || lp?.source;
      if (lpBadge) lpBadge.textContent = srcLabels[displaySrc] || "光学配置";
      if (activeOpt) {
        lpName.textContent = activeOpt.name || lp?.name || "精准镜头配置";
        const parts = [];
        if (activeOpt.distModel && activeOpt.distModel !== "none") parts.push(`畸变(${activeOpt.distModel.toUpperCase()})`);
        if (activeOpt.vigModel && activeOpt.vigModel !== "none") parts.push(`暗角(${activeOpt.vigModel.toUpperCase()})`);
        if (activeOpt.tcaModel && activeOpt.tcaModel !== "none") parts.push(`色散(${activeOpt.tcaModel.toUpperCase()})`);
        lpMeta.textContent = `已启用多阶精准校正 · ${parts.join(" / ") || "光学曲线"}（下方滑杆可叠加微调）`;
        lpBtn.textContent = "关闭精准镜头校正";
        lpBtn.disabled = false;
        pressed(lpBtn, true);
        if (lpToggles) {
          lpToggles.hidden = false;
          const bDist = $("lens-opt-dist"), bVig = $("lens-opt-vig"), bCa = $("lens-opt-ca");
          bDist.disabled = !activeOpt.distModel || activeOpt.distModel === "none";
          bVig.disabled = !activeOpt.vigModel || activeOpt.vigModel === "none";
          bCa.disabled = !activeOpt.tcaModel || activeOpt.tcaModel === "none";
          pressed(bDist, !bDist.disabled && activeOpt.enableDistortion !== false);
          pressed(bVig, !bVig.disabled && activeOpt.enableVignette !== false);
          pressed(bCa, !bCa.disabled && activeOpt.enableCa !== false);
        }
      } else if (lp && lp.matched) {
        lpName.textContent = lp.name || "已匹配镜头";
        const srcTag = srcLabels[lp.source] || "光学库";
        const modeTag = lp.hasPrecisionModel ? "多阶精准曲线" : "等效参数";
        lpMeta.textContent = `${srcTag} · ${modeTag} · 畸变 ${lp.distortion > 0 ? "+" : ""}${lp.distortion} · 暗角 +${lp.lensVignette} · 色差 ${lp.caRed}/${lp.caBlue}‰`;
        lpBtn.textContent = lp.hasPrecisionModel ? "启用精准镜头校正" : "一键匹配镜头校正";
        lpBtn.disabled = false;
        pressed(lpBtn, false);
        if (lpToggles) lpToggles.hidden = true;
      } else {
        lpName.textContent = lp?.name || "未检测到镜头 EXIF";
        lpMeta.textContent = "可手动调节下方畸变、光学暗角与横向色差，或将 .lcp 放入应用支持目录";
        lpBtn.textContent = "一键匹配镜头校正";
        lpBtn.disabled = true;
        pressed(lpBtn, false);
        if (lpToggles) lpToggles.hidden = true;
      }
    }
    const s=selected()?{...spotDefaults,...selected()}:brush;
    const picker=$("repair-selector");
    if(picker.options.length!==spots().length+1) {
      picker.replaceChildren(new Option("新增修复点","-1"),...spots().map((_,i)=>new Option("修复点 "+(i+1),String(i))));
    }
    picker.value=String(index);
    $("repair-delete").disabled=!selected();
    $("spot-count").textContent=spots().length+" / 100";
    pressed($("spot-heal"),s.mode!=="clone");pressed($("spot-clone"),s.mode==="clone");
    $("spot-hint").textContent=s.mode==="clone"?"仿制会直接复制取样区的纹理和颜色。":"修复会匹配周围的亮度与颜色，适合去除小污点。";
    for (const el of pane.querySelectorAll("[data-correction]")){
      const k=el.dataset.correction;
      const value=repairKeys.includes(k)?+(((s[k]??brush[k])*100).toFixed(2)):c()[k];
      el.value=String(value);
      const input=$("pt-number-"+k);
      if(document.activeElement!==input)input.value=String(value);
    }
    position();
  }

  function change(key,value) {
    if(!opened())return;
    const slider=$("pt-"+key);
    value=clamp(value,+slider.min,+slider.max);
    value=Math.round(value/(+slider.step))*(+slider.step);
    if(repairKeys.includes(key)){
      brush[key]=+(value/100).toFixed(4);
      if(selected()){selected()[key]=brush[key];save(true)}else sync();
    }else{
      c()[key]=stepRound(key,value);
      save(key==="caRed"||key==="caBlue"||key==="lensVignette");
    }
  }
  for (const el of pane.querySelectorAll("[data-correction]")){
    const k=el.dataset.correction,entry=$("pt-number-"+k);
    el.oninput=()=>change(k,Number(el.value));
    el.ondblclick=()=>change(k,repairKeys.includes(k)?spotDefaults[k]*100:0);
    entry.onchange=()=>{
      if(entry.value!==""&&Number.isFinite(entry.valueAsNumber))change(k,entry.valueAsNumber);
      entry.value=el.value;
    };
    entry.onkeydown=e=>{
      if(e.key==="Enter"){e.preventDefault();entry.blur()}
      if(e.key==="Escape"){e.preventDefault();entry.value=el.value;entry.blur()}
    };
  }
  for(const t of tools)$("tool-"+t).onclick=()=>setMode(t);
  function setAspect(a){
    if(!Number.isFinite(a)||a<0||a>20||(a>0&&a<.05))return toast("宽高比范围为 1∶20 至 20∶1");
    const [x,y,w,h]=cropRect();
    // Unlocking the ratio must leave the composition intact. Keep its
    // center as close as possible when switching to another locked ratio.
    const box=a?fit([0,0,1,1],a,sourceRatio()):[x,y,w,h];
    box[0]=clamp(x+(w-box[2])/2,0,1-box[2]);
    box[1]=clamp(y+(h-box[3])/2,0,1-box[3]);
    if(box[2]<.01||box[3]<.01)return toast("当前画幅无法使用这个比例");
    c().crop=box;c().aspect=a;custom=false;save();
  }
  $("crop-aspect").onchange=e=>{
    const key=priorAspect=e.target.value;
    if(key==="custom"){
      custom=true;$("crop-ratio-w").value=5;$("crop-ratio-h").value=4;sync();$("crop-ratio-w").focus();return;
    }
    const [a,b]=key.split(":").map(Number);
    setAspect(key==="free"?0:key==="original"?sourceRatio():a/b);
  };
  $("crop-set").onclick=()=>{
    const w=$("crop-ratio-w").valueAsNumber,h=$("crop-ratio-h").valueAsNumber;
    if(!(w>0&&h>0))return toast("请输入正数宽高比");
    setAspect(w/h);
  };
  $("crop-flip").onclick=()=>{
    const box=cropRect();
    const a=c().aspect||box[2]*sourceRatio()/box[3];
    setAspect(1/a);
  };
  function rotate(clockwise){
    const [x,y,w,h]=c().crop;
    c().crop=(clockwise?[1-y-h,x,h,w]:[y,1-x-w,h,w]).map(v=>clamp(v));
    if(c().aspect)c().aspect=1/c().aspect;
    c().turns=(c().turns+(clockwise?1:3))%4;
    const {horizontal:a,vertical:b}=c();
    c().horizontal=clockwise?-b:b;c().vertical=clockwise?a:-a;
    line=false;save();
  }
  $("rotate-left").onclick=()=>rotate(false);
  $("rotate-right").onclick=()=>rotate(true);
  $("crop-guides").onchange=()=>paint();
  $("straighten-line").onclick=()=>{line=!line;sync()};
  $("optics-grid").onclick=()=>{grid=!grid;sync()};
  $("repair-guides").onclick=()=>{marks=!marks;sync()};
  $("pt-reset-crop").onclick=()=>{c().crop=[0,0,1,1];c().aspect=0;custom=false;save()};
  $("pt-reset-perspective").onclick=()=>{c().vertical=c().horizontal=c().distortion=c().lensVignette=0;save(true)};
  $("pt-reset-chromatic").onclick=()=>{c().caRed=c().caBlue=0;save(true)};
  $("lens-auto-apply")?.addEventListener("click",()=>{
    if (c().opticalProfile) {
      c().opticalProfile = null;
      save(true);
      toast("已关闭精准镜头校正");
      return;
    }
    const lp = state.metadata?.lensProfile;
    if (!lp || !lp.matched) return toast("当前照片未检测到可用镜头 EXIF");
    if (lp.hasPrecisionModel && lp.opticalProfile) {
      c().opticalProfile = JSON.parse(JSON.stringify(lp.opticalProfile));
      c().distortion = 0;
      c().lensVignette = 0;
      c().caRed = 0;
      c().caBlue = 0;
      save(true);
      toast(`已启用精准镜头校正：${lp.name}`);
    } else {
      c().distortion = Number(lp.distortion || 0);
      c().lensVignette = Number(lp.lensVignette || 0);
      c().caRed = Number(lp.caRed || 0);
      c().caBlue = Number(lp.caBlue || 0);
      save(true);
      toast(`已应用镜头配置：${lp.name}`);
    }
  });
  for (const [id, key, devSrc] of [
    ["lens-opt-dist", "enableDistortion", false],
    ["lens-opt-vig", "enableVignette", true],
    ["lens-opt-ca", "enableCa", true],
  ]) {
    $(id)?.addEventListener("click", () => {
      if (!c().opticalProfile) return;
      c().opticalProfile[key] = c().opticalProfile[key] === false;
      save(devSrc);
    });
  }
  $("photo-reset").onclick=()=>{
    if(mode==="crop"){
      if(c().turns%2){const a=c().horizontal,b=c().vertical;c().horizontal=c().turns===1?b:-b;c().vertical=c().turns===1?-a:a}
      else if(c().turns===2){c().horizontal=-c().horizontal;c().vertical=-c().vertical}
      c().angle=c().turns=0;line=false;$("pt-reset-crop").click();
    }else if(mode==="optics"){
      c().opticalProfile=null;c().vertical=c().horizontal=c().distortion=c().lensVignette=c().caRed=c().caBlue=0;save(true);
    }else {c().spots=[];index=-1;save(true)}
  };
  $("photo-done").onclick=()=>selectTab(returnTab);
  function choose(i) {
    index=i;
    const s=selected();
    if(s) for(const k of [...repairKeys,"mode"]) brush[k]=s[k]??spotDefaults[k];
    marks=true;sync();
  }
  $("repair-selector").onchange=e=>choose(Number(e.target.value));
  $("repair-new").onclick=()=>choose(-1);
  $("repair-delete").onclick=()=>{
    if(!selected())return;
    spots().splice(index,1);index=Math.min(index,spots().length-1);save(true);
  };
  for(const kind of ["heal","clone"])$("spot-"+kind).onclick=()=>{
    brush.mode=kind;
    if(selected()){selected().mode=kind;save(true)}else sync();
  };

  function position(){
    canvas.hidden=!active()||!ready;
    if(canvas.hidden){gesture=cursor=null;return}
    const ins=view()===64?{}:state.frameInset||{};
    Object.assign(canvas.style,{left:(ins.left||0)*100+"%",top:(ins.top||0)*100+"%",
      width:(1-(ins.left||0)-(ins.right||0))*100+"%",height:(1-(ins.top||0)-(ins.bottom||0))*100+"%"});
    const rect=canvas.getBoundingClientRect(),dpr=window.devicePixelRatio||1;
    W=rect.width;H=rect.height;
    if(!W||!H)return;
    if(canvas.width!==Math.round(W*dpr)||canvas.height!==Math.round(H*dpr)){
      canvas.width=Math.round(W*dpr);canvas.height=Math.round(H*dpr);
      ctx.setTransform(dpr,0,0,dpr,0,0);
    }
    paint();
  }
  new ResizeObserver(position).observe($("compare-box"));
  const distance=(p,q)=>Math.hypot(p[0]-q[0],p[1]-q[1]);
  function stroke(points,color="#fff",thickness=1,dashed=false){
    ctx.save();ctx.beginPath();ctx.moveTo(...points[0]);
    for(let i=1;i<points.length;i++)ctx.lineTo(...points[i]);
    if(dashed)ctx.setLineDash([4,4]);
    ctx.strokeStyle="#0006";ctx.lineWidth=thickness+1.7;ctx.stroke();
    ctx.strokeStyle=color;ctx.lineWidth=thickness;ctx.stroke();ctx.restore();
  }
  function drawGrid([x,y,w,h],n){
    for(let i=1;i<n;i++) {
      const u=x+i*w/n,v=y+i*h/n;
      stroke([[x,v],[x+w,v]],"#fffa",.65);
      stroke([[u,y],[u,y+h]],"#fffa",.65);
    }
  }
  function cropBox(){
    const [x,y,w,h]=rectPx(gesture?.box||cropRect());
    ctx.fillStyle="rgba(4,5,7,.63)";
    ctx.beginPath();ctx.rect(0,0,W,H);ctx.rect(x,y,w,h);ctx.fill("evenodd");
    drawGrid([x,y,w,h],Number($("crop-guides").value));
    ctx.shadowColor="#0009";ctx.shadowBlur=2;ctx.strokeStyle="#fff";ctx.lineWidth=1;
    ctx.strokeRect(x+.5,y+.5,w-1,h-1);ctx.shadowBlur=0;
    const L=Math.min(16,w/4,h/4);
    for(const i of [0,1])for(const j of [0,1]){
      const a=x+(i?w-1.6:1.6),b=y+(j?h-1.6:1.6);
      stroke([[a+L*(i?-1:1),b],[a,b],[a,b+L*(j?-1:1)]],"#fff",2.6);
    }
    for(const i of [0,1]){
      const a=x+(i?w-1.5:1.5),b=y+(i?h-1.5:1.5);
      if(w>65)stroke([[x+w/2-9,b],[x+w/2+9,b]],"#fff",2.6);
      if(h>65)stroke([[a,y+h/2-9],[a,y+h/2+9]],"#fff",2.6);
    }
    if(gesture?.type==="line"&&cursor){
      stroke([gesture.start,cursor],"#ffda8b",2);
      const a=levelAngle(gesture.start,cursor);
      const tx=clamp(cursor[0],35,W-35),ty=clamp(cursor[1]-20,17,H-16);
      ctx.fillStyle="#080a0ee0";ctx.beginPath();ctx.roundRect(tx-31,ty-12,62,24,6);ctx.fill();
      ctx.font="12px -apple-system";ctx.textAlign="center";ctx.fillStyle="#fff";
      ctx.fillText(a.toFixed(1)+"°",tx,ty+4);
    }
  }
  function ring(point,r,color="#fff"){
    ctx.beginPath();ctx.arc(...point,r,0,Math.PI*2);
    ctx.lineWidth=3;ctx.strokeStyle="#0009";ctx.stroke();ctx.strokeStyle=color;ctx.lineWidth=1.3;ctx.stroke();
  }
  function patchOutline([x,y],radius,color){
    const g=proj(),r=radius*Math.min(g.w,g.h);
    const points=Array.from({length:49},(_,i)=>{
      const a=i*Math.PI/24;
      return screen([x+Math.cos(a)*r/g.w,y+Math.sin(a)*r/g.h]);
    });
    stroke(points,color,1.1);
  }
  function repairOverlay(){
    if(marks||gesture){
      spots().forEach((s,i)=>{
        if(i===index)return;
        ring(screen([s.x,s.y]),3.4,"#fff9");
      });
      const s=gesture?.patch||selected();
      if(s){
        const a=[s.x,s.y],b=[s.sx,s.sy];
        stroke([screen(a),screen(b)],"#ffffffe6",1,true);
        patchOutline(a,s.radius,"#fff");patchOutline(b,s.radius,"#71ddeb");
        ring(screen(a),3.4);ring(screen(b),3.4,"#71ddeb");
      }
    }
    if(cursor&&!gesture)patchOutline(src(cursor),brush.radius,"#fff9");
  }
  // Magnify the displayed pixels, never alter the underlying image.
  function magnify(){
    const im=$("film-photo");
    if((!pin&&!cursor)||!im.naturalWidth||W<160||H<145)return;
    const [x,y]=pin?[pin[0]*W,pin[1]*H]:cursor,R=Math.min(68,H*.25,W*.18),margin=13;
    if(pin)ring([x,y],5,"#ffda8b");
    const tx=x>W/2?R+margin:W-R-margin,ty=R+margin;
    const ins=state.frameInset||{},iw=im.naturalWidth,ih=im.naturalHeight;
    const sw=iw*(1-(ins.left||0)-(ins.right||0)),sh=ih*(1-(ins.top||0)-(ins.bottom||0));
    const u=iw*(ins.left||0)+sw*x/W,v=ih*(ins.top||0)+sh*y/H;
    const size=2*R/Math.max(1,3*W/sw);
    ctx.save();ctx.beginPath();ctx.arc(tx,ty,R,0,Math.PI*2);ctx.clip();
    ctx.fillStyle="#15171a";ctx.fillRect(tx-R,ty-R,2*R,2*R);
    ctx.drawImage(im,u-size/2,v-size/2,size,size,tx-R,ty-R,2*R,2*R);
    ctx.restore();ring([tx,ty],R,"#fffd");
    for(const i of [-1,1]){stroke([[tx+4*i,ty],[tx+10*i,ty]]);stroke([[tx,ty+4*i],[tx,ty+10*i]])}
  }
  function paint(){
    if(canvas.hidden||!W||!H)return;
    ctx.clearRect(0,0,W,H);
    if(mode==="crop")cropBox();
    if(mode==="optics"&&grid)drawGrid([0,0,W,H],8);
    if(mode==="repair")repairOverlay();
    if(mode!=="crop")magnify();
  }

  const point=e=>{
    const r=canvas.getBoundingClientRect();
    return [clamp(e.clientX-r.left,0,W),clamp(e.clientY-r.top,0,H)];
  };
  function cropHit([x,y]){
    if(line)return "line";
    const [l,t,w,h]=rectPx(cropRect()),r=l+w,b=t+h;
    const near=(a,u,v)=>a>=u-9&&a<=v+9;
    if(!near(x,l,r)||!near(y,t,b))return "draw";
    const axis=(p,a,b,lo,hi)=>Math.min(Math.abs(p-a),Math.abs(p-b))>Math.min(10,(b-a)*.28)?"":Math.abs(p-a)<Math.abs(p-b)?lo:hi;
    return (axis(y,t,b,"n","s")+axis(x,l,r,"w","e"))||"move";
  }
  function dragCrop(p){
    const {start:[sx,sy],base:[x,y,w,h],type}=gesture;
    const [a,b]=[p[0]/W,p[1]/H];
    if(type==="move")return [clamp(x+a-sx/W,0,1-w),clamp(y+b-sy/H,0,1-h),w,h];
    const draw=type==="draw";
    const dx=draw?(p[0]>=sx?1:-1):type.includes("e")?1:type.includes("w")?-1:0;
    const dy=draw?(p[1]>=sy?1:-1):type.includes("s")?1:type.includes("n")?-1:0;
    const ox=draw?sx/W:x+(dx<0?w:dx===0?w/2:0),oy=draw?sy/H:y+(dy<0?h:dy===0?h/2:0);
    const maxX=dx?(dx>0?1-ox:ox):2*Math.min(ox,1-ox),maxY=dy?(dy>0?1-oy:oy):2*Math.min(oy,1-oy);
    const minX=Math.max(.01,Math.min(.1,18/W)),minY=Math.max(.01,Math.min(.1,18/H));
    let nw=dx?clamp((a-ox)*dx,minX,maxX):w,nh=dy?clamp((b-oy)*dy,minY,maxY):h;
    if(c().aspect){
      const k=c().aspect/sourceRatio();
      const target=dx&&dy?(nw*W*W+nh*H*H/k)/(W*W+H*H/(k*k)):dx?nw:nh*k;
      const max=Math.min(maxX,maxY*k);
      nw=clamp(target,Math.min(max,Math.max(minX,minY*k)),max);nh=nw/k;
    }
    if(nw<.01||nh<.01||nw>maxX+1e-7||nh>maxY+1e-7)return gesture.base;
    return [clamp(ox-(dx===0 ? .5 : dx<0 ? 1 : 0)*nw),clamp(oy-(dy===0 ? .5 : dy<0 ? 1 : 0)*nh),clamp(nw),clamp(nh)];
  }
  function levelAngle(a,b){
    const theta=Math.atan2(b[1]-a[1],b[0]-a[0])*180/Math.PI;
    return stepRound("angle",clamp(c().angle-(theta-90*Math.round(theta/90)),-45,45));
  }
  // Rank nearby source patches against the border of the blemish. The chosen
  // source coordinate is saved so preview and export use the same texture.
  function findDonor(x,y) {
    const g=proj(),r=brush.radius*Math.min(g.w,g.h),rx=r/g.w,ry=r/g.h;
    const candidates=[];
    for(const shift of [2.5,3.8,5.2])for(let i=0;i<12;i++){
      const a=i*Math.PI/6;
      const sx=x+rx*shift*Math.cos(a),sy=y+ry*shift*Math.sin(a);
      if(sx<rx||sx>1-rx||sy<ry||sy>1-ry)continue;
      const [u,v]=screen([sx,sy]);
      if(u<0||u>W||v<0||v>H)continue;
      if(spots().some(s=>Math.hypot((s.x-sx)*g.w,(s.y-sy)*g.h)<r+s.radius*Math.min(g.w,g.h)))continue;
      candidates.push({sx,sy,score:shift});
    }
    if(!candidates.length){
      const [sx,sy]=src([clamp(cursor[0]+(cursor[0]>W/2?-1:1)*W*.2,0,W),cursor[1]]);
      return {sx,sy};
    }
    const im=$("film-photo");
    if(im.naturalWidth)try {
      const probe=document.createElement("canvas");
      const a=state.frameInset||{},sw=im.naturalWidth,sh=im.naturalHeight;
      const w=probe.width=Math.max(1,Math.round(W)),h=probe.height=Math.max(1,Math.round(H));
      const context=probe.getContext("2d",{willReadFrequently:true});
      context.drawImage(im,(a.left||0)*sw,(a.top||0)*sh,(1-(a.left||0)-(a.right||0))*sw,
        (1-(a.top||0)-(a.bottom||0))*sh,0,0,w,h);
      const pixels=context.getImageData(0,0,w,h).data;
      const sample=(u,v)=>{
        const [a,b]=screen([u,v]);
        return 4*(clamp(Math.floor(a),0,w-1)+w*clamp(Math.floor(b),0,h-1));
      };
      for(const candidate of candidates){
        for(let i=0;i<16;i++){
          const du=rx*Math.cos(i*Math.PI/8),dv=ry*Math.sin(i*Math.PI/8);
          const a=sample(x+du,y+dv),b=sample(candidate.sx+du,candidate.sy+dv);
          for(let j=0;j<3;j++)candidate.score+=Math.abs(pixels[a+j]-pixels[b+j])/48;
        }
      }
      candidates.sort((a,b)=>a.score-b.score);
    } catch { /* During a frame swap the closest valid donor remains usable. */ }
    const {sx,sy}=candidates[0];return {sx,sy};
  }

  function cancel(){
    gesture=null;cursor=null;
    if(line)line=false;
    paint();
  }
  canvas.onpointerdown=e=>{
    if(!active()||gesture||e.button!==0)return;
    e.preventDefault();
    canvas.focus({preventScroll:true});
    const start=cursor=point(e);
    if(mode==="optics"){
      pin=pin?null:[start[0]/W,start[1]/H];
      sync();return;
    }
    const g={start,id:e.pointerId,photo:state.photoId};
    if(mode==="crop"){
      g.type=cropHit(start);g.base=cropRect();
    }else {
      const [x,y]=src(start);
      if(e.altKey&&selected()){
        Object.assign(selected(),{sx:x,sy:y});save(true);return;
      }
      const sample=marks&&selected()&&distance(start,screen([selected().sx,selected().sy]))<12;
      const hit=sample?index:marks?spots().findIndex(s=>distance(start,screen([s.x,s.y]))<10):-1;
      if(hit>=0) {
        choose(hit);
        g.type=sample?"donor":"target";
        g.patch={...selected()};
      }else {
        if(spots().length>=100)return toast("已达到 100 个修复点，请先移除不需要的点。");
        g.type="create";g.patch={x,y,...findDonor(x,y),...brush};marks=true;
      }
    }
    gesture=g;canvas.setPointerCapture(e.pointerId);paint();
  };
  function move(p) {
    cursor=p;
    if(!gesture) {
      const hit=mode==="crop"?cropHit(p):"";
      canvas.style.cursor=!hit||hit==="line"||hit==="draw"?"crosshair":hit==="move"?"move":hit+"-resize";
    }else if(gesture.patch){
      if(distance(p,gesture.start)>2){
        const [x,y]=src(p);
        Object.assign(gesture.patch,gesture.type==="target"?{x,y}:{sx:x,sy:y});
      }
    }else if(gesture.type!=="line"){
      gesture.box=dragCrop(p);
      const box=gesture.box, {rw,rh}=plane(state.sourceWidth||state.photoWidth,state.sourceHeight||state.photoHeight,c(),true);
      $("crop-pixels").textContent="约 "+Math.round(rw*box[2])+" × "+Math.round(rh*box[3]);
    }
    paint();
  }
  canvas.onpointermove=e=>{if(!gesture||gesture.id===e.pointerId)move(point(e))};
  canvas.onpointerleave=()=>{if(!gesture){cursor=null;paint()}};
  canvas.onpointerup=e=>{
    if(!gesture||e.pointerId!==gesture.id)return;
    if(!active()||gesture.photo!==state.photoId){cancel();sync();return}
    move(point(e));
    const g=gesture;gesture=null;
    if(g.patch) {
      if(g.type==="create")index=spots().push(g.patch)-1;
      else spots()[index]=g.patch;
      save(true);
    }else if(g.type==="line"){
      line=false;
      if(distance(g.start,cursor)>8){c().angle=levelAngle(g.start,cursor);save()}
      else sync();
    }else if(g.box&&distance(g.start,cursor)>1){
      c().crop=g.box;save();
    }else sync();
  };
  function cancelDrag(){if(gesture){cancel();sync()}}
  canvas.onlostpointercapture=canvas.onpointercancel=cancelDrag;
  window.addEventListener("blur",cancelDrag);
  $("compare-box").addEventListener("dblclick",e=>{
    if(active()&&mode==="crop"&&e.target===canvas)$("photo-done").click();
  });
  function open(tool) {
    if(state.splitCompare)$("btn-compare").click();
    if(state.inspectorTab!=="photo"){mode=tool;selectTab("photo")}else setMode(tool);
  }
  window.addEventListener("keydown",e=>{
    if(!state.hasPhoto||state.loadingPhotoId||state.catalogOpen||state.burstCompareOpen||state.diptychOpen||e.metaKey||e.ctrlKey||e.altKey||
      document.body.classList.contains("grid-mode")||document.body.classList.contains("light-table-mode")||e.target.matches("input,select,textarea,[contenteditable=true]"))return;
    const key=e.key.toLowerCase();
    if(key==="c"&&!e.repeat){
      e.preventDefault();if(view()===64)$("photo-done").click();else open("crop");
    }else if(opened()){
      if(e.key==="Escape"&&(line||gesture||pin)){pin=null;cancel();sync();e.preventDefault()}
      else if(e.key==="Enter"&&e.target.tagName!=="BUTTON"){e.preventDefault();$("photo-done").click()}
      else if(mode==="repair"&&selected()&&["Backspace","Delete"].includes(e.key)){
        e.preventDefault();$("repair-delete").click();
      }
    }
  });
  return {sync,restore,open,position,view,tab,tool:()=>mode,rendered(){ready=true;position()}};
};
