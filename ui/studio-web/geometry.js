// Match KomaPhoto::Plane. Only guides and pointer coordinates live here.
// The native renderer owns sampling, both at preview and export resolution.
window.KomaGeometry = (() => {
  const clamp = (v,lo=0,hi=1) => Math.max(lo,Math.min(hi,v));
  const defaults = () => ({turns:0,angle:0,horizontal:0,vertical:0,distortion:0,lensVignette:0,
    caRed:0,caBlue:0,crop:[0,0,1,1],aspect:0,spots:[]});
  const normalize = raw => ({...defaults(),...JSON.parse(JSON.stringify(raw || {}))});
  const serialized = c => {
    const plain={}, base=defaults();
    for(const key in base) if(JSON.stringify(c[key])!==JSON.stringify(base[key])) plain[key]=c[key];
    return JSON.parse(JSON.stringify(plain));
  };
  // Fit an aspect-locked frame inside the given normalized rectangle.
  function fit([x,y,w,h],aspect,planeRatio) {
    if(!aspect) return [x,y,w,h];
    const a=Math.min(w,h*aspect/planeRatio), b=Math.min(h,w*planeRatio/aspect);
    return [x+(w-a)/2,y+(h-b)/2,a,b];
  }

  function plane(w,h,c,full=false) {
    const turns=c.turns, rw=turns%2?h:w,rh=turns%2?w:h;
    const A=rw/rh,wx=w*w/(w*w+h*h),rad=c.angle*Math.PI/180,co=Math.cos(rad),si=Math.sin(rad);
    const kx=c.horizontal*.003,ky=c.vertical*.003,lens=c.distortion*.0025;
    const crop=full?[0,0,1,1]:fit(c.crop,c.aspect,A);
    const [left,top,wide,high]=crop;
    const width=Math.max(1,Math.round(rw*wide)),height=Math.max(1,Math.round(rh*high));
    const warp=!!(rad||kx||ky||lens);
    let zoom=1;
    function source(x,y) {
      const d=1/(1+kx*x+ky*y);
      let a=(co*x+si*y/A)*d,b=(co*y-si*x*A)*d;
      if(turns&1) [a,b]=[b,-a];
      if(turns&2) [a,b]=[-a,-b];
      const rr=wx*a*a+(1-wx)*b*b,k=1+lens*rr/(1+.5*rr);
      return [a*k,b*k];
    }
    if(warp) {
      const inside=(x,y)=>{const [a,b]=source(x,y);return Math.abs(a)<=1&&Math.abs(b)<=1};
      let lo=0,hi=1;
      for(let n=0;n<24;n++) {
        const z=n?(lo+hi)/2:1;
        let ok=true;
        for(let i=0;ok&&i<=64;i++){
          const a=(i/32-1)*z;
          ok=inside(a,z)&&inside(a,-z)&&inside(z,a)&&inside(-z,a);
        }
        if(ok){lo=z;if(z===1)break}else hi=z;
      }
      zoom=lo;
    }
    function toSource([u,v]) {
      const [a,b]=source((2*(left+wide*u)-1)*zoom,(2*(top+high*v)-1)*zoom);
      return [(a+1)/2,(b+1)/2];
    }
    function toView([u,v]) {
      let x=2*u-1,y=2*v-1;
      if(lens) {
        const r=Math.sqrt(wx*x*x+(1-wx)*y*y);
        let z=r;
        for(let i=0;i<7;i++){
          const t=z*z,den=1+.5*t,f=1+lens*t/den;
          z-=(z*f-r)/(f+2*lens*t/(den*den));
        }
        if(r){x*=z/r;y*=z/r}
      }
      if(turns&2) [x,y]=[-x,-y];
      if(turns&1) [x,y]=[-y,x];
      const a=co*x-si*y/A,b=co*y+si*x*A;
      const factor=1/(Math.max(.00001,1-kx*a-ky*b)*zoom);
      return [((a*factor+1)/2-left)/wide,((b*factor+1)/2-top)/high];
    }
    return {w,h,rw,rh,A,width,height,crop,toView,toSource,zoom,warp,turns};
  }

  const cache=new WeakMap();
  function current(state,full=false) {
    const c=state.corrections,w=state.photoWidth||1,h=state.photoHeight||1;
    const key=[w,h,full,c.turns,c.angle,c.horizontal,c.vertical,c.distortion,c.aspect,...c.crop].join("/");
    let stored=cache.get(state);
    if(stored?.key!==key){stored={key,plane:plane(w,h,c,full)};cache.set(state,stored)}
    return stored.plane;
  }
  // Unified pointer -> inner-photo normalized UV [0..1] accounting for CSS zoom/pan & mount frameInset.
  function clientToImageUV(clientX, clientY, state) {
    const img = document.getElementById("film-photo");
    if (!img) return {x: -1, y: -1, inside: false};
    const rect = img.getBoundingClientRect();
    if (!rect.width || !rect.height) return {x: -1, y: -1, inside: false};
    const ins = state?.frameInset || {};
    const l = ins.left || 0, r = ins.right || 0, t = ins.top || 0, b = ins.bottom || 0;
    const iw = Math.max(1e-5, 1 - l - r);
    const ih = Math.max(1e-5, 1 - t - b);
    const x = ((clientX - rect.left) / rect.width - l) / iw;
    const y = ((clientY - rect.top) / rect.height - t) / ih;
    return {x, y, inside: x >= 0 && x <= 1 && y >= 0 && y <= 1};
  }
  return {defaults,normalize,serialized,fit,plane,current,clamp,clientToImageUV};
})();
