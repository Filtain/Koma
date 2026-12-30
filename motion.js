// Orthographic projection of artwork/cassette.py. Distances on the web are in strip widths.
(() => {
  const $ = s => document.querySelector(s);
  const hero = $('.hero'), sheet = $('.sequence'), canvas = $('.film-canvas');
  const comparison = $('#compare'), stage = $('#compareStage'), container = $('#compare .container');
  const copy = $('.hero-copy'), cue = $('.scroll-cue'), title = $('.intertitle');
  const counter = $('.frame-counter'), tick = $('.film-ticks i'), number = $('.count');
  const mode = matchMedia('(prefers-reduced-motion: no-preference) and (min-height: 570px)');
  const narrow = matchMedia('(max-width:900px), (max-aspect-ratio:9/10)');
  const ctx = canvas.getContext('2d');
  if (!ctx || !ctx.roundRect || !window.ResizeObserver) return;
  const mix = (a,b,t) => a+(b-a)*t;
  function ease(a,b,v) {
    const t=Math.min(1,Math.max(0,(v-a)/(b-a)));
    return t*t*(3-2*t);
  }
  const cassette = new Image();
  const slides = [...document.querySelectorAll('.stock-tab img')];
  const current = $('#compareAfter');
  const frames = [slides[1],current,slides[2]];
  const focusY = img => img === current ? parseFloat(getComputedStyle(current).objectPosition.split(' ')[1])/100 : .5;
  const film = document.createElement('canvas');
  const pitch = 720, gauge = 640, aperture = [16,91,688,458];
  film.width = pitch*6;
  film.height = gauge;
  const plate = film.getContext('2d');
  let width,height,ratio,end,target,active=false,request=0,prev=-1;

  // One perforation pitch and one image gate repeat on the same piece of film.
  function prepareFilm() {
    // The frame that enlarges always follows the photo selected in the comparison.
    const rest = [slides[1],slides[2],slides[3]].filter(img=>img.src.replace('-thumb.webp','-after.webp')!==current.src);
    frames[0]=rest[0];frames[2]=rest[1];
    plate.clearRect(0,0,film.width,gauge);
    const base=plate.createLinearGradient(0,0,0,gauge);
    for(const [at,color] of [[0,'#ffba76'],[.008,'#b44516'],[.14,'#a3320e'],[.5,'#722009'],[.93,'#a8360c'],[.995,'#c35019'],[1,'#ffad6a']])base.addColorStop(at,color);
    plate.fillStyle=base;
    plate.fillRect(0,0,film.width,gauge);
    for(let j=0;j<6;j++){
      const x=j*pitch;
      plate.fillStyle='#43160d';
      plate.fillRect(x+aperture[0],aperture[1],aperture[2],aperture[3]);
      const photo=frames[j];
      if(photo && photo.naturalWidth){
        const scale=Math.max(688/photo.naturalWidth,458/photo.naturalHeight);
        const w=688/scale,h=458/scale;
        plate.drawImage(photo,(photo.naturalWidth-w)/2,(photo.naturalHeight-h)*focusY(photo),w,h,x+16,91,688,458);
      }
      plate.font='bold 16px Menlo, Consolas, monospace';
      plate.fillStyle='#ffcb75';
      plate.fillText('KOMA     •     400      135–36',x+20,18);
      plate.fillText('0'+Math.abs(3-j)+'    ▶',x+595,18);
      plate.fillText('K O M A      C O L O R',x+281,635);
      for(let i=0;i<8;i++){
        for(const y of [31,569]){
          plate.globalCompositeOperation='destination-out';
          plate.beginPath();plate.roundRect(x+23+i*90,y,44,40,6);plate.fill();
          plate.globalCompositeOperation='source-over';
        }
        for(let b=0;b<6;b++)plate.fillRect(x+i*90+20+b*6,616,b%3+1,16);
      }
    }
    if(active)updateTarget();
    prev=-1;
    queue();
  }
  function setVisible(el,value) {
    el.style.opacity=value;
    el.style.visibility=value<.001?'hidden':'visible';
  }
  function reset() {
    active=false;
    document.documentElement.classList.remove('running');
    [copy,comparison,container,cue,counter,title,canvas].forEach(el=>el.removeAttribute('style'));
    stage.style.removeProperty('--opening');
    cue.lastChild.textContent=' 查看原片对比';
    prev=-1;
  }
  function updateTarget(){
    const a=stage.getBoundingClientRect(), b=container.getBoundingClientRect();
    target={x:a.left,y:a.top-b.top+parseFloat(getComputedStyle(comparison).paddingTop),w:a.width,h:a.height};
  }
  function measure(){
    if(!mode.matches || !cassette.naturalWidth){reset();return}
    const first = !active;
    active=true;
    document.documentElement.classList.add('running');
    cue.lastChild.textContent=' 向下滚动，展开胶片';
    width=hero.offsetWidth;height=hero.offsetHeight;
    // These offsets are independent of the animated transforms.
    end=comparison.offsetTop;
    ratio=Math.min(window.devicePixelRatio||1,2,2800/width);
    canvas.width=Math.round(width*ratio);canvas.height=Math.round(height*ratio);
    updateTarget();
    if(first && location.hash==='#compare')window.scrollTo({top:end,behavior:'instant'});
    prev=-1;draw();
  }
  // A moving material coordinate feeds the strip through the film gate.
  // Each projected band follows two rails with a shared, damped twist.
  function unspool(p) {
    const slim=narrow.matches;
    const travel=ease(0,.675,p);
    const straighten=ease(.01,.635,p);
    const zoom=ease(.685,.91,p);
    const span=slim?Math.min(width*1.75,height*(height<700?.82:.90)):Math.min(width*.96,height*1.45);
    const initial=span*.3287;
    const final=Math.min(width*(slim?.60:.211),height*.402);
    const h=mix(initial,final,travel);
    const angle=.298*(1-straighten);
    const turn=.298-angle;
    const pitchPx=h*pitch/gauge;
    const x=mix(width*(slim?.49:.68)+span*.1245, width*.5-1.5*pitchPx,travel);
    const y=mix(height*(slim?.305:.478),height*.5,travel);
    const phase=3.025*(1-travel);
    const size=h/.3287;
    ctx.setTransform(ratio,0,0,ratio,0,0);
    ctx.clearRect(0,0,width,height);
    ctx.save();
    const cx=mix(width/2,target.x+target.w/2,zoom);
    const cy=mix(height/2,target.y+target.h/2,zoom);
    const factor=mix(1,Math.max(target.w/(final*688/gauge),target.h/(final*458/gauge)),zoom);
    if(zoom>0){
      const edge=ease(.0,.58,zoom);
      const w=mix(width+2*Math.abs(cx-width/2),mix(final*688/gauge,target.w,zoom),edge);
      const hh=mix(height+2*Math.abs(cy-height/2),mix(final*458/gauge,target.h,zoom),edge);
      ctx.beginPath();ctx.roundRect(cx-w/2,cy-hh/2,w,hh,0);ctx.clip();
      ctx.translate(cx,cy);ctx.scale(factor,factor);ctx.translate(-width/2,-height/2);
    }
    ctx.translate(x,y);
    const uStart=phase*pitch;
    const len=Math.min(film.width-uStart,(width-x+h)*gauge/h);
    const tension=1-straighten;
    if(tension<.001){
      ctx.drawImage(film,uStart,0,len,gauge,0,-h/2,len*h/gauge,h);
    } else {
      // The moving highlights follow surface slope. The sprocket holes stay transparent.
      const widthPx=len*h/gauge;
      const step=Math.max(1.7,widthPx/450);
      const shade=ctx.createLinearGradient(0,0,widthPx,0);
      function rail(d) {
        const u=d/h;
        const tilt=angle*Math.exp(-u*1.6)+tension*.09*Math.sin(3*u);
        const curl=tension*(-.094*(1-Math.exp(-u*3))+.112*(1-Math.cos(u*3.15)));
        const halfHeight=h*.5*Math.cos(tilt)*(1-.08*tension*Math.sin(u*2.93)**2);
        const slant=.5*h*Math.sin(tilt);
        return [d-slant,curl*h-halfHeight,2*slant,2*halfHeight];
      }
      let a=rail(0);
      for(let d=0;d<widthPx;d+=step){
        const next=Math.min(widthPx,d+step),b=rail(next);
        const u=d/h;
        const sw=(next-d)*gauge/h;
        const stretch=1+.78/(ratio*(next-d));
        ctx.setTransform(ratio*(b[0]-a[0])/sw*stretch,ratio*(b[1]-a[1])/sw*stretch,
                         ratio*a[2]/gauge,ratio*a[3]/gauge,ratio*(x+a[0]),ratio*(y+a[1]));
        ctx.drawImage(film,uStart+u*gauge,0,sw,gauge,0,0,sw,gauge);
        a=b;
      }
      ctx.setTransform(ratio,0,0,ratio,ratio*x,ratio*y);
      ctx.globalCompositeOperation='source-atop';
      const peak=.47+.64*travel;
      for(let j=0;j<=96;j++){
        const u=widthPx*j/(96*h);
        const gloss=Math.exp(-(((u-peak)/.057)**2))*.48+Math.exp(-(((u-peak)/.23)**2))*.19
          +Math.exp(-(((u-1.48)/.09)**2))*.24;
        shade.addColorStop(j/96,'rgba(255,190,131,'+gloss*tension+')');
      }
      ctx.fillStyle=shade;ctx.fillRect(-.2*h,-h,widthPx+h,2*h);
      ctx.globalCompositeOperation='source-over';
    }
    // Registered to the mouth of the cassette at both ends, including the crop margin.
    ctx.rotate(turn);
    ctx.drawImage(cassette,-.3366*size,-.2431*size,.425*size,.835*1400/2200*size);
    ctx.restore();
    // During enlargement replace the print with the full resolution image,
    // opening the gate to the full original aspect ratio of the comparison.
    if(zoom>0 && current.naturalWidth){
      const iw=current.naturalWidth,ih=current.naturalHeight;
      const gateW=final*688/gauge,gateH=final*458/gauge;
      const w=mix(gateW,target.w,zoom),hh=mix(gateH,target.h,zoom);
      const fit=mix(Math.max(gateW/iw,gateH/ih),Math.min(target.w/iw,target.h/ih),zoom);
      const fy=focusY(current);
      ctx.save();
      ctx.beginPath();ctx.roundRect(cx-w/2,cy-hh/2,w,hh,0);ctx.clip();
      ctx.drawImage(current,cx-iw*fit/2,cy-hh/2+(hh-ih*fit)*fy,iw*fit,ih*fit);
      ctx.restore();
    }
  }
  function draw(){
    request=0;
    if(!active)return;
    // Give touch users room to settle or center the comparison without rewinding.
    const finish=end-Math.min(.2*height,180);
    const p=Math.max(0,Math.min(1,window.scrollY/finish));
    if(p===1 && (prev!==1 || container.style.transform || window.scrollY<end))container.style.transform=window.scrollY>=end-1?'':'translateY('+Math.round(window.scrollY-end)+'px)';
    if(p===prev)return;
    prev=p;
    const away=ease(.012,.215,p);
    const info=ease(.403,.53,p)*(1-ease(.658,.738,p));
    const cross=ease(.888,.982,p);
    setVisible(copy,1-away);
    copy.style.transform=narrow.matches?'translateY('+away*52+'px)':'translateX('+(-away*width*.12)+'px)';
    setVisible(cue,1-ease(0,.10,p));
    setVisible(title,info);setVisible(counter,info);
    const filmPosition=ease(0,.675,p);
    tick.style.left=filmPosition*100+'%';
    number.textContent='FRAME 0'+Math.max(1,Math.round(filmPosition*3));
    setVisible(canvas,1-ease(.93,1,p));
    if(p<1)unspool(p);
    setVisible(comparison,cross);
    comparison.style.pointerEvents=cross>.85?'':'none';
    if(p<1)container.style.transform='translateY('+Math.round(window.scrollY-end)+'px)';
    if(p===1)stage.style.removeProperty('--opening');
    else stage.style.setProperty('--opening',ease(.926,1,p));
  }
  function queue(){if(active && !request)request=requestAnimationFrame(draw)}
  cassette.addEventListener('load',measure);
  cassette.src='assets/cassette.webp';
  [current,...slides.slice(1,4)].forEach(img=>{img.addEventListener('load',prepareFilm);img.loading='eager'});
  prepareFilm();
  window.addEventListener('scroll',queue,{passive:true});
  // Keep keyboard navigation useful when the intermediate frames hide the controls.
  cue.addEventListener('click',()=>{if(active)comparison.setAttribute('tabindex','-1')});
  window.addEventListener('keydown',ev=>{
    if(!active || ev.key!=='Tab' || prev<=.21 || prev>=.98 || document.body.classList.contains('modal-open'))return;
    if(!ev.shiftKey){
      ev.preventDefault();
      window.scrollTo({top:end,behavior:'instant'});
      draw();stage.focus({preventScroll:true});
    }
  });
  const observer = new ResizeObserver(() => {
    if (!active) return;
    updateTarget();
    prev=-1;
    queue();
  });
  observer.observe(stage);
  observer.observe(container);
  window.addEventListener('resize',measure);
  window.addEventListener('pageshow',measure);
  mode.addEventListener('change',measure);
  document.fonts.ready.then(measure);
})();
