/**
 * Single-Context WebGL2 Optical Liquid Glass Renderer
 * Inspired directly by liquidglass.onemorethink.dev/docs:
 *  - One global WebGL2 renderer draws optical rim refractions, chromatic dispersion,
 *    and specular bevel highlights for every `[data-glass-gl="true"]` element.
 *  - Automatically sleeps when pointer/layout motion ceases (0% idle GPU overhead!).
 *  - Gracefully falls back to CSS backdrop-filter if WebGL2 or reduced-motion applies.
 */

class LiquidGlassRenderer {
  constructor(canvas) {
    this.canvas = canvas;
    this.gl = null;
    this.program = null;
    this.bgTex = null;
    this.hasBg = false;
    this.pointer = { x: -9999, y: -9999, down: 0 };
    this.dirty = true;
    this.idleFrames = 0;
    this.rafId = null;

    const reduced = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    if (reduced) return;

    // This decorative layer is optional. A failed WebGL allocation must not
    // interrupt startup, image presentation, or native Metal processing.
    try {
      this.gl = canvas.getContext("webgl2", { alpha: true, antialias: true, premultipliedAlpha: true });
      if (!this.gl || !this._initPipeline()) {
        this.gl = null;
        return;
      }
    } catch (error) {
      this.gl = null;
      console.warn("Glass overlay unavailable", error);
      return;
    }
    canvas.addEventListener("webglcontextlost", () => {
      this.gl = null;
      this.hasBg = false;
      document.documentElement.classList.remove("gl-glass-ready");
    }, { once: true });

    document.documentElement.classList.add("gl-glass-ready");
    window.__chromaGlass = this;
    this._bindEvents();
    this._resize();
    this.wake();
  }

  _initPipeline() {
    const gl = this.gl;
    const vsSrc = `#version 300 es
      in vec2 a_pos;
      out vec2 v_uv;
      void main() {
        v_uv = a_pos * 0.5 + 0.5;
        gl_Position = vec4(a_pos, 0.0, 1.0);
      }
    `;

    // Real SDF rounded-rect optical glass shader: Snell rim lensing + RGB chromatic dispersion + specular fresnel
    const fsSrc = `#version 300 es
      precision highp float;
      in vec2 v_uv;
      out vec4 fragColor;

      uniform vec2 u_res;
      uniform vec2 u_mouse;
      uniform vec4 u_rect;      // x, y, w, h in CSS px (origin top-left)
      uniform float u_radius;   // border-radius px
      uniform float u_opacity;  // host element opacity
      uniform vec3 u_tint;      // subtle glass tint
      uniform float u_hasBg;
      uniform vec4 u_bgRect;    // rendered photo bounding box in CSS px
      uniform sampler2D u_bgTex;

      float sdRoundBox(vec2 p, vec2 b, float r) {
        vec2 q = abs(p) - b + r;
        return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
      }

      vec3 sampleBackdrop(vec2 px) {
        if (u_hasBg < 0.5) {
          vec2 g = px / max(u_res, vec2(1.0));
          return vec3(0.05 + 0.04 * (1.0 - g.y)) + u_tint * 0.08;
        }
        vec2 uv = (px - u_bgRect.xy) / max(u_bgRect.zw, vec2(1.0));
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
          return vec3(0.045, 0.048, 0.056);
        }
        return texture(u_bgTex, uv).rgb;
      }

      void main() {
        vec2 px = vec2(v_uv.x * u_res.x, (1.0 - v_uv.y) * u_res.y);
        vec2 center = u_rect.xy + 0.5 * u_rect.zw;
        vec2 halfSize = 0.5 * u_rect.zw;
        float r = min(u_radius, min(halfSize.x, halfSize.y));

        vec2 p = px - center;
        float d = sdRoundBox(p, halfSize, r);
        if (d > 1.2) discard;

        // Smooth anti-aliased edge coverage
        float alphaEdge = 1.0 - smoothstep(-0.7, 0.9, d);

        // Compute optical inward normal from SDF gradient near the beveled rim
        float eps = 1.0;
        vec2 grad = normalize(vec2(
          sdRoundBox(p + vec2(eps, 0.0), halfSize, r) - sdRoundBox(p - vec2(eps, 0.0), halfSize, r),
          sdRoundBox(p + vec2(0.0, eps), halfSize, r) - sdRoundBox(p - vec2(0.0, eps), halfSize, r)
        ) + vec2(1e-5));

        float rimBand = smoothstep(-22.0, 0.0, d);
        float rimSharp = smoothstep(-3.2, -0.3, d);

        // Cursor proximity swell & specular highlight
        float mDist = length(px - u_mouse);
        float mGlow = exp(-mDist * mDist / 16000.0);

        // Snell rim refraction + subtle RGB dispersion along the glass bezel
        vec2 refractShift = -grad * (rimBand * rimBand) * 14.0;
        vec2 disp = grad * rimBand * 1.9;

        vec3 col;
        col.r = sampleBackdrop(px + refractShift + disp).r;
        col.g = sampleBackdrop(px + refractShift).g;
        col.b = sampleBackdrop(px + refractShift - disp).b;

        // Subtle frosted glass tint + directional top-left specular Fresnel glint
        float lightAlign = clamp(dot(-grad, normalize(vec2(-0.55, -0.83))), 0.0, 1.0);
        float rimSpec = rimSharp * (0.20 + 0.42 * lightAlign + 0.28 * mGlow);
        float bottomSpec = rimSharp * clamp(dot(-grad, normalize(vec2(0.45, 0.89))), 0.0, 1.0) * 0.16;

        vec3 outRgb = col * 0.22 + u_tint * (0.04 + 0.06 * mGlow) + vec3(1.0) * (rimSpec + bottomSpec);
        float outAlpha = clamp(alphaEdge * u_opacity * (0.14 * rimBand + rimSpec + bottomSpec + 0.06 * mGlow), 0.0, 0.85);
        fragColor = vec4(outRgb * outAlpha, outAlpha);
      }
    `;

    const compile = (type, src) => {
      const sh = gl.createShader(type);
      if (!sh) return null;
      gl.shaderSource(sh, src);
      gl.compileShader(sh);
      if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
        console.warn("LiquidGlass shader error:", gl.getShaderInfoLog(sh));
        return null;
      }
      return sh;
    };

    const vs = compile(gl.VERTEX_SHADER, vsSrc);
    const fs = compile(gl.FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) return false;

    const prog = gl.createProgram();
    if (!prog) return false;
    gl.attachShader(prog, vs);
    gl.attachShader(prog, fs);
    gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return false;

    this.program = prog;
    const quad = new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]);
    this.vbo = gl.createBuffer();
    if (!this.vbo) return false;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
    gl.bufferData(gl.ARRAY_BUFFER, quad, gl.STATIC_DRAW);

    this.loc = {
      pos: gl.getAttribLocation(prog, "a_pos"),
      res: gl.getUniformLocation(prog, "u_res"),
      mouse: gl.getUniformLocation(prog, "u_mouse"),
      rect: gl.getUniformLocation(prog, "u_rect"),
      radius: gl.getUniformLocation(prog, "u_radius"),
      opacity: gl.getUniformLocation(prog, "u_opacity"),
      tint: gl.getUniformLocation(prog, "u_tint"),
      hasBg: gl.getUniformLocation(prog, "u_hasBg"),
      bgRect: gl.getUniformLocation(prog, "u_bgRect"),
      bgTex: gl.getUniformLocation(prog, "u_bgTex"),
    };

    this.bgTex = gl.createTexture();
    if (!this.bgTex) return false;
    gl.bindTexture(gl.TEXTURE_2D, this.bgTex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    return true;
  }

  _bindEvents() {
    window.addEventListener("resize", () => {
      this._resize();
      this.wake();
    });
    window.addEventListener("pointermove", (e) => {
      this.pointer.x = e.clientX;
      this.pointer.y = e.clientY;
      this.wake();
    }, { passive: true });
    window.addEventListener("pointerdown", () => this.wake(), { passive: true });
    if (window.ResizeObserver) {
      const ro = new ResizeObserver(() => this.wake());
      document.querySelectorAll('[data-glass-gl="true"]').forEach((el) => ro.observe(el));
    }
    if (window.MutationObserver) {
      const mo = new MutationObserver(() => this.wake());
      // Observe only top-level class/style attribute changes on glass hosts (never subtree/characterData)
      // so numeric slider ticks & histogram updates do not wake a 12-frame WebGL2 loop every frame.
      document.querySelectorAll('[data-glass-gl="true"]').forEach((el) => {
        mo.observe(el, { attributes: true, attributeFilter: ["class", "style"] });
      });
    }
  }

  _resize() {
    if (!this.gl) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    this.canvas.width = Math.max(1, Math.floor(window.innerWidth * dpr));
    this.canvas.height = Math.max(1, Math.floor(window.innerHeight * dpr));
    this.gl.viewport(0, 0, this.canvas.width, this.canvas.height);
  }

  updateBackdropImage(imgEl) {
    if (!this.gl || !imgEl || !imgEl.naturalWidth) {
      this.wake();
      return;
    }
    // Throttle & downscale backdrop texture to 256px (reduces per-slider GPU upload ~150x vs 3200px HD)
    const now = performance.now();
    if (this._lastBgTs && (now - this._lastBgTs) < 220) {
      return;
    }
    this._lastBgTs = now;
    if (!this._bgCanvas) {
      this._bgCanvas = document.createElement("canvas");
      this._bgCanvas.width = 256;
      this._bgCanvas.height = 256;
      this._bgCtx = this._bgCanvas.getContext("2d");
    }
    const gl = this.gl;
    gl.bindTexture(gl.TEXTURE_2D, this.bgTex);
    try {
      if (this._bgCtx) {
        this._bgCtx.drawImage(imgEl, 0, 0, 256, 256);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, this._bgCanvas);
      } else {
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, imgEl);
      }
      this.hasBg = true;
    } catch (_) {
      this.hasBg = false;
    } finally {
      this.wake();
    }
  }

  wake() {
    this.dirty = true;
    this.idleFrames = 0;
    if (!this.rafId && this.gl) {
      this.rafId = requestAnimationFrame(() => this._tick());
    }
  }

  _tick() {
    this.rafId = null;
    if (!this.gl) return;
    this._render();
    this.idleFrames++;
    // Sleep completely after 12 calm frames (exact liquidglass.onemorethink.dev philosophy)
    if (this.idleFrames < 12) {
      this.rafId = requestAnimationFrame(() => this._tick());
    }
  }

  _render() {
    const gl = this.gl;
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);

    gl.useProgram(this.program);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
    gl.enableVertexAttribArray(this.loc.pos);
    gl.vertexAttribPointer(this.loc.pos, 2, gl.FLOAT, false, 0, 0);

    gl.uniform2f(this.loc.res, window.innerWidth, window.innerHeight);
    gl.uniform2f(this.loc.mouse, this.pointer.x, this.pointer.y);

    const photoEl = document.getElementById("film-photo");
    let bgRect = [0, 0, 1, 1];
    let hasBg = 0.0;
    if (this.hasBg && photoEl && photoEl.offsetWidth > 0) {
      const r = photoEl.getBoundingClientRect();
      bgRect = [r.left, r.top, r.width, r.height];
      hasBg = 1.0;
    }
    gl.uniform1f(this.loc.hasBg, hasBg);
    gl.uniform4f(this.loc.bgRect, bgRect[0], bgRect[1], bgRect[2], bgRect[3]);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, this.bgTex);
    gl.uniform1i(this.loc.bgTex, 0);

    const hosts = document.querySelectorAll('[data-glass-gl="true"]');
    for (const el of hosts) {
      const cs = getComputedStyle(el);
      const op = parseFloat(cs.opacity);
      if (cs.display === "none" || cs.visibility === "hidden" || op < 0.04) continue;
      const rect = el.getBoundingClientRect();
      if (rect.width < 4 || rect.height < 4) continue;
      const rad = parseFloat(cs.borderTopLeftRadius) || 16;
      gl.uniform4f(this.loc.rect, rect.left, rect.top, rect.width, rect.height);
      gl.uniform1f(this.loc.radius, rad);
      gl.uniform1f(this.loc.opacity, op);
      gl.uniform3f(this.loc.tint, 0.85, 0.90, 1.0);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    }
  }
}

window.LiquidGlassRenderer = LiquidGlassRenderer;
