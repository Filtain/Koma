// Match KomaPhoto::Plane. Only guides and pointer coordinates live here.
// The native renderer owns sampling, both at preview and export resolution.
window.KomaGeometry = (() => {
  const clamp = (v,lo=0,hi=1) => Math.max(lo,Math.min(hi,v));
  const defaults = () => ({turns:0,angle:0,horizontal:0,vertical:0,distortion:0,lensVignette:0,
    caRed:0,caBlue:0,opticalProfile:null,crop:[0,0,1,1],aspect:0,spots:[]});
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

  function evalLut(lut, r) {
    if (!lut || !lut.length) return 1;
    if (lut.length === 1) return lut[0];
    const x = clamp(r, 0, 1) * (lut.length - 1);
    const i = Math.floor(x);
    if (i >= lut.length - 1) return lut[lut.length - 1];
    const t = x - i;
    return lut[i] + (lut[i + 1] - lut[i]) * t;
  }

  function hasOptDistortion(op) {
    return !!(op && op.enableDistortion !== false && op.distModel && op.distModel !== "none" &&
      Array.isArray(op.distParams) && op.distParams.length > 0 && (op.strength ?? 1) > 0);
  }

  function evalOptDistortion(op, u, v, w, h) {
    const s = clamp(op.strength ?? 1, 0, 1.5);
    const halfW = w * 0.5, halfH = h * 0.5, halfShort = Math.min(halfW, halfH);
    const crop = clamp(op.cropScale ?? 1, 0.1, 10);
    const p = op.distParams;
    let du = u, dv = v;
    if (op.distModel === "ptlens" || op.distModel === "poly3" || op.distModel === "poly5") {
      const r = Math.hypot((u * halfW / halfShort) * crop, (v * halfH / halfShort) * crop);
      if (r < 1e-12) return [u, v];
      let scale = 1;
      if (op.distModel === "ptlens" && p.length >= 3) {
        const [a, b, c] = p, d = 1 - a - b - c, r2 = r * r;
        scale = a * r2 * r + b * r2 + c * r + d;
      } else if (op.distModel === "poly3" && p.length >= 1) {
        scale = p[0] * r * r + (1 - p[0]);
      } else if (op.distModel === "poly5" && p.length >= 2) {
        const r2 = r * r;
        scale = 1 + p[0] * r2 + p[1] * r2 * r2;
      }
      scale = clamp(scale, 0.5, 1.8);
      du = u * scale; dv = v * scale;
    } else if (op.distModel === "lut") {
      const halfDiag = Math.max(1, Math.hypot(halfW, halfH));
      const r = Math.hypot(u * halfW, v * halfH) / halfDiag;
      const scale = clamp(evalLut(p, r), 0.5, 1.8);
      du = u * scale; dv = v * scale;
    } else if (op.distModel === "dng_warp" && p.length >= 6) {
      const [kr0, kr1, kr2, kr3, kt0, kt1] = p;
      const cx = p.length >= 8 ? p[6] : 0.5, cy = p.length >= 8 ? p[7] : 0.5;
      const normMode = p.length >= 9 ? p[8] : 0;
      const x = (u + 1) * 0.5 * w, y = (v + 1) * 0.5 * h;
      const ocx = cx * w, ocy = cy * h;
      let mx = 1, my = 1;
      if (normMode > 0.5 && p.length >= 11) {
        const dim = Math.max(w, h);
        mx = Math.max(1e-4, p[9]) * dim; my = Math.max(1e-4, p[10]) * dim;
      } else {
        mx = my = Math.max(1, Math.hypot(Math.max(ocx, w - ocx), Math.max(ocy, h - ocy)));
      }
      const dx = (x - ocx) / mx, dy = (y - ocy) / my;
      const r2 = dx * dx + dy * dy, r4 = r2 * r2, r6 = r4 * r2;
      const f = kr0 + kr1 * r2 + kr2 * r4 + kr3 * r6;
      const dxOut = f * dx + kt0 * (2 * dx * dy) + kt1 * (r2 + 2 * dx * dx);
      const dyOut = f * dy + kt1 * (2 * dx * dy) + kt0 * (r2 + 2 * dy * dy);
      du = ((ocx + dxOut * mx) / w) * 2 - 1;
      dv = ((ocy + dyOut * my) / h) * 2 - 1;
    }
    return [u + (du - u) * s, v + (dv - v) * s];
  }

  function plane(w,h,c,full=false) {
    const turns=c.turns, rw=turns%2?h:w,rh=turns%2?w:h;
    const A=rw/rh,wx=w*w/(w*w+h*h),rad=c.angle*Math.PI/180,co=Math.cos(rad),si=Math.sin(rad);
    const kx=c.horizontal*.003,ky=c.vertical*.003,lens=c.distortion*.0025;
    const op=c.opticalProfile, optDist=hasOptDistortion(op);
    const crop=full?[0,0,1,1]:fit(c.crop,c.aspect,A);
    const [left,top,wide,high]=crop;
    const width=Math.max(1,Math.round(rw*wide)),height=Math.max(1,Math.round(rh*high));
    const warp=!!(rad||kx||ky||lens||optDist);
    let zoom=1;
    function distortStep(a,b) {
      if (lens) {
        const rr=wx*a*a+(1-wx)*b*b, k=1+lens*rr/(1+.5*rr);
        a*=k; b*=k;
      }
      if (optDist) [a,b]=evalOptDistortion(op, a, b, w, h);
      return [a,b];
    }
    function source(x,y) {
      const d=1/(1+kx*x+ky*y);
      let a=(co*x+si*y/A)*d,b=(co*y-si*x*A)*d;
      if(turns&1) [a,b]=[b,-a];
      if(turns&2) [a,b]=[-a,-b];
      return distortStep(a,b);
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
      if(lens||optDist) {
        // Fixed-point inversion of distortStep(a, b) = (x, y)
        let ax=x, ay=y;
        for(let i=0;i<10;i++){
          const [fx,fy]=distortStep(ax,ay);
          ax += (x - fx) * 0.85;
          ay += (y - fy) * 0.85;
        }
        x=ax; y=ay;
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
    const key=[w,h,full,c.turns,c.angle,c.horizontal,c.vertical,c.distortion,c.aspect,...c.crop,
      c.opticalProfile ? JSON.stringify(c.opticalProfile) : ""].join("/");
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
