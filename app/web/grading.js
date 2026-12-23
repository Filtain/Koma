// Stage C controls. Only grading parameters go into the edit, never preview flags.
window.KomaGrade = function({state, defaults, develop, render, post, toast, draw, spline, lenses, applyLook}) {
  const $ = id => document.getElementById(id);
  const panel = $("pane-color");
  const g = () => state.grading;
  const clamp = (v, a=0, b=1) => Math.min(b, Math.max(a, v));
  const copy = obj => JSON.parse(JSON.stringify(obj));
  const neutral = defaults();
  const channels = {curveLuma:"RGB",curveLight:"亮度",curveR:"红",curveG:"绿",curveB:"蓝"};
  const zones = {wheelShadows:"阴影",wheelMidtones:"中间调",wheelHighlights:"高光",wheelGlobal:"全局"};
  const bands = ["红","橙","黄","绿","青","蓝","紫","品红"];
  const hues = [0,30,60,120,180,240,285,330];
  const bandColors = ["#ed6862","#f5a351","#eed65f","#77c98d","#6bcccf","#6f9fee","#b18ce9","#e287bc"];
  const pointKeys = ["pointHue","pointSat","pointLum","pointRange","pointSatRange","pointLumRange","pointShift","pointSaturation","pointLight"];
  const groups = {
    light:["光线","exposureEv contrast highlights shadows whites blacks"],
    color:["颜色","temp tint vibrance saturation"],
    atmosphere:["光学氛围","mistAmount mistRadius mistThreshold mistWarmth flashAmount flashFalloff"],
    presence:["质感","texture clarity dehaze"],
    curves:["曲线",Object.keys(channels).join(" ")],
    mixer:["混色器","hslHue hslSat hslLum "+pointKeys.join(" ")],
    wheels:["色彩分级",Object.keys(zones).join(" ")+" blending balance"],
    detail:["细节","sharpen lumaNR chromaNR"],
    vignette:["暗角","vignetteAmount vignetteMid vignetteRound vignetteFeather vignetteProtect"]
  };
  const names = {
    exposureEv:"曝光", contrast:"对比度", highlights:"高光", shadows:"阴影", whites:"白色", blacks:"黑色",
    temp:"色温", tint:"色调", vibrance:"自然饱和度", saturation:"饱和度",
    texture:"纹理",clarity:"清晰度",dehaze:"去朦胧",sharpen:"锐化",lumaNR:"明度降噪",chromaNR:"颜色降噪",
    mistAmount:"黑柔强度",mistRadius:"柔光半径",mistThreshold:"高光阈值",mistWarmth:"光晕暖度",
    flashAmount:"直闪氛围",flashFalloff:"光衰范围",
    vignetteAmount:"强度",vignetteMid:"中点",vignetteRound:"圆度",vignetteFeather:"羽化",vignetteProtect:"高光保护",
    hslHue:"色相",hslSat:"饱和度",hslLum:"明度",pointRange:"色相范围",pointSatRange:"饱和范围",pointLumRange:"明度范围",
    pointShift:"色相偏移",pointSaturation:"饱和度",pointLight:"明度", wheelHue:"色相",wheelSat:"饱和度",wheelLum:"亮度",
    blending:"混合",balance:"平衡",param0:"暗部",param1:"阴影",param2:"亮部",param3:"高光"
  };
  const specs = {exposureEv:[-1.5,1.5,.02,1],hslHue:[-30,30,1,30],pointShift:[-60,60,1,60],
    wheelHue:[0,359,1,1],pointRange:[1,180,1,1],vignetteFeather:[15,100,1,100]};
  for(const k of ["sharpen","lumaNR","chromaNR","wheelSat","vignetteProtect","pointSatRange","pointLumRange",
    "mistAmount","mistRadius","mistThreshold","flashAmount","flashFalloff"])
    specs[k]=[k.startsWith("point")?1:0,100,1,100];
  const spec = k => specs[k] || [-100,100,1,100];
  const icons = {
    eye:'<path d="M2 12Q12 -1 22 12Q12 25 2 12Z"/><circle cx="12" cy="12" r="3.4"/>',
    reset:'<path d="M4 10a8 8 0 1 1 1 7M4 4v6h6"/>',
    pick:'<path d="M13 7l4-4a2.8 2.8 0 0 1 4 4l-4 4M11 6l7 7M13 8L4 17l-1 4 4-1 9-9"/>',
    arrow:'<path d="M9 5l7 7-7 7"/>', copy:'<rect x="8" y="8" width="12" height="13" rx="2"/><path d="M15 5V3H4v13h1"/>',
    paste:'<path d="M8 5H4v16h16V5h-4M9 3h6v5H9zM9 13h6m-6 4h4"/>',
    solo:'<path d="M4 5h16M4 19h16M4 9h16v6H4z"/>'
  };
  const icon = k => '<svg viewBox="0 0 24 24" aria-hidden="true">'+icons[k]+'</svg>';
  const btn = (id,label,body,attr="") => '<button type="button" id="'+id+'" title="'+label+'" aria-label="'+label+'" '+attr+'>'+body+'</button>';
  const pick = (id,label) => btn("pick-"+id,label,icon("pick"),'data-pick="'+id+'"');
  const row = k => {
    const [min,max,step]=spec(k);
    return '<div class="adjust" data-key="'+k+'"><label for="gsl-'+k+'" title="'+names[k]+(k==="exposureEv"?" · EV":"")+'">'+names[k]+'</label>'+
      '<input type="range" id="gsl-'+k+'" min="'+min+'" max="'+max+'" step="'+step+'">'+
      '<input type="text" class="readout" id="gval-'+k+'" aria-label="'+names[k]+'数值" inputmode="decimal"></div>';
  };
  const rows = keys => keys.split(" ").map(row).join("");
  const tabs = (map,attr) => '<div class="grade-tabs">'+Object.entries(map).map(([k,v])=>btn(attr+'-'+k+'-button',v,v,'data-'+attr+'="'+k+'"')).join("")+'</div>';
  const curve = tabs(channels,"ch")+
    '<div class="curve-canvas-wrap"><canvas id="curve-canvas" width="256" height="172"></canvas></div>'+
    '<div class="line coords"><label>输入 <input id="curve-x" type="number" min="0" max="255"></label><label>输出 <input id="curve-y" type="number" min="0" max="255"></label>'+
    pick("curve","点选画面添加控制点")+btn("btn-reset-curve","复位当前通道",icon("reset"))+'</div>'+
    '<div class="line"><select id="curve-style" aria-label="曲线预设"><option value="">曲线预设</option><option value="linear">线性</option><option value="soft">柔和</option><option value="medium">中等对比</option><option value="strong">强对比</option></select>'+
    btn("parametric","用四段滑杆重建当前通道","参数曲线")+'</div>'+
    '<div id="param-rows" hidden>'+rows("param0 param1 param2 param3")+'</div><p>单击加点，双击删除。参数滑杆会重建当前通道。</p>';
  const mixer = '<div class="line">'+tabs({bands:"八色 HSL",point:"点颜色"},"mix")+pick("mixer","从照片选取颜色")+'</div>'+
    '<div id="mix-bands"><div class="bands">'+bands.map((name,i)=>btn("band-"+i,name,"",'data-band="'+i+'" style="--swatch:'+bandColors[i]+'"')).join("")+'</div>'+
    rows("hslHue hslSat hslLum")+'<div class="line"><span id="band-title"></span>'+btn("btn-reset-hsl","复位当前颜色","复位此色")+'</div></div>'+
    '<div id="mix-point" hidden><div class="line"><span id="point-chip"></span>'+btn("point-sample","点击照片采样","选取颜色",'data-pick="mixer"')+
    btn("point-clear","清除样本并复位","清除")+'</div><div id="point-controls">'+rows("pointShift pointSaturation pointLight")+
    '<div class="line"><small>选取范围</small>'+btn("range-view","仅预览受影响的颜色","显示范围")+'</div>'+rows("pointRange pointSatRange pointLumRange")+'</div></div>';
  const wheel = z => '<div class="disc" data-wheel="'+z+'" title="'+zones[z]+' · 拖动调色，双击归零"><i></i></div>';
  const wheels = tabs(zones,"zone")+'<div id="wheel-overview">'+Object.keys(zones).slice(0,3).map(z=>wheel(z)).join("")+'</div>'+
    '<div id="wheel-large">'+wheel("wheelShadows")+'</div><div class="line">'+btn("wheel-layout","切换三轮或单轮","三轮并排")+
    btn("btn-reset-wheel","复位当前色轮","复位此轮")+'</div>'+rows("wheelHue wheelSat wheelLum")+'<hr>'+rows("blending balance");
  const custom = {curves:curve,mixer,wheels};
  panel.innerHTML='<div class="grade-tools">'+btn("sw-grade-enable","启用或关闭手工调色","微调",'role="switch"')+
    btn("grade-before","按住查看仅胶片效果","按住对比")+ '<span></span>'+
    btn("grade-copy","仅复制手工调色",icon("copy"))+btn("grade-paste","粘贴到当前照片，保留胶卷及装裱",icon("paste"),"disabled")+
    btn("grade-solo","单组展开模式",icon("solo"))+btn("btn-reset-grading","重置手工调色",icon("reset"))+'</div>'+
    '<div id="raw-card" class="line" hidden>'+
      btn("raw-pick","在未调色 RAW 中取样，锁定灰卡曝光与白平衡",icon("pick")+'<span id="raw-label">RAW · 18% 灰卡</span>','data-pick="raw"')+
      btn("raw-clear","恢复原白平衡与自动测光","还原")+'</div>'+
    Object.entries(groups).map(([k,[title,keys]])=>
      '<section id="grade-'+k+'" data-group="'+k+'"><div class="group-head">'+
      btn("open-"+k,title,icon("arrow")+title+"<i></i>",'class="fold" aria-expanded="'+["light","color","atmosphere"].includes(k)+'"')+
      (k==="color"?pick("wb","白平衡吸管 · 点选中性灰"):"")+btn("eye-"+k,"显示或隐藏"+title,icon("eye"))+
      btn("reset-"+k,"复位"+title,icon("reset"))+'</div><div class="group-controls">'+(custom[k]||rows(keys))+'</div></section>').join("");
  const controls = [...panel.querySelectorAll(".adjust")];
  let clip=0, range=false, before=false, picker="", token=0, clipboard=null, solo=false, selected=0;
  let mixing="bands", overview=false;
  const wheelAngles={};
  let peek="";
  const local=window.KomaLocal({state,defaults,post,toast,update,render,applyLook,resetTools(){
    cancelPick();range=false;clip=0;peek="";
  }});
  const view=()=>before?8:peek?16:local.view()|| (range?4:clip);
  // A long press sends a presentation-only override. A click persists the toggle.
  const previewGrade=()=>local.preview() || (peek?{...g(),muted:muted(peek)?g().muted.filter(k=>k!==peek):[...g().muted,peek]}:undefined);
  const keysFor = id => groups[id][1].split(" ");
  const muted = id => g().muted.includes(id);
  const changed = key => JSON.stringify(g()[key])!==JSON.stringify(neutral[key]);
  const press = (el,on) => el.setAttribute("aria-pressed",String(!!on));
  const isParam = k=>k.startsWith("param");
  const isBand = k=>k.startsWith("hsl");
  const zone = () => g()[state.activeWheelZone];
  const points = () => g()[state.activeCurveCh];
  function wheelAngle() {
    const [x,y]=zone();
    return Math.hypot(x,y)>.0001?(Math.atan2(y,x)*180/Math.PI+360)%360:(wheelAngles[state.activeWheelZone]||0);
  }
  function get(k) {
    if (isBand(k)) return g()[k][state.activeHslIdx];
    if (isParam(k)) {
      const x=(Number(k.at(-1))+.5)/4;
      return clamp((spline(points(),x)-x)/.12,-1,1);
    }
    if (k==="wheelHue") return wheelAngle();
    if (k==="wheelSat") return Math.hypot(...zone().slice(0,2));
    if (k==="wheelLum") return zone()[2];
    return g()[k];
  }
  function put(k,v) {
    if(isBand(k)) g()[k][state.activeHslIdx]=v;
    else if(isParam(k)) {
      const ys=Array.from({length:4},(_,i)=>{
        const x=(i+.5)/4;
        return [x,clamp(x+(k==="param"+i?v:get("param"+i))*.12)];
      });
      g()[state.activeCurveCh]=[[0,0],...ys,[1,1]];
    } else if(k==="wheelLum") zone()[2]=v;
    else if(k==="wheelHue"||k==="wheelSat") {
      const angle=k==="wheelHue"?v:wheelAngle(), len=k==="wheelSat"?v:get("wheelSat");
      wheelAngles[state.activeWheelZone]=angle;
      zone()[0]=len*Math.cos(angle*Math.PI/180);zone()[1]=len*Math.sin(angle*Math.PI/180);
    } else g()[k]=v;
    update();
  }
  function update(save=true) { if(save)local.stopSelection(); sync(); render(save); }
  function sync() {
    if(!Array.isArray(g().muted)) g().muted=[];
    if(!g().enabled || muted("mixer") || g().pointHue<0 || mixing!=="point") range=false;
    $("sw-grade-enable").setAttribute("aria-checked",String(!!g().enabled));
    press($("grade-solo"),solo);press($("range-view"),range);press($("grade-before"),before);
    for (const id of Object.keys(groups)) {
      const group=$("grade-"+id), on=!!g().enabled&&!muted(id);
      group.classList.toggle("modified",keysFor(id).some(changed));
      group.classList.toggle("muted",!on);
      group.lastElementChild.inert=!on;
      group.lastElementChild.hidden=$("open-"+id).getAttribute("aria-expanded")!=="true";
      press($("eye-"+id),!muted(id));
      $("eye-"+id).disabled=!g().enabled;
    }
    $("raw-card").hidden=!state.isRaw || state.filmDisabled || state.renderVersion<7;
    $("raw-clear").hidden=!state.rawGray;
    $("raw-label").textContent=state.rawGray?"RAW · 18% 灰卡已锁定":"RAW · 18% 灰卡";
    $("raw-pick").setAttribute("aria-label",state.rawGray?"灰卡已锁定，点按重新取样":"在未调色 RAW 中取样，锁定灰卡曝光与白平衡");
    if(picker==="raw" && $("raw-card").hidden) cancelPick();
    for(const el of panel.querySelectorAll("[data-pick]")){
      if(el.dataset.pick==="raw"){
        press(el,picker==="raw" || !!state.rawGray);
        continue;
      }
      press(el,!!picker && picker===el.dataset.pick);
      el.disabled=!g().enabled || muted(el.closest("section").dataset.group);
    }
    for(const el of controls) {
      const k=el.dataset.key, [min,max,step,scale]=spec(k);
      if(isParam(k) && $("param-rows").hidden)continue;
      const raw=get(k)*scale;
      const value=k==="wheelHue"?Math.round(raw)%360:Number(raw.toFixed(step<1?2:0));
      const slider=el.querySelector("input"), field=el.lastElementChild;
      slider.value=value;
      const pos=100*(value-min)/(max-min), zero=min<0?50:0;
      el.style.setProperty("--from",Math.min(pos,zero)+"%");
      el.style.setProperty("--to",Math.max(pos,zero)+"%");
      el.classList.toggle("edited",value!==Math.round((typeof neutral[k]==="number"?neutral[k]:0)*scale));
      if(document.activeElement!==field) field.value=(value>0&&min<0?"+":"")+value.toFixed(step<1?2:0);
    }
    panel.querySelectorAll("[data-ch]").forEach(el=>press(el,state.activeCurveCh===el.dataset.ch));
    panel.querySelectorAll("[data-zone]").forEach(el=>press(el,state.activeWheelZone===el.dataset.zone));
    panel.querySelectorAll("[data-mix]").forEach(el=>press(el,mixing===el.dataset.mix));
    panel.querySelectorAll("[data-band]").forEach((el,i)=>{
      press(el,i===state.activeHslIdx);
      el.classList.toggle("touched",["hslHue","hslSat","hslLum"].some(k=>g()[k][i]!==0));
    });
    $("band-title").textContent=bands[state.activeHslIdx]+(state.activeHslIdx===7?"":"色");
    $("mix-bands").style.setProperty("--band",bandColors[state.activeHslIdx]);
    $("mix-bands").hidden=mixing!=="bands";$("mix-point").hidden=mixing!=="point";
    const sampled=g().pointHue>=0;
    $("point-chip").style.background=sampled?"hsl("+g().pointHue+" "+100*g().pointSat+"% "+100*g().pointLum+"%)":"transparent";
    $("point-controls").hidden=!sampled;$("point-clear").disabled=!sampled;
    $("wheel-large").firstChild.dataset.wheel=state.activeWheelZone;
    $("wheel-large").firstChild.title=zones[state.activeWheelZone]+" · 双击归零";
    $("wheel-overview").hidden=!overview;$("wheel-large").hidden=overview;
    $("wheel-layout").textContent=overview?"放大当前":"三轮并排";
    for(const disc of panel.querySelectorAll(".disc")){
      const [x,y]=g()[disc.dataset.wheel];
      disc.classList.toggle("current",disc.dataset.wheel===state.activeWheelZone);
      disc.firstChild.style.left=(50+45*x)+"%";disc.firstChild.style.top=(50+45*y)+"%";
    }
    selected=clamp(selected,0,points().length-1);
    const [x,y]=points()[selected];
    $("curve-x").value=Math.round(x*255);$("curve-y").value=Math.round(y*255);
    $("curve-x").disabled=selected===0||selected===points().length-1;
    $("compare-box").classList.toggle("sampling",!!picker);
    $("clip-shadow-badge").classList.toggle("selected",!!(clip&1));
    $("clip-highlight-badge").classList.toggle("selected",!!(clip&2));
    local.sync();
    if(panel.dataset.mode==="global"&&!$("grade-curves").lastElementChild.hidden) draw();
  }
  function assign(slider,value) {
    slider.value=value;
    const k=slider.parentElement.dataset.key;
    put(k,Number(slider.value)/spec(k)[3]);
  }
  for (const el of controls) {
    const k=el.dataset.key, [min,max,step,scale]=spec(k);
    const slider=el.querySelector("input"), field=el.lastElementChild;
    slider.oninput=()=>assign(slider,slider.value);
    const reset=()=>assign(slider,typeof neutral[k]==="number"?neutral[k]*scale:0);
    slider.ondblclick=reset;
    el.firstChild.ondblclick=reset;
    field.onfocus=()=>field.select();
    field.onblur=()=>{
      const value=Number(field.value);
      if(field.value.trim() && Number.isFinite(value) && value!==Number(slider.value)) assign(slider,value);
      sync();
    };
    field.onkeydown=e=>{
      if(e.key==="Enter") field.blur();
      if(e.key==="Escape") {field.value=slider.value;field.blur();}
    };
    el.onkeydown=e=>{
      if(!["ArrowLeft","ArrowRight","ArrowUp","ArrowDown"].includes(e.key)) return;
      if(e.target===field && ["ArrowLeft","ArrowRight"].includes(e.key)) return;
      e.preventDefault(); e.stopPropagation();
      const dir=["ArrowUp","ArrowRight"].includes(e.key)?1:-1;
      assign(slider,Number(slider.value)+dir*step*(e.shiftKey?10:1));
      if(e.target===field) field.value=slider.value;
    };
    slider.onpointerdown=e=>{
      if(!e.altKey) return;
      e.preventDefault(); slider.setPointerCapture(e.pointerId);
      const start=Number(slider.value),x=e.clientX;
      slider.onpointermove=ev=>assign(slider,start+(ev.clientX-x)*(max-min)/slider.clientWidth/8);
      slider.onlostpointercapture=()=>{slider.onpointermove=null};
    };
  }
  const setOpen=(k,on)=>$("open-"+k).setAttribute("aria-expanded",String(on));
  function expand(k,on){
    if(solo&&on) for(const id of Object.keys(groups)) setOpen(id,false);
    setOpen(k,on);cancelPick();
    if(range && $("open-mixer").getAttribute("aria-expanded")==="false"){range=false;render(false);}
    sync();
    if(on) requestAnimationFrame(()=>$("grade-"+k).scrollIntoView({block:"nearest"}));
  }
  for(const id of Object.keys(groups)) {
    $("open-"+id).onclick=()=>expand(id,$("open-"+id).getAttribute("aria-expanded")!=="true");
    const eye=$("eye-"+id);
    eye.title="单击切换，按住临时对比";
    let timer,held=false;
    eye.onpointerdown=e=>{
      if(e.button!==0)return;
      held=false;eye.setPointerCapture(e.pointerId);
      timer=setTimeout(()=>{
        if(!eye.hasPointerCapture(e.pointerId))return;
        held=true;peek=id;eye.classList.add("peeking");render(false);
      },260);
    };
    const endPeek=()=>{
      clearTimeout(timer);
      if(peek===id){peek="";eye.classList.remove("peeking");render(false)}
    };
    eye.onlostpointercapture=endPeek;
    window.addEventListener("blur",endPeek);
    eye.onclick=e=>{
      if(held&&e.detail){held=false;return}
      cancelPick();
      g().muted=muted(id)?g().muted.filter(x=>x!==id):[...g().muted,id];
      update();
    };
    $("reset-"+id).onclick=()=>{
      cancelPick();
      for(const key of keysFor(id)) g()[key]=copy(neutral[key]);
      g().muted=g().muted.filter(k=>k!==id);
      if(id==="wheels") for(const z of Object.keys(zones)) wheelAngles[z]=0;
      update();
    };
  }
  $("grade-solo").onclick=()=>{solo=!solo; if(solo)expand(Object.keys(groups).find(k=>!$("grade-"+k).lastElementChild.hidden)||"light",true);sync();};
  $("sw-grade-enable").onclick=()=>{cancelPick();g().enabled=!g().enabled;update()};
  $("btn-reset-grading").onclick=()=>{cancelPick();state.grading=defaults();update();toast("已重置手工调色，可按 ⌘Z 撤销")};
  let copiedFrom=null;
  $("grade-copy").onclick=()=>{copiedFrom=state.photoId;clipboard=copy(g());$("grade-paste").disabled=false;toast("已复制手工调色")};
  $("grade-paste").onclick=()=>{if(clipboard){cancelPick();local.paste(clipboard,copiedFrom===state.photoId)}};
  const compare=$("grade-before");
  compare.onpointerdown=e=>{compare.setPointerCapture(e.pointerId);before=true;update(false)};
  compare.onlostpointercapture=()=>{if(before){before=false;update(false)}};
  compare.onkeydown=e=>{if(e.key==="Enter"&&!before){before=true;update(false)}};
  compare.onkeyup=()=>{if(before){before=false;update(false)}};
  window.addEventListener("blur",()=>{if(before){before=false;update(false)}});
  $("raw-clear").onclick=()=>{
    cancelPick();state.rawGray=null;sync();develop();toast("已恢复原白平衡和自动测光");
  };
  panel.addEventListener("click",e=>{
    const b=e.target.closest("button");if(!b)return;
    const {ch,zone:z,mix,band,pick:tool}=b.dataset;
    if(ch){cancelPick();selected=0;state.activeCurveCh=ch;sync()}
    if(z){state.activeWheelZone=z;if(z==="wheelGlobal")overview=false;sync()}
    if(mix){mixing=mix;cancelPick();update(false)}
    if(band!==undefined){state.activeHslIdx=Number(band);sync()}
    if(tool) {
      const next=picker===tool?"":tool;
      cancelPick();picker=next;
      if(picker) {
        if(!state.hasPhoto){cancelPick();toast("请先导入照片");sync();return}
        if(state.splitCompare)$("btn-compare").click();
        toast(picker==="raw"?"点选同光线下的 18% 灰卡，将锁定曝光与白平衡。Esc 取消":picker==="wb"?"在照片中点击中性灰，Esc 取消":"在照片中点击取样，Esc 取消");
      }
      sync();
    }
  });
  $("wheel-layout").onclick=()=>{overview=!overview;if(overview&&state.activeWheelZone==="wheelGlobal")state.activeWheelZone="wheelMidtones";sync()};
  $("btn-reset-wheel").onclick=()=>{g()[state.activeWheelZone]=[0,0,0];wheelAngles[state.activeWheelZone]=0;update()};
  panel.querySelectorAll(".disc").forEach(el=>{
    const move=e=>{
      const rect=el.getBoundingClientRect();
      const x=((e.clientX-rect.left)/rect.width-.5)/.45,y=((e.clientY-rect.top)/rect.height-.5)/.45;
      const length=Math.max(1,Math.hypot(x,y));
      zone()[0]=x/length;zone()[1]=y/length;update();
    };
    el.onpointerdown=e=>{state.activeWheelZone=el.dataset.wheel;el.setPointerCapture(e.pointerId);move(e)};
    el.onpointermove=e=>{if(el.hasPointerCapture(e.pointerId))move(e)};
    el.ondblclick=()=>$("btn-reset-wheel").click();
  });
  $("btn-reset-hsl").onclick=()=>{for(const k of ["hslHue","hslSat","hslLum"])g()[k][state.activeHslIdx]=0;update()};
  $("point-clear").onclick=()=>{for(const k of pointKeys)g()[k]=neutral[k];update()};
  $("range-view").onclick=()=>{range=!range;update(false)};
  const canvas=$("curve-canvas");
  const pointPos=e=>{
    const r=canvas.getBoundingClientRect();
    return [clamp((e.clientX-r.left)/r.width),clamp(1-(e.clientY-r.top)/r.height)];
  };
  function addPoint(x,y){
    const pts=points();
    let nearest=0;
    pts.forEach(([a],i)=>{if(Math.abs(a-x)<Math.abs(pts[nearest][0]-x))nearest=i});
    if(Math.abs(x-pts[nearest][0])<1/255){selected=nearest;sync();return}
    if(pts.length>=16){toast("每条曲线最多 16 个点");return}
    selected=pts.findIndex(p=>p[0]>x);
    pts.splice(selected,0,[x,y]);update();
  }
  function movePoint(x,y){
    const pts=points(),i=selected;
    pts[i]=[i===0?0:i===pts.length-1?1:clamp(x,pts[i-1][0]+1/255,pts[i+1][0]-1/255),clamp(y)];
    update();
  }
  canvas.onpointerdown=e=>{
    const [x,y]=pointPos(e);
    const hit=points().findIndex(([a,b])=>Math.hypot((a-x)*canvas.clientWidth,(b-y)*canvas.clientHeight)<10);
    if(hit<0){if(points().length>=16){toast("每条曲线最多 16 个点");return} addPoint(x,y)}
    else {selected=hit;sync()}
    canvas.setPointerCapture(e.pointerId);
  };
  canvas.onpointermove=e=>{if(canvas.hasPointerCapture(e.pointerId))movePoint(...pointPos(e))};
  canvas.ondblclick=()=>{if(selected>0&&selected<points().length-1){points().splice(selected,1);selected--;update()}};
  for(const id of ["curve-x","curve-y"]){
    $(id).onchange=()=>movePoint(Number($("curve-x").value)/255,Number($("curve-y").value)/255);
    $(id).onkeydown=e=>{if(e.key==="Enter")$(id).blur()};
  }
  $("parametric").onclick=()=>{const el=$("param-rows");el.hidden=!el.hidden;press($("parametric"),!el.hidden);sync()};
  function preset(key) {
    const strength={linear:0,soft:-.04,medium:.055,strong:.105}[key];
    if(strength==null)return;
    g()[state.activeCurveCh]=strength?[[0,0],[.25,.25-strength],[.75,.75+strength],[1,1]]:[[0,0],[1,1]];
    selected=0;$("curve-style").value="";update();
  }
  $("btn-reset-curve").onclick=()=>preset("linear");
  $("curve-style").onchange=e=>preset(e.target.value);
  function cancelPick(){picker="";token++;$("compare-box").classList.remove("sampling")}
  $("compare-box").addEventListener("pointerdown",e=>{
    if(!picker || state.spaceHeld || state.loadingPhotoId)return;
    const rect=$("film-photo").getBoundingClientRect(),ins=state.frameInset||{};
    const x=((e.clientX-rect.left)/rect.width-(ins.left||0))/(1-(ins.left||0)-(ins.right||0));
    const y=((e.clientY-rect.top)/rect.height-(ins.top||0))/(1-(ins.top||0)-(ins.bottom||0));
    if(x<0||x>1||y<0||y>1){toast("请选择照片内部");return}
    const curveStage=state.activeCurveCh==="curveLuma"?3:state.activeCurveCh==="curveLight"?6:5;
    const [u,v]=window.KomaGeometry.current(state).toSource([x,y]);
    post("gradeSample",{stage:{wb:1,raw:9,mixer:2,curve:curveStage}[picker],token:++token,x:u,y:v,photoId:state.photoId,grading:g()});
  });
  function sample({rgb,photoId,token:id}){
    if(typeof id==="string")return local.sample(id,photoId,rgb);
    if(id!==token||!picker||photoId!==state.photoId||state.loadingPhotoId)return;
    const tool=picker;cancelPick();
    if(tool==="raw"){
      if(!state.isRaw || state.filmDisabled || state.renderVersion<7){sync();return}
      if(!Array.isArray(rgb) || rgb.length!==3 || !rgb.every(x=>Number.isFinite(x)&&x>=.012&&x<=.95)){
        toast("灰卡过亮或过暗，请重新取样");sync();return;
      }
      state.rawGray=rgb.map(x=>Number(x.toFixed(7)));sync();develop();
      toast("已按 18% 灰卡锁定曝光和白平衡");return;
    }
    const [r,green,b]=rgb,hi=Math.max(...rgb),lo=Math.min(...rgb),d=hi-lo;
    const linear=rgb.map(c=>c<=.04045?c/12.92:((c+.055)/1.055)**2.4);
    if(tool==="wb"){
      if(lo<.03||hi>.985){toast("样本过亮或过暗，请重新选择中性灰");sync();return}
      const [R,G,B]=linear.map(Math.log2);
      g().temp=clamp((B-R)/.48,-1,1);
      g().tint=clamp((G-(R+B)/2)/.18,-1,1);
      update();toast("已按中性灰校正成片色偏");return;
    }
    if(tool==="curve"){
      const index=["curveR","curveG","curveB"].indexOf(state.activeCurveCh);
      const [R,G,B]=linear;
      const L=.2104542553*Math.cbrt(.41222147*R+.53633254*G+.05144599*B)+.793617785*Math.cbrt(.2119035*R+.68069955*G+.10739696*B)-.004072047*Math.cbrt(.08830246*R+.28171884*G+.6299787*B);
      const x=state.activeCurveCh==="curveLight" ? L : index<0 ? .2126*r+.7152*green+.0722*b : rgb[index];
      addPoint(clamp(x),spline(points(),x));return;
    }
    if(d<.014){toast("样本接近灰色，请选取更鲜明的颜色");sync();return}
    const hue=((hi===r?(green-b)/d:hi===green?2+(b-r)/d:4+(r-green)/d)*60+360)%360;
    if(mixing==="bands"){
      const dist=hues.map(h=>Math.min(Math.abs(hue-h),360-Math.abs(hue-h)));
      state.activeHslIdx=dist.indexOf(Math.min(...dist));sync();toast("已选择"+bands[state.activeHslIdx]+"色");
    } else {
      Object.assign(g(),{pointHue:hue,pointSat:d/(1-Math.abs(hi+lo-1)),pointLum:(hi+lo)/2});update();
    }
  }
  function toggleClip(flag){
    if(!state.hasPhoto || state.inspectorTab!=="color")return;
    local.hideOverlay();
    clip=flag===3?(clip===3?0:3):clip^flag;range=false;update(false);
  }
  for(const [key,flag] of [["shadow",1],["highlight",2]]) {
    const badge=$("clip-"+key+"-badge");
    badge.onclick=()=>toggleClip(flag);
    badge.title+=(flag===1?" · 蓝色":" · 红色")+"，微调面板中点击切换，J 同时查看";
  }
  window.addEventListener("keydown",e=>{
    if(state.inspectorTab!=="color"||state.catalogOpen||document.body.classList.contains("grid-mode"))return;
    if(e.key==="Escape" && (picker||view())){cancelPick();clip=0;range=false;before=false;update(false)}
    if(!e.metaKey&&!e.altKey&&!e.ctrlKey&&!e.repeat&&e.key.toLowerCase()==="j"&&!e.target.matches("input[type=text], input[type=number]"))toggleClip(3);
  });
  // The histogram shares the light controls, including their undo gesture.
  const hist=$("hist-canvas");
  const regions=["blacks","shadows","exposureEv","highlights","whites"];
  let drag=null;
  const region=e=>regions[clamp(Math.floor(5*(e.clientX-hist.getBoundingClientRect().left)/hist.clientWidth),0,4)];
  function hint(key) {
    document.querySelector(".hist-title").textContent=key?names[key]+"  "+$("gval-"+key).value:"RGB · 直方图";
    for(const k of regions) $("gsl-"+k).parentElement.classList.toggle("targeted",key===k);
  }
  const canDrag=()=>state.inspectorTab==="color"&&state.hasPhoto&&g().enabled&&!muted("light");
  hist.onpointerdown=e=>{
    if(!canDrag())return;
    hist.setPointerCapture(e.pointerId);
    const key=region(e);
    drag={key,x:e.clientX,value:get(key)};
    hint(key);
  };
  hist.onpointermove=e=>{
    if(!canDrag())return;
    if(drag){
      const delta=(e.clientX-drag.x)/hist.clientWidth*(e.altKey ? .25 : 2);
      assign($("gsl-"+drag.key),drag.value*spec(drag.key)[3]+delta*spec(drag.key)[1]);
    }
    hint(drag?.key||region(e));
  };
  hist.onpointerleave=()=>{if(!drag)hint(null)};
  hist.onlostpointercapture=()=>{drag=null;hint(null)};
  hist.ondblclick=e=>{if(canDrag())assign($("gsl-"+region(e)),0)};
  hist.title="在色彩微调中横向拖动黑色、阴影、曝光、高光或白色区域";
  const resize=document.createElement("div");
  resize.id="grade-resize";resize.title="拖动改变宽度，双击复位";$("inspector").append(resize);
  const width=v=>{document.body.style.setProperty("--grade-width",clamp(v,304,438)+"px");lenses();draw()};
  resize.onpointerdown=e=>resize.setPointerCapture(e.pointerId);
  resize.onpointermove=e=>{if(resize.hasPointerCapture(e.pointerId))width($("inspector").getBoundingClientRect().right-e.clientX)};
  resize.ondblclick=()=>width(334);
  function leave(refresh){
    const old=view();local.leave();cancelPick();range=before=false;clip=0;peek="";hint(null);
    if(refresh&&old)render(false);
    sync();
  }
  return {sync,sample,view,previewGrade,leave,selection:local.selection,resetPhoto:local.resetPhoto,presets:local.presets,position:local.position,onReferenceAnalyzed:local.onReferenceAnalyzed,agentPresets:local.agentPresets,selected:()=>selected};
};
