// Image-space masks and reusable Stage C recipes. Tool state stays out of the catalog.
window.KomaLocal=function({state,defaults,post,toast,update,render,applyLook,resetTools}) {
  const $=id=>document.getElementById(id), panel=$("pane-color");
  const clamp=(v,a=0,b=1)=>Math.max(a,Math.min(b,v));
  const copy=v=>JSON.parse(JSON.stringify(v));
  const kinds=["画笔","线性","径向","亮度","颜色","主体","天空"];
  const glyphs=[
    "M4 17c4-1 1-5 6-4l2 2c0 4-4 5-8 4z M10 13l8-10a2 2 0 012 2l-8 10",
    "M3 5h18 M3 12h18 M3 19h18 M12 5v14",
    "M2 12a10 7 0 1020 0 10 7 0 10-20 0 M10 12h4 M12 10v4",
    "M3 12a9 9 0 1018 0 9 9 0 10-18 0 M12 3v18 M15 6v12 M18 9v6",
    "M5 16l10-10 3 3-10 10-5 2z M13 4l7 7 M16 6l3-3a2 2 0 013 3l-3 3"
  ];
  const neutral={ev:0,contrast:0,highlights:0,shadows:0,temp:0,tint:0,saturation:0};
  const base={...neutral,enabled:true,inverse:false,opacity:1,feather:.65,
    x:.5,y:.5,u:.27,v:.34,low:.55,high:1,red:.8,green:.4,blue:.18,tolerance:.12};
  const brushDefaults={radius:.06,softness:.65,flow:1}, brush={...brushDefaults};
  const rows={
    radius:["半径",.5,30,.5],softness:["柔边",0],flow:["流量",1],
    low:["亮度下限",0],high:["亮度上限",0],tolerance:["颜色范围",1,50],
    feather:["羽化",0],opacity:["不透明度",0],ev:["曝光",-4,4,.01,1],
    contrast:["对比度"],highlights:["高光"],shadows:["阴影"],temp:["色温"],tint:["色调"],saturation:["饱和度"]
  };
  const masks=()=>state.grading.masks, current=()=>masks()[index];
  let photo=null, index=0, mode="global", tool="shape", overlay=false, gesture=null, cursor=null;
  let pending=null, serial=0, preview=null, stored=[], saving=false, archived=false;
  const pressed=(el,on)=>el.setAttribute("aria-pressed",String(!!on));
  const button=(id,text,title=text)=>`<button id="${id}" title="${title}">${text}</button>`;
  const sliders=keys=>keys.map(key=>{
    const [label,min=-100,max=100,step=1]=rows[key];
    return `<div class="adjust" id="row-${key}"><label for="local-${key}" title="双击复位">${label}</label>
      <input id="local-${key}" type="range" min="${min}" max="${max}" step="${step}">
      <input id="num-${key}" type="text" aria-label="${label}数值"></div>`;
  }).join("");
  panel.querySelector(".grade-tools").insertAdjacentHTML("afterend",`
    <nav id="grade-tabs" aria-label="调色工具">${button("tab-global","全局")}${button("tab-local","局部")}${button("tab-presets","风格")}</nav>
    <div id="selection-progress" hidden role="status"><span></span>${button("selection-cancel","取消")}</div>
    <div id="local-tools" hidden>
      <div class="local-head">新建蒙版 <small id="mask-count"></small></div>
      <div id="smart-add">
        ${button("add-mask-5",'<svg viewBox="0 0 24 24"><path d="M3 8V4h4m10 0h4v4m0 8v4h-4M7 20H3v-4"/><circle cx="12" cy="9" r="3.3"/><path d="M6.5 18a5.5 5.5 0 0 1 11 0"/></svg>选择主体',"使用本机 AI 识别前景主体")}
        ${button("add-mask-6",'<svg viewBox="0 0 24 24"><path d="M4 17a4 4 0 0 1 2-7.5 5.5 5.5 0 0 1 10.6-1A4.5 4.5 0 0 1 18 17ZM6 21h12"/></svg>选择天空',"使用本机 AI 识别天空")}
      </div>
      <div id="mask-add">${kinds.slice(0,5).map((name,i)=>button("add-mask-"+i,`<svg viewBox="0 0 24 24"><path d="${glyphs[i]}"/></svg>${name}`,"新建"+name+"蒙版")).join("")}</div>
      <p id="mask-empty"></p>
      <div id="mask-edit">
        <div class="line"><select id="mask-list" aria-label="选择蒙版"></select>
          ${button("mask-show","显示","启用或停用当前蒙版")}${button("mask-duplicate","复制")}${button("mask-remove","移除","移除当前蒙版，可撤销")}</div>
        <div class="line"><input class="local-name" id="mask-name" type="text" maxlength="32" aria-label="蒙版名称">
          ${button("mask-invert","反选")}${button("mask-overlay","叠加","显示红色选区 · O")}</div>
        <div id="mask-controls">
          <div class="local-segment">${button("tool-shape","调整")}${button("tool-add","涂抹")}${button("tool-erase","擦除")}</div>
          <p id="mask-hint"></p>
          <div id="shape-controls">
            <div class="line" id="color-sample"><i></i>${button("pick-local","从照片取色")}</div>
            ${sliders(["low","high","tolerance","feather"])}
          </div>
          <div id="brush-controls">${sliders(Object.keys(brush))}
            <div class="line" id="stroke-actions"><small></small>${button("clear-strokes","清除笔触","保留基础选区和调节，可撤销")}</div>
          </div>
          <div class="local-head">局部调节 ${button("reset-local","复位","仅复位局部调节")}</div>
          ${sliders(["opacity",...Object.keys(neutral)])}
        </div>
      </div>
    </div>
    <div id="preset-tools" hidden>
      <div class="look-section-card" id="ref-match-card">
        <div class="local-head" style="margin-top:0">参考图一键仿色 <small>拖入或点选参考图</small></div>
        <div class="ref-dropzone" id="ref-dropzone" tabindex="0" role="button" aria-label="拖入或选择参考图进行智能仿色">
          <strong>拖入参考图 / 点击选择照片</strong>
          <span>自动匹配王牌底片、影调反差、三分区色偏与黑柔直闪</span>
        </div>
        <div class="ref-result" id="ref-result" hidden>
          <div class="ref-preview-row">
            <img class="ref-thumb" id="ref-thumb" alt="参考图缩略图" />
            <div class="ref-meta">
              <div class="ref-name" id="ref-name"></div>
              <div class="ref-swatches" id="ref-swatches"></div>
              <div class="ref-tags" id="ref-tags"></div>
            </div>
          </div>
          <div class="ref-proposals" id="ref-proposals"></div>
          <p class="ref-prop-desc" id="ref-prop-desc"></p>
          <div class="look-strength-row">
            <label for="ref-strength">仿色强度</label>
            <input type="range" id="ref-strength" min="20" max="100" step="5" value="100" />
            <span id="ref-strength-val">100%</span>
          </div>
          <label class="preset-option" style="margin-top:0"><input type="checkbox" id="ref-ai-subject"> 自动叠加 AI 主体提亮（直闪立体感）</label>
          <div class="look-actions-row">
            <button type="button" class="ref-apply-btn" id="ref-apply">应用所选方案</button>
            <button type="button" id="ref-repick">换参考图</button>
          </div>
        </div>
      </div>

      <div class="local-head">一体化王牌风格 <small>点击套用 · 按住预览</small></div>
      <div class="look-strength-row">
        <label for="look-strength">风格强度</label>
        <input type="range" id="look-strength" min="20" max="100" step="5" value="100" />
        <span id="look-strength-val">100%</span>
      </div>
      <label class="preset-option" style="margin-top:2px;margin-bottom:6px"><input type="checkbox" id="look-with-mount" checked> 联动推荐装裱与日期后背</label>
      <div class="look-grid" id="look-grid"></div>

      <div class="local-head">保存我的风格</div>
      <div class="line"><input class="local-name" type="text" maxlength="40" id="preset-name" placeholder="风格或预设名称" aria-label="预设名称">${button("preset-save","保存为新预设")}</div>
      <label class="preset-option"><input type="checkbox" id="preset-full" checked> 同时保存胶片底片与装裱</label>
      <label class="preset-option" style="margin-top:4px"><input type="checkbox" id="preset-masks"> 同时保存局部蒙版</label>
      <p>点击风格后全部底层滑杆仍可自由微调，⌘Z 一键撤销。</p>
      <div class="local-head">我的预设 ${button("preset-archive","已归档")}</div>
      <div id="preset-list"></div>
      <div class="local-head">基础调色预设 <small>仅调色层 · 按住「预览」</small></div>
      <div id="preset-builtins"></div>
    </div>`);
  const canvas=document.createElement("canvas");
  canvas.id="mask-canvas";canvas.hidden=true;$("compare-box").append(canvas);
  const ctx=canvas.getContext("2d");
  const countPoints=list=>list.reduce((n,m)=>n+m.strokes.reduce((s,b)=>s+b.points.length,0),0);
  const active=()=>mode==="local"&&state.inspectorTab==="color"&&state.hasPhoto&&!state.loadingPhotoId&&
    !state.spaceHeld&&!state.splitCompare&&state.grading.enabled&&current()?.enabled;
  // Selections are computed on the oriented original, so a single photo can reuse
  // its result across grades. Never apply an asynchronous result after switching.
  let job=null,seq=0;
  const recognized=new Map();
  function busy(){
    $("selection-progress").hidden=!job;
    if(job)$("selection-progress").firstElementChild.textContent="正在识别"+kinds[job.kind]+"…";
    $("smart-add").inert=!!job;
  }
  function stopSelection(){
    if(!job)return;
    clearTimeout(job.timer);job=null;
    post("cancelSelection");busy();
  }
  $("selection-cancel").onclick=stopSelection;
  function identify(kind,done,owner=null){
    stopSelection();
    if(!state.hasPhoto||state.loadingPhotoId)return toast("请先打开照片");
    if(recognized.has(kind))return done(recognized.get(kind));
    const token=++seq,photoId=state.photoId;
    const timer=setTimeout(()=>{if(job?.token===token){stopSelection();toast("识别超时，请重试")}},45000);
    job={token,photoId,kind,done,owner,timer,grade:state.grading};
    busy();if(!owner||owner==="apply")panel.scrollTop=0;
    post("selectRegion",{kind,token,photoId});
  }
  function selection({token,photoId,kind,raster,reason}){
    if(!job||job.token!==token||job.kind!==kind||photoId!==job.photoId)return;
    const request=job;
    clearTimeout(job.timer);job=null;busy();
    if(state.photoId!==photoId||state.loadingPhotoId||state.grading!==request.grade)return;
    if(!raster){
      const note=request.owner?"已保留原调色。":"";
      return toast(note+(reason||"没有识别到"+kinds[kind]+"，可用画笔手动选择"));
    }
    recognized.set(kind,raster);
    request.done(raster);
  }
  // Templates carry adjustments, never another photo's silhouette or retouch strokes.
  function portable(grade){
    const result=copy(grade);
    for(const m of result.masks||[])if(m.kind>=5){delete m.raster;m.strokes=[]}
    return result;
  }
  function resolve(grade,done,owner="apply"){
    stopSelection();
    const next=grade.masks?.find(m=>m.kind>=5&&!m.raster);
    if(!next)return done(grade);
    identify(next.kind,raster=>{
      for(const m of grade.masks)if(m.kind===next.kind)m.raster=raster;
      resolve(grade,done,owner);
    },owner);
  }
  function paste(grade,samePhoto){
    resolve(samePhoto?copy(grade):portable(grade),result=>{
      state.grading=result;choose(0);update();toast("已粘贴手工调色，保留胶卷与装裱");
    });
  }
  window.addEventListener("keydown",e=>{if(job&&e.key==="Escape")stopSelection()});
  function leave(){
    stopSelection();
    overlay=false;pending=preview=gesture=cursor=null;
    canvas.hidden=true;
  }
  function choose(i,show=false) {
    pending=gesture=cursor=null;guides=true;
    index=Math.max(0,i);overlay=show;
    tool=current()?.kind===0?"add":"shape";
  }
  for(const k of ["global","local","presets"]) $("tab-"+k).onclick=()=>{
    leave();resetTools();mode=k;panel.scrollTop=0;update(false);
  };
  function add(kind,clone=false,raster=null){
    if(!state.hasPhoto||state.loadingPhotoId)return toast("请先打开照片");
    const list=masks();
    if(list.length>=12)return toast("每张照片最多 12 张蒙版");
    if(!clone&&kind>=5&&!raster)return identify(kind,value=>add(kind,false,value));
    const m=clone?copy(current()):{...base,kind,strokes:[],name:kinds[kind]+" "+(list.length+1)};
    if(raster)Object.assign(m,{raster,feather:0});
    if(clone)m.name+=" 副本";
    else if(kind===1)Object.assign(m,{x:.5,y:.18,u:.5,v:.72,feather:1});
    if(countPoints([...list,m])>16000)return toast("照片的笔触点数已达上限");
    state.grading.enabled=true;list.push(m);choose(list.length-1,true);
    if(!clone&&kind===4)tool="sample";
    resetTools();update();
  }
  kinds.forEach((_,i)=>$("add-mask-"+i).onclick=()=>add(i));
  $("mask-list").onchange=e=>{choose(+e.target.value,overlay);update(false)};
  $("mask-name").onchange=e=>{current().name=e.target.value.trim()||current().name;update()};
  $("mask-show").onclick=()=>{current().enabled=!current().enabled;update()};
  $("mask-duplicate").onclick=()=>add(current().kind,true);
  $("mask-remove").onclick=()=>{masks().splice(index,1);choose(Math.min(index,masks().length-1));update()};
  $("mask-invert").onclick=()=>{current().inverse=!current().inverse;update()};
  $("mask-overlay").onclick=()=>{resetTools();overlay=!overlay;update(false)};
  $("clear-strokes").onclick=()=>{current().strokes=[];update()};
  $("reset-local").onclick=()=>{Object.assign(current(),neutral,{opacity:1});overlay=false;update()};
  for(const k of ["shape","add","erase","sample"]) $(k==="sample"?"pick-local":"tool-"+k).onclick=()=>{
    tool=k==="sample"&&tool==="sample"?"shape":k;
    pending=cursor=null;sync();
  };
  function sync(){
    if(job&&job.grade!==state.grading)stopSelection();
    if(photo!==state.photoId){recognized.clear();photo=state.photoId;choose(0)}
    panel.dataset.mode=mode;
    for(const k of ["global","local","presets"])pressed($("tab-"+k),k===mode);
    $("grade-solo").hidden=mode!=="global";
    $("local-tools").hidden=mode!=="local";$("preset-tools").hidden=mode!=="presets";
    $("preset-save").disabled=saving||!stored||!state.hasPhoto;
    if(mode!=="local"){canvas.hidden=true;return}
    const list=masks();
    if(!list[index])choose(list.length-1);
    const m=current();
    if(gesture&&gesture.m!==m)gesture=cursor=null;
    $("mask-overlay").disabled=!m?.enabled;
    $("mask-count").textContent=list.length+" / 12";
    $("mask-edit").hidden=!m;
    $("mask-empty").hidden=!!m&&state.grading.enabled&&!state.splitCompare;
    $("mask-empty").textContent=!state.hasPhoto?"请先打开一张照片。":state.splitCompare?"关闭分屏对比后可在照片上编辑。":
      !state.grading.enabled?"启用上方的微调后可编辑蒙版。":"选择工具创建蒙版，再在照片上调整范围。";
    $("mask-edit").inert=!state.grading.enabled;
    if(!m){position();return}
    if((!m.kind&&tool==="shape")||(m.kind!==4&&tool==="sample"))tool=m.kind?"shape":"add";
    position();
    const select=$("mask-list");
    const labels=list.map((l,i)=>(l.enabled?"":"已停用 · ")+(i+1)+"  "+l.name);
    if(select.dataset.labels!==JSON.stringify(labels)){
      select.replaceChildren(...labels.map((label,i)=>new Option(label,i)));select.dataset.labels=JSON.stringify(labels);
    }
    select.value=index;
    if(document.activeElement!==$("mask-name"))$("mask-name").value=m.name;
    pressed($("mask-show"),m.enabled);pressed($("mask-invert"),m.inverse);pressed($("mask-overlay"),overlay);
    $("mask-show").textContent=m.enabled?"显示":"隐藏";
    $("mask-controls").inert=!m.enabled;$("mask-controls").classList.toggle("inactive",!m.enabled);
    $("tool-shape").hidden=!m.kind;$("tool-shape").textContent=kinds[m.kind];
    for(const k of ["shape","add","erase"])pressed($("tool-"+k),tool===k||k==="shape"&&tool==="sample");
    const painting=tool==="add"||tool==="erase";
    $("stroke-actions").hidden=!m.strokes.length;
    $("stroke-actions").firstElementChild.textContent=m.strokes.length+" 笔";
    $("brush-controls").hidden=!painting;$("shape-controls").hidden=painting;
    $("mask-hint").title="O 显示选区 · H 显示控制点 · Esc 取消";
    $("mask-hint").textContent=painting?"拖动绘制 · 按住 ⌥ 切换涂擦 · [ ] 调半径":
      m.kind>=5?"已选择"+kinds[m.kind]+" · 可用涂抹和擦除修边，按 O 查看选区。":
      ["","拖动两端调方向和过渡，拖中心移动。","拖中心移动，拖边缘调大小，空白处拖出新椭圆。","调整亮度上下限，羽化可柔化边缘。",tool==="sample"?"点击照片取色 · Esc 取消":"调整范围以包含更多相近色。"][m.kind];
    $("row-low").hidden=$("row-high").hidden=m.kind!==3;
    $("color-sample").hidden=$("row-tolerance").hidden=m.kind!==4;
    $("color-sample").firstElementChild.style.background="rgb("+[m.red,m.green,m.blue].map(n=>Math.round(n*255)).join(",")+")";
    pressed($("pick-local"),tool==="sample");
    for(const key of Object.keys(rows))syncRow(key);
  }
  function syncRow(key){
    const slider=$("local-"+key), number=$("num-"+key),scale=rows[key][4]||100;
    slider.value=(key in brush?brush:current())[key]*scale;
    const v=+slider.value,min=+slider.min,max=+slider.max;
    if(document.activeElement!==number)number.value=key==="ev"?v.toFixed(2):String(v);
    const pos=x=>(x-min)/(max-min)*100+"%";
    slider.style.setProperty("--from",pos(Math.max(min,Math.min(0,v))));
    slider.style.setProperty("--to",pos(Math.max(min,Math.max(0,v))));
    slider.parentElement.classList.toggle("edited",v!==Math.round((brushDefaults[key]??base[key])*scale));
  }
  for(const key of Object.keys(rows)){
    const slider=$("local-"+key),number=$("num-"+key),scale=rows[key][4]||100;
    slider.oninput=()=>{
      const v=+slider.value/scale;
      if(key in brush){brush[key]=v;syncRow(key);paint();return}
      const m=current();
      m[key]=key==="low"?Math.min(v,m.high):key==="high"?Math.max(v,m.low):v;
      if(key in neutral)overlay=false;
      update();
    };
    number.onchange=()=>{if(Number.isFinite(+number.value)){slider.value=+number.value;slider.oninput()}number.value=slider.value};
    number.onkeydown=e=>{if(e.key==="Enter")number.blur();if(e.key==="Escape"){number.value=slider.value;number.blur()}};
    slider.ondblclick=slider.previousElementSibling.ondblclick=()=>{
      slider.value=(key==="feather"&&current().kind>=5?0:brushDefaults[key]??base[key])*scale;slider.oninput();
    };
  }

  // The canvas follows the unframed image. Never bake handles into preview or export pixels.
  let W=0,H=0,guides=true;
  function position(){
    canvas.hidden=!active();
    if(canvas.hidden)gesture=cursor=null;
    if(canvas.hidden)return;
    const a=state.frameInset||{};
    Object.assign(canvas.style,{left:(a.left||0)*100+"%",top:(a.top||0)*100+"%",
      width:(1-(a.left||0)-(a.right||0))*100+"%",height:(1-(a.top||0)-(a.bottom||0))*100+"%"});
    const dpr=window.devicePixelRatio||1;
    // Use unscaled layout dimensions so CSS zoom/pan transforms stay 1:1 aligned with #film-photo.
    W=canvas.clientWidth||canvas.getBoundingClientRect().width;
    H=canvas.clientHeight||canvas.getBoundingClientRect().height;
    if(canvas.width!==Math.round(W*dpr)||canvas.height!==Math.round(H*dpr)){
      canvas.width=Math.round(W*dpr);canvas.height=Math.round(H*dpr);ctx.setTransform(dpr,0,0,dpr,0,0);
    }
    paint();
  }
  new ResizeObserver(position).observe($("compare-box"));
  // Masks live in original-image coordinates, even after reframing.
  const projection=()=>window.KomaGeometry.current(state);
  const pixel=p=>{const [x,y]=projection().toView(p);return [x*W,y*H]};
  const distance=(a,b)=>{const p=pixel(a),q=pixel(b);return Math.hypot(p[0]-q[0],p[1]-q[1])};
  function handles(m){
    const {x,y,u,v}=m;
    if(m.kind===1)return [[x,y],[u,v],[(x+u)/2,(y+v)/2]];
    if(m.kind===2)return [[x+u,y],[x,y+v],[x,y],[x-u,y],[x,y-v]];
    return [];
  }
  function paint(){
    if(canvas.hidden||!W||!H)return;
    ctx.clearRect(0,0,W,H);
    const m=gesture?.draft||current();
    if(!m)return;
    const ring=(x,y,r,fill)=>{
      ctx.beginPath();ctx.arc(x,y,r,0,Math.PI*2);
      if(fill){ctx.fillStyle=fill;ctx.fill()}
      ctx.lineWidth=2.5;ctx.strokeStyle="#000a";ctx.stroke();
      ctx.lineWidth=1;ctx.strokeStyle="#fff";ctx.stroke();
    };
    const g=projection(),short=Math.min(g.w,g.h);
    function path(fn,count=48) {
      ctx.beginPath();
      for(let i=0;i<=count;i++){
        const p=pixel(fn(i/count));
        if(i===0)ctx.moveTo(...p);else ctx.lineTo(...p);
      }
      ctx.stroke();
    }
    const ellipse=(x,y,u,v)=>path(t=>[x+Math.cos(2*Math.PI*t)*u,y+Math.sin(2*Math.PI*t)*v],80);
    const s=short*W/g.width;
    if(gesture?.stroke){
      const b=gesture.stroke,pts=b.points;
      ctx.beginPath();ctx.moveTo(...pixel(pts[0]));
      for(const p of pts)ctx.lineTo(...pixel(p));
      ctx.lineWidth=s*b.radius*2;ctx.lineJoin=ctx.lineCap="round";
      ctx.strokeStyle=gesture.erase?"#74ceff35":"#ff204f30";ctx.stroke();
    }
    if(cursor&&(tool==="add"||tool==="erase")){
      const [x,y]=cursor;
      for (const radius of [brush.radius,brush.radius*(1-brush.softness)]) {
        ctx.lineWidth=2.5;ctx.strokeStyle="#000a";ellipse(x,y,short*radius/g.w,short*radius/g.h);
        ctx.lineWidth=1;ctx.strokeStyle="#fff";ellipse(x,y,short*radius/g.w,short*radius/g.h);
      }
    }
    if(tool!=="shape"||(!guides&&!gesture))return;
    const pts=handles(m).map(pixel);
    if(!pts.length)return;
    ctx.save();ctx.strokeStyle="#fffe";ctx.shadowColor="#000";ctx.shadowBlur=3;ctx.lineWidth=1;
    if(m.kind===1){
      const dx=(m.u-m.x)*g.w,dy=(m.v-m.y)*g.h,len=Math.max(Math.hypot(dx,dy),.001);
      path(t=>[m.x+(m.u-m.x)*t,m.y+(m.v-m.y)*t]);
      const nx=-dy/len*(g.w+g.h)/g.w,ny=dx/len*(g.w+g.h)/g.h;
      for(const [i,[x,y]] of handles(m).entries()){
        ctx.setLineDash(i===2?[4,4]:[]);
        path(t=>[x+nx*(2*t-1),y+ny*(2*t-1)]);
      }
    }else{
      for(const scale of [1,1-m.feather]){
        ellipse(m.x,m.y,m.u*scale,m.v*scale);ctx.setLineDash([4,4]);
      }
    }
    ctx.restore();
    pts.forEach(([x,y],i)=>ring(x,y,i===2?6:4,i===2?"#fff":"#222"));
  }
  function point(e){
    const r=canvas.getBoundingClientRect();
    return projection().toSource([clamp((e.clientX-r.left)/r.width),clamp((e.clientY-r.top)/r.height)]).map(v=>clamp(v));
  }
  canvas.onpointerdown=e=>{
    if(!active()||e.button!==0||gesture)return;
    const p=point(e),m=current();
    if(tool==="sample"){
      const token="mask-"+(++serial);
      pending={token,m};
      post("gradeSample",{token,photoId:state.photoId,x:p[0],y:p[1],stage:7,grading:state.grading});
      return;
    }
    const g={id:e.pointerId,origin:p,m,draft:{...m}};
    if(tool==="shape"){
      if(m.kind!==1&&m.kind!==2)return;
      g.hit=guides?handles(m).findIndex(h=>distance(p,h)<12):-1;
    }else{
      g.remaining=16000-countPoints(masks());
      if(!g.remaining)return toast("已达 16000 个笔触点，请精简蒙版");
      g.erase=(tool==="erase")!==e.altKey;
      g.stroke={...brush,flow:(g.erase!==!!m.inverse?-1:1)*brush.flow,points:[p]};
    }
    gesture=g;canvas.setPointerCapture(e.pointerId);paint();
  };
  function move(p){
    const {draft:d,origin:[a,b],m,hit,stroke,remaining}=gesture;
    const [x,y]=p;
    if(stroke){
      if(stroke.points.length<remaining&&distance(p,stroke.points.at(-1))>=1)stroke.points.push(p);
      return;
    }
    if(hit===2){
      const dx=clamp(x-a,-Math.min(m.x,m.kind===1?m.u:m.x),1-Math.max(m.x,m.kind===1?m.u:m.x));
      const dy=clamp(y-b,-Math.min(m.y,m.kind===1?m.v:m.y),1-Math.max(m.y,m.kind===1?m.v:m.y));
      d.x=m.x+dx;d.y=m.y+dy;
      if(m.kind===1){d.u=m.u+dx;d.v=m.v+dy}
    }else if(m.kind===1){
      if(hit===0){d.x=x;d.y=y}
      else {if(hit===-1){d.x=a;d.y=b}d.u=x;d.v=y}
    }else{
      if(hit===-1){d.x=a;d.y=b}
      if(hit!==1&&hit!==4)d.u=Math.max(.005,Math.abs(d.x-x));
      if(hit!==0&&hit!==3)d.v=Math.max(.005,Math.abs(d.y-y));
    }
  }
  // Render a transient copy through Metal. A canceled gesture never reaches history or disk.
  function draftGrade(){
    if(!gesture||gesture.m!==current()||!active())return preview;
    const {m,stroke,draft}=gesture;
    const layer=stroke?{...m,strokes:[...m.strokes,stroke]}:draft;
    return {...state.grading,masks:masks().map(v=>v===m?layer:v)};
  }
  canvas.onpointermove=e=>{
    cursor=point(e);
    if(gesture?.id===e.pointerId){move(cursor);render(false)}
    paint();
  };
  canvas.onpointerleave=()=>{cursor=null;paint()};
  function cancel(){const restore=!!gesture;gesture=cursor=null;paint();if(restore)render(false)}
  canvas.onlostpointercapture=canvas.onpointercancel=cancel;
  window.addEventListener("blur",cancel);
  canvas.onpointerup=e=>{
    if(gesture?.id!==e.pointerId||gesture.m!==current()||!active())return cancel();
    move(point(e));
    const {m,draft:d,stroke,remaining}=gesture;
    gesture=null;
    if(stroke){
      m.strokes.push(stroke);
      if(stroke.points.length===remaining)toast("已达到笔触点数上限");
    }else if(m.kind===1?distance([d.x,d.y],[d.u,d.v])>4:d.u*W>2&&d.v*H>2)Object.assign(m,d);
    update();
  };
  function sample(token,pid,rgb){
    if(!active()||pending?.token!==token||pending.m!==current()||pid!==state.photoId)return;
    const [red,green,blue]=rgb.map(n=>clamp(n));
    Object.assign(current(),{red,green,blue});pending=null;tool="shape";overlay=true;update();
  }
  window.addEventListener("keydown",e=>{
    if(mode!=="local"||state.inspectorTab!=="color"||state.catalogOpen||state.burstCompareOpen||state.diptychOpen||e.metaKey||e.ctrlKey||
      e.target.matches("input[type=text],textarea")||document.body.classList.contains("grid-mode")||document.body.classList.contains("light-table-mode"))return;
    if(e.key==="Escape"){
      cancel();pending=null;if(tool==="sample")tool="shape";
      overlay=false;update(false);return;
    }
    if(!active())return;
    if(e.key.toLowerCase()==="o"&&!e.repeat)$("mask-overlay").click();
    if(e.key.toLowerCase()==="h"&&!e.repeat){guides=!guides;paint();toast(guides?"已显示控制点":"已隐藏控制点 · H 恢复")}
    if(["[","]"].includes(e.key)){brush.radius=clamp(brush.radius+(e.key==="]"?.005:-.005),.005,.3);syncRow("radius");paint()}
  });

  const builtins=[
    {name:"柔光人像",grading:{contrast:-.08,highlights:-.24,shadows:.12,temp:.045,texture:-.11,vibrance:.08}},
    {name:"日光暖调",grading:{temp:.13,tint:.025,highlights:-.28,blacks:-.06,vibrance:.16,wheelHighlights:[.09,.07,0]}},
    {name:"冷影暖光",grading:{contrast:.12,shadows:.11,wheelShadows:[-.12,-.09,0],wheelHighlights:[.12,.08,0],saturation:-.06}},
    {name:"褪色低反差",grading:{curveLuma:[[0,.09],[.28,.29],[.74,.71],[1,.94]],saturation:-.14,vignetteAmount:-.13}},
    {name:"黑白纪实",grading:{saturation:-1,contrast:.21,shadows:.12,clarity:.18,highlights:-.22}}
  ];

  const curatedLooks=[
    {
      id:"y2k_flash", name:"千禧直闪", film:"Portra 400", tag:"直闪 · 黑柔",
      swatch:"linear-gradient(135deg,#f6c09f 0%,#3c2734 65%,#121319 100%)",
      edit:{
        recipeId:"portra400_documentary", userExposureEv:.10, userWarmth:.06, enableGrain:true,
        dateBack:true, dateStyle:0,
        grading:{contrast:.14,highlights:-.16,shadows:-.10,blacks:-.12,temp:.08,vibrance:.10,
          wheelShadows:[-.06,-.08,0],wheelHighlights:[.08,.04,0],
          mistAmount:.22,mistRadius:.42,mistThreshold:.58,mistWarmth:.16,
          flashAmount:.52,flashFalloff:.46,vignetteAmount:-.18}
      }
    },
    {
      id:"cool_flash", name:"冷感直闪", film:"Portra 400", tag:"蓝灰 · 粉肤",
      swatch:"linear-gradient(135deg,#f3bcc8 0%,#536a8a 62%,#1c2230 100%)",
      edit:{
        recipeId:"portra400_documentary", userExposureEv:.05, userWarmth:-.08, enableGrain:true,
        grading:{contrast:.11,highlights:-.18,shadows:.08,temp:-.06,tint:.06,saturation:-.08,
          wheelShadows:[-.14,-.10,0],wheelHighlights:[.06,-.03,0],
          curveLuma:[[0,.04],[.26,.25],[.75,.77],[1,.97]],
          mistAmount:.20,mistRadius:.46,mistThreshold:.55,mistWarmth:-.12,
          flashAmount:.46,flashFalloff:.50}
      }
    },
    {
      id:"airy_fuji", name:"日系空气", film:"PRO 400H", tag:"清透 · 轻雾",
      swatch:"linear-gradient(135deg,#c9f2ec 0%,#6ac4be 55%,#3b7578 100%)",
      edit:{
        recipeId:"pro400h_airy", userExposureEv:.25, userWarmth:-.05, enableGrain:true,
        grading:{exposureEv:.12,contrast:-.10,highlights:-.24,shadows:.22,whites:.08,temp:-.06,tint:-.03,vibrance:.08,
          wheelShadows:[-.08,.05,0],wheelHighlights:[-.04,.04,0],
          mistAmount:.18,mistRadius:.52,mistThreshold:.62,mistWarmth:-.08}
      }
    },
    {
      id:"gold_afternoon", name:"午后暖阳", film:"Gold 200", tag:"琥珀 · 暖调",
      swatch:"linear-gradient(135deg,#ffd37a 0%,#e09438 55%,#7c451c 100%)",
      edit:{
        recipeId:"gold200_vintage", userExposureEv:.10, userWarmth:.16, enableGrain:true,
        grading:{contrast:.04,highlights:-.24,shadows:.12,temp:.14,tint:.02,vibrance:.12,
          wheelHighlights:[.12,.09,0],wheelShadows:[.04,.02,0],
          mistAmount:.24,mistRadius:.55,mistThreshold:.54,mistWarmth:.35}
      }
    },
    {
      id:"neon_mist", name:"霓虹黑柔", film:"800T", tag:"黑柔 1/4",
      swatch:"linear-gradient(135deg,#ff6d5a 0%,#3a66c9 58%,#11192e 100%)",
      edit:{
        recipeId:"cinestill800t_cinema", userExposureEv:0, userWarmth:-.06, enableGrain:true,
        grading:{contrast:.12,highlights:-.14,shadows:.08,temp:-.08,vibrance:.12,
          wheelShadows:[-.14,-.04,0],wheelHighlights:[.10,.03,0],
          mistAmount:.44,mistRadius:.58,mistThreshold:.46,mistWarmth:.18,
          vignetteAmount:-.14}
      }
    },
    {
      id:"creamy_portrait", name:"奶油人像", film:"Portra 400", tag:"柔肤 · 柔光",
      swatch:"linear-gradient(135deg,#f8d6c2 0%,#d79982 60%,#7e544a 100%)",
      edit:{
        recipeId:"portra400_documentary", userExposureEv:.15, userWarmth:.06, enableGrain:true,
        grading:{contrast:-.09,highlights:-.26,shadows:.18,texture:-.12,temp:.06,tint:.03,vibrance:.06,
          mistAmount:.26,mistRadius:.50,mistThreshold:.58,mistWarmth:.14}
      }
    },
    {
      id:"instant_polaroid", name:"复古拍立得", film:"Gold 200", tag:"白边 · 褪色",
      swatch:"linear-gradient(135deg,#f7eed8 0%,#d9b26f 52%,#5c685e 100%)",
      edit:{
        recipeId:"gold200_vintage", userExposureEv:.05, userWarmth:.10, enableGrain:true,
        dateBack:true, dateStyle:0,
        mount:{style:"instant",mode:"compact",width:6,color:"#f9f6ed",ratio:"auto",shadow:0,radius:0,blur:4,font:"auto",align:"auto",size:100,fields:["camera","focal","date"],values:{}},
        grading:{contrast:-.06,highlights:-.20,shadows:.10,saturation:-.12,temp:.09,
          wheelShadows:[-.06,.06,0],wheelHighlights:[.09,.08,0],
          curveLuma:[[0,.075],[.27,.28],[.74,.73],[1,.95]],
          mistAmount:.20,mistRadius:.48,mistThreshold:.56,mistWarmth:.22,vignetteAmount:-.12}
      }
    },
    {
      id:"vivid_velvia", name:"浓郁反转", film:"Velvia 50", tag:"立体 · 鲜明",
      swatch:"linear-gradient(135deg,#f25b91 0%,#2d9d66 56%,#2f4aa8 100%)",
      edit:{
        recipeId:"velvia50_slide", userExposureEv:0, userWarmth:0, enableGrain:true,
        grading:{contrast:.10,highlights:-.18,shadows:.08,clarity:.12,vibrance:.14,
          mistAmount:.10,mistRadius:.42,mistThreshold:.68,mistWarmth:.05}
      }
    },
    {
      id:"hk_cinema", name:"港风电影夜", film:"800T", tag:"青绿 · 黑柔 1/2",
      swatch:"linear-gradient(135deg,#f5b258 0%,#28786d 55%,#122126 100%)",
      edit:{
        recipeId:"cinestill800t_cinema", userExposureEv:-.05, userWarmth:.04, enableGrain:true,
        grading:{contrast:.14,highlights:-.20,shadows:.06,temp:.04,tint:-.08,
          wheelShadows:[-.15,.11,0],wheelMidtones:[-.04,.05,0],wheelHighlights:[.16,.11,0],
          curveLuma:[[0,.045],[.25,.24],[.76,.77],[1,.96]],
          mistAmount:.54,mistRadius:.64,mistThreshold:.42,mistWarmth:.32,
          vignetteAmount:-.18}
      }
    },
    {
      id:"silver_bw", name:"银盐黑白", film:"Tri-X 400", tag:"胶片边 · 纪实",
      swatch:"linear-gradient(135deg,#f0f2f5 0%,#636870 52%,#16181c 100%)",
      edit:{
        recipeId:"trix400_bw", userExposureEv:0, userWarmth:0, enableGrain:true,
        mount:{style:"film",mode:"off",width:0,color:"#ffffff",ratio:"auto",shadow:0,radius:0,blur:4,font:"auto",align:"auto",size:100,fields:[],values:{}},
        grading:{contrast:.18,highlights:-.18,shadows:.10,clarity:.16,
          mistAmount:.16,mistRadius:.45,mistThreshold:.60,mistWarmth:0,vignetteAmount:-.16}
      }
    }
  ];

  const stockNames={
    gold200_vintage:"Gold 200", portra400_documentary:"Portra 400",
    pro400h_airy:"PRO 400H", cinestill800t_cinema:"800T",
    velvia50_slide:"Velvia 50", trix400_bw:"Tri-X 400"
  };

  function scaleGrading(src, factor) {
    const baseG = defaults();
    const out = {...baseG, masks: masks(), enabled: true};
    const s = clamp(factor, 0.2, 1.0);
    for (const [k, v] of Object.entries(src || {})) {
      if (k === "enabled" || k === "muted" || k === "masks") {
        out[k] = copy(v);
      } else if (k === "saturation" && v <= -0.99) {
        out[k] = -1;
      } else if (k === "mistRadius" || k === "mistThreshold" || k === "flashFalloff" || k === "vignetteFeather") {
        out[k] = v;
      } else if (typeof v === "number" && typeof baseG[k] === "number") {
        out[k] = baseG[k] + (v - baseG[k]) * s;
      } else if (Array.isArray(v) && Array.isArray(baseG[k])) {
        if (k.startsWith("curve")) {
          out[k] = v.map(([x, y]) => [x, clamp(x + (y - x) * s, 0, 1)]);
        } else {
          out[k] = v.map((val, i) => (baseG[k][i] || 0) + (val - (baseG[k][i] || 0)) * s);
        }
      }
    }
    return out;
  }

  let activeLookId = "";
  let refData = null, refPropIdx = 0;

  function buildScaledLookEdit(rawEdit, strengthPct, includeMount, withSubjectBoost = false) {
    const s = clamp((Number(strengthPct) || 100) / 100, 0.2, 1.0);
    const out = copy(rawEdit);
    if (typeof out.userExposureEv === "number") out.userExposureEv *= s;
    if (typeof out.userWarmth === "number") out.userWarmth *= s;
    out.grading = scaleGrading(rawEdit.grading || {}, s);
    if (!includeMount) {
      delete out.mount;
      delete out.dateBack;
      delete out.dateStyle;
    }
    if (withSubjectBoost) {
      const mList = Array.isArray(out.grading.masks) ? [...out.grading.masks] : [];
      mList.push({...base, kind:5, name:"AI 主体提亮", ev:0.32 * s, shadows:0.12 * s, highlights:-0.08 * s, feather:0, strokes:[]});
      mList.push({...base, kind:5, inverse:true, name:"AI 背景压暗", ev:-0.45 * s, contrast:0.08 * s, feather:0, strokes:[]});
      out.grading.masks = mList;
    }
    return out;
  }

  function applyFullLook(rawEdit, label, strengthPct = 100, includeMount = true, withSubjectBoost = false) {
    if (!state.hasPhoto || state.loadingPhotoId) return toast("请先打开照片");
    preview = null;
    const built = buildScaledLookEdit(rawEdit, strengthPct, includeMount, withSubjectBoost);
    resolve(built.grading, resolvedGrading => {
      built.grading = resolvedGrading;
      if (applyLook) {
        applyLook(built, label);
      } else {
        state.grading = resolvedGrading;
        choose(0);
        update();
        toast("已应用「" + label + "」 · ⌘Z 撤销");
      }
    });
  }

  const lookGrid = $("look-grid");
  const lookStrength = $("look-strength");
  const lookStrengthVal = $("look-strength-val");
  lookStrength.oninput = () => {
    lookStrengthVal.textContent = lookStrength.value + "%";
    if (activeLookId && state.hasPhoto && !state.loadingPhotoId) {
      const look = curatedLooks.find(l => l.id === activeLookId);
      if (look) {
        preview = scaleGrading(look.edit.grading, Number(lookStrength.value) / 100);
        render(false);
      }
    }
  };
  lookStrength.onchange = () => {
    if (activeLookId && state.hasPhoto && !state.loadingPhotoId) {
      const look = curatedLooks.find(l => l.id === activeLookId);
      if (look) applyFullLook(look.edit, look.name, Number(lookStrength.value), $("look-with-mount").checked, false);
    }
  };

  function drawLookGrid() {
    lookGrid.replaceChildren();
    for (const look of curatedLooks) {
      const card = document.createElement("button");
      card.type = "button";
      card.className = "look-card" + (activeLookId === look.id ? " active" : "");
      card.dataset.look = look.id;
      card.title = `${look.name}（${look.film} · ${look.tag}）— 点击应用，按住预览`;
      card.innerHTML = `
        <div class="look-card-top">
          <span class="look-card-swatch" style="background:${look.swatch}"></span>
          <span class="look-card-name">${look.name}</span>
        </div>
        <div class="look-card-meta">
          <span>${look.film}</span>
          <span class="look-card-pill">${look.tag}</span>
        </div>`;
      let holdTimer = null, didHold = false;
      card.onpointerdown = e => {
        if (!state.hasPhoto || state.loadingPhotoId) return;
        didHold = false;
        card.setPointerCapture(e.pointerId);
        holdTimer = setTimeout(() => {
          didHold = true;
          resetTools();
          preview = scaleGrading(look.edit.grading, Number(lookStrength.value) / 100);
          render(false);
        }, 220);
      };
      const endHold = () => {
        if (holdTimer) { clearTimeout(holdTimer); holdTimer = null; }
        if (preview) { preview = null; render(false); }
      };
      card.onpointercancel = card.onlostpointercapture = endHold;
      card.onpointerup = () => {
        const wasHold = didHold;
        endHold();
        if (!wasHold) {
          activeLookId = look.id;
          drawLookGrid();
          applyFullLook(look.edit, look.name, Number(lookStrength.value), $("look-with-mount").checked, false);
        }
      };
      lookGrid.append(card);
    }
  }
  drawLookGrid();

  // In-App Reference Photo Matcher (Drag & Drop or Native Picker)
  const refDropzone = $("ref-dropzone");
  const refResult = $("ref-result");
  const refStrength = $("ref-strength");
  const refStrengthVal = $("ref-strength-val");
  const refAiSubject = $("ref-ai-subject");

  function openRefPicker() {
    if (!state.hasPhoto || state.loadingPhotoId) return toast("请先打开一张要调色的照片");
    post("pickReferencePhoto", {});
  }
  refDropzone.onclick = openRefPicker;
  refDropzone.onkeydown = e => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); openRefPicker(); } };
  $("ref-repick").onclick = openRefPicker;

  function handleRefFile(file) {
    if (!state.hasPhoto || state.loadingPhotoId) return toast("请先打开一张要调色的照片");
    if (!file || !file.type.startsWith("image/")) return toast("请拖入常见图片格式的参考图");
    const reader = new FileReader();
    reader.onload = () => {
      post("analyzeReferencePhoto", { base64: String(reader.result || ""), name: file.name || "参考图" });
    };
    reader.readAsDataURL(file);
  }
  for (const el of [refDropzone, $("ref-match-card")]) {
    el.addEventListener("dragover", e => {
      e.preventDefault(); e.stopPropagation();
      refDropzone.classList.add("over");
    });
    el.addEventListener("dragleave", e => {
      e.stopPropagation();
      refDropzone.classList.remove("over");
    });
    el.addEventListener("drop", e => {
      e.preventDefault(); e.stopPropagation();
      refDropzone.classList.remove("over");
      const file = e.dataTransfer?.files?.[0];
      if (file) handleRefFile(file);
    });
  }

  function renderRefProposals() {
    if (!refData || !Array.isArray(refData.proposals) || !refData.proposals.length) {
      refResult.hidden = true;
      refDropzone.hidden = false;
      return;
    }
    refDropzone.hidden = true;
    refResult.hidden = false;
    $("ref-thumb").src = refData.thumbnail || "";
    $("ref-name").textContent = refData.name || "参考图";
    const swRoot = $("ref-swatches");
    swRoot.replaceChildren(...(refData.swatches || []).map(hex => {
      const i = document.createElement("i");
      i.style.background = hex;
      i.title = hex;
      return i;
    }));
    const tagsRoot = $("ref-tags");
    const tags = [];
    const matchedName = refData.summary?.primaryStockName
      || state.catalogById?.[refData.summary?.primaryStock]?.name_zh
      || stockNames[refData.summary?.primaryStock]
      || refData.summary?.primaryStock;
    if (refData.summary?.closedLoop && refData.summary?.bestMatchScore) {
      tags.push(`闭环匹配 ${Math.round(refData.summary.bestMatchScore)}%`);
    }
    if (refData.summary?.mood) tags.push(refData.summary.mood);
    if (matchedName) tags.push("匹配 " + matchedName);
    if (refData.summary?.hasFlash) tags.push("检测到直闪光衰");
    tagsRoot.replaceChildren(...tags.map(t => {
      const s = document.createElement("span");
      s.className = "ref-tag";
      s.textContent = t;
      return s;
    }));

    const propRoot = $("ref-proposals");
    propRoot.replaceChildren();
    refData.proposals.forEach((prop, idx) => {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "ref-prop-btn" + (idx === refPropIdx ? " active" : "");
      const scoreBadge = prop.matchScore ? `${Math.round(prop.matchScore)}%` : "";
      const subText = [prop.badge || "", scoreBadge].filter(Boolean).join(" · ");
      const titleSpan = document.createElement("span");
      titleSpan.className = "ref-prop-title";
      titleSpan.textContent = prop.name || "";
      const subSpan = document.createElement("span");
      subSpan.className = "ref-prop-sub";
      subSpan.textContent = subText;
      b.replaceChildren(titleSpan, subSpan);
      b.onclick = () => {
        refPropIdx = idx;
        refAiSubject.checked = !!prop.suggestSubjectMask;
        renderRefProposals();
        preview = scaleGrading(prop.edit.grading, Number(refStrength.value) / 100);
        render(false);
      };
      propRoot.append(b);
    });
    const curProp = refData.proposals[refPropIdx] || refData.proposals[0];
    const iterNote = (curProp?.refined && typeof curProp.iterations === "number")
      ? `（GPU ${curProp.iterations} 轮残差收敛 · 匹配度 ${curProp.matchScore}%）`
      : "";
    $("ref-prop-desc").textContent = (curProp?.desc || "") + iterNote;
  }

  refStrength.oninput = () => {
    refStrengthVal.textContent = refStrength.value + "%";
    const curProp = refData?.proposals?.[refPropIdx];
    if (curProp && state.hasPhoto && !state.loadingPhotoId) {
      preview = scaleGrading(curProp.edit.grading, Number(refStrength.value) / 100);
      render(false);
    }
  };
  $("ref-apply").onclick = () => {
    const curProp = refData?.proposals?.[refPropIdx];
    if (!curProp) return;
    activeLookId = "";
    drawLookGrid();
    applyFullLook(curProp.edit, `参考仿色 · ${curProp.name}`, Number(refStrength.value), false, refAiSubject.checked);
  };

  function onReferenceAnalyzed(info) {
    if (!info || !info.ok) {
      return toast(info?.message || "参考图分析失败");
    }
    refData = info;
    refPropIdx = 0;
    refStrength.value = "100";
    refStrengthVal.textContent = "100%";
    refAiSubject.checked = !!info.proposals?.[0]?.suggestSubjectMask;
    renderRefProposals();
    // Switch to 风格 tab if not already on it and preview proposal 1 immediately (single render)
    if (info.proposals?.[0]?.edit?.grading) {
      preview = scaleGrading(info.proposals[0].edit.grading, 1.0);
    }
    if (mode !== "presets") {
      leave(); resetTools(); mode = "presets"; update(false);
    } else if (preview) {
      render(false);
    }
    toast(`已分析参考图「${info.name || "参考图"}」· 3 套方案已生成`);
  }

  function compose(p){
    return {...defaults(),masks:masks(),...copy(p.grading),enabled:true};
  }
  function persist(list){
    if(!stored||saving)return;
    if(list.length>100)return toast("最多保存 100 个预设（含归档）");
    saving=true;$("preset-save").disabled=true;
    post("saveGradePresets",{presets:list});
  }
  $("preset-save").onclick=()=>{
    if(!state.hasPhoto||state.loadingPhotoId)return;
    const name=$("preset-name").value.trim();
    if(!name)return toast("请填写预设名称");
    if(stored.some(p=>p.name===name))return toast("名称已使用，请换一个名称或查看归档");
    const grading=portable(state.grading);
    if(!$("preset-masks").checked||!grading.masks.length)delete grading.masks;
    const entry={name,grading};
    if($("preset-full").checked){
      entry.recipeId=state.recipeId;
      entry.stockCalibration=state.stockCalibration;
      entry.scannerHead=state.scannerHead;
      entry.filmDisabled=state.filmDisabled?1:0;
      entry.outputMode=state.outputMode;
      entry.formatMm=state.formatMm;
      entry.pushStops=state.pushStops;
      entry.printExposureEv=state.printExposureEv;
      entry.userExposureEv=state.userExposureEv;
      entry.userWarmth=state.userWarmth;
      entry.enableGrain=state.enableGrain?1:0;
      entry.grainAmount=state.grainAmount;
      entry.halationAmount=state.halationAmount;
      if(state.mount?.style && state.mount.style!=="none") entry.mount=copy(state.mount);
      if(state.dateBack){ entry.dateBack=1; entry.dateStyle=state.dateStyle; }
    }
    archived=false;persist([...stored,entry]);
  };
  $("preset-archive").onclick=()=>{archived=!archived;drawPresets()};
  function drawPresets(){
    $("preset-archive").textContent=archived?"返回预设":"已归档";
    for(const [id,list] of [["preset-list",stored],["preset-builtins",builtins]]){
      const root=$(id);root.replaceChildren();
      const user=id==="preset-list";
      for(const p of list||[]){
        if(user&&!!p.archived!==archived)continue;
        const row=document.createElement("div");row.className="line preset-row";
        function action(label,fn){
          const b=document.createElement("button");b.textContent=label;b.title=label;b.onclick=fn;row.append(b);return b;
        }
        const apply=action(p.name,()=>{
          if(!state.hasPhoto||state.loadingPhotoId)return toast("请先打开照片");
          preview=null;
          if(p.recipeId && applyLook){
            applyFullLook(p, p.name, 100, true, false);
            return;
          }
          resolve(compose(p),result=>{
            state.grading=result;choose(0);update();toast("已应用「"+p.name+"」 · ⌘Z 撤销");
          });
        });
        if(p.recipeId)apply.dataset.layers=(stockNames[p.recipeId]||"底片")+(p.grading.masks?"+"+p.grading.masks.length+"蒙版":"");
        else if(p.grading.masks)apply.dataset.layers=p.grading.masks.length+" 蒙版";
        const hold=action("预览",null);
        hold.onpointerdown=e=>{
          if(!state.hasPhoto||state.loadingPhotoId)return;
          resetTools();hold.setPointerCapture(e.pointerId);
          resolve(compose(p),result=>{preview=result;render(false)},hold);
        };
        hold.onlostpointercapture=hold.onpointerup=hold.onpointercancel=()=>{if(job?.owner===hold)stopSelection();if(preview){preview=null;render(false)}};
        if(user)action("改名",()=>{
          const input=document.createElement("input");
          input.type="text";input.className="local-name";input.value=p.name;input.maxLength=40;
          input.setAttribute("aria-label","修改预设名称");
          row.replaceChildren(input);
          function rename(){
            const name=input.value.trim();
            if(!name||name===p.name)return drawPresets();
            if(stored.some(v=>v.name===name))return toast("预设名称已使用");
            persist(stored.map(v=>v===p?{...p,name}:v));
          }
          action("保存",rename);action("取消",drawPresets);
          input.onkeydown=e=>{if(e.key==="Enter")rename();if(e.key==="Escape")drawPresets()};
          input.select();
        });
        if(user)action(archived?"恢复":"归档",()=>persist(stored.map(v=>v===p?{...p,archived:!archived}:v)));
        root.append(row);
      }
      if(!root.children.length)root.textContent=!stored?"预设文件无法读取，已暂停写入。":archived?"暂无归档":"尚未保存预设";
    }
  }
  function presets({list,ok}){
    stored=list;saving=false;
    if(ok){$("preset-name").value="";$("preset-masks").checked=false;toast("风格预设已保存")}
    if(ok===false)toast("预设保存失败，已保留原文件");
    drawPresets();sync();
  }
  function agentPresets(args){
    const action = args.action;
    if (action === "list") {
      const incArch = !!args.includeArchived;
      const userList = (stored || []).filter(p => incArch || !p.archived).map(p => ({
        name: p.name,
        recipeId: p.recipeId || null,
        hasMasks: !!(p.grading && Array.isArray(p.grading.masks) && p.grading.masks.length),
        hasMount: !!(p.mount && p.mount.style && p.mount.style !== "none"),
        archived: !!p.archived
      }));
      return {
        ok: true,
        curatedLooks: curatedLooks.map(l => ({
          id: l.id, name: l.name, film: l.film, tag: l.tag,
          recipeId: l.edit.recipeId, hasMount: !!(l.edit.mount && l.edit.mount.style !== "none")
        })),
        builtins: builtins.map(b => ({name: b.name})),
        userPresets: userList
      };
    }
    const name = (args.name || "").trim();
    if (!name) return {ok:false, error:{code:"invalid_arguments", message:"Preset name is required for this action."}};
    if (action === "save") {
      if (!stored) return {ok:false, error:{code:"preset_unavailable", message:"Preset file unavailable."}};
      const existsIdx = stored.findIndex(p => p.name === name);
      if (existsIdx >= 0 && !args.overwrite)
        return {ok:false, error:{code:"preset_exists", message:"Preset name already exists. Pass overwrite=true to replace it."}};
      if (existsIdx < 0 && stored.length >= 100)
        return {ok:false, error:{code:"preset_limit", message:"Maximum 100 user presets reached."}};
      const grading = portable(state.grading);
      if (!args.includeMasks || !grading.masks.length) delete grading.masks;
      const entry = {name, grading};
      if (args.includeFilm !== false) {
        entry.recipeId = state.recipeId;
        entry.filmDisabled = state.filmDisabled ? 1 : 0;
        entry.userExposureEv = state.userExposureEv;
        entry.userWarmth = state.userWarmth;
        entry.enableGrain = state.enableGrain ? 1 : 0;
      }
      if (args.includeMount && state.mount?.style && state.mount.style !== "none") {
        entry.mount = copy(state.mount);
      }
      const nextList = existsIdx >= 0
        ? stored.map((v, i) => i === existsIdx ? entry : v)
        : [...stored, entry];
      stored = nextList;
      drawPresets();
      return {ok:true, saved:name, totalUserPresets:nextList.length, savePresetsList:nextList};
    }
    if (action === "delete") {
      if (!stored) return {ok:false, error:{code:"preset_unavailable", message:"Preset file unavailable."}};
      const idx = stored.findIndex(p => p.name === name);
      if (idx < 0) return {ok:false, error:{code:"preset_not_found", message:"No user preset with that name."}};
      const nextList = stored.filter((_, i) => i !== idx);
      stored = nextList;
      drawPresets();
      return {ok:true, deleted:name, totalUserPresets:nextList.length, savePresetsList:nextList};
    }
    if (action === "apply") {
      const strength = clamp(args.strength ?? 1.0, 0.2, 1.0);
      const includeMount = args.includeMount !== false;
      const curated = curatedLooks.find(l => l.id === name || l.name === name);
      if (curated) {
        const scaledEdit = buildScaledLookEdit(curated.edit, strength * 100, includeMount, false);
        activeLookId = curated.id;
        drawLookGrid();
        return {ok:true, applied:curated.name, source:"curated", lookEdit:scaledEdit};
      }
      const user = (stored || []).find(p => p.name === name && !p.archived);
      if (user) {
        if (user.recipeId) {
          const scaledEdit = buildScaledLookEdit(user, strength * 100, includeMount, false);
          return {ok:true, applied:user.name, source:"user", lookEdit:scaledEdit};
        }
        return {ok:true, applied:user.name, source:"user", gradingOnly:scaleGrading(user.grading, strength)};
      }
      const builtin = builtins.find(b => b.name === name);
      if (builtin) {
        return {ok:true, applied:builtin.name, source:"builtin", gradingOnly:scaleGrading(builtin.grading, strength)};
      }
      return {ok:false, error:{code:"preset_not_found", message:"Unknown curated look, builtin, or user preset name."}};
    }
    return {ok:false, error:{code:"invalid_arguments", message:"Unknown preset action."}};
  }

  return {sync,position,leave,presets,sample,selection,stopSelection,paste,onReferenceAnalyzed,agentPresets,
    resetPhoto(){recognized.clear();activeLookId="";drawLookGrid()},preview:draftGrade,hideOverlay(){overlay=false},
    view:()=>overlay&&active()?32+index:(preview||gesture&&active())?16:0};
};

