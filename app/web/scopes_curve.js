// scopes_curve.js — Real-Time GPU 4-Channel Color Histogram & Monotonic Tone Curve Renderer.
// Extracted from app.js to keep viewport telemetry and spline math cleanly modularized.
window.KomaScopesCurve = {
  create({ state, getGradeUI }) {
    const histCanvas = document.getElementById("hist-canvas");
    const histCtx = histCanvas ? histCanvas.getContext("2d") : null;
    // #curve-canvas is injected dynamically by KomaGrade() after KomaScopesCurve.create();
    // resolve lazily so Tone Curve always draws reliably regardless of module init order.
    let curveCanvas = null;
    let curveCtx = null;
    function ensureCurveCanvas() {
      if (!curveCanvas || !curveCanvas.isConnected) {
        curveCanvas = document.getElementById("curve-canvas");
        curveCtx = curveCanvas ? curveCanvas.getContext("2d") : null;
      }
      return !!(curveCanvas && curveCtx);
    }

    function evalMonotonicSpline(pts, x) {
      if (!pts || pts.length < 2) return x;
      const s = [...pts].sort((a, b) => a[0] - b[0]);
      if (x <= s[0][0]) return s[0][1];
      if (x >= s[s.length - 1][0]) return s[s.length - 1][1];
      const n = s.length;
      const dx = [], dy = [], d = [], m = new Array(n).fill(0);
      for (let i = 0; i < n - 1; ++i) {
        dx[i] = Math.max(s[i + 1][0] - s[i][0], 1e-5);
        dy[i] = s[i + 1][1] - s[i][1];
        d[i] = dy[i] / dx[i];
      }
      m[0] = d[0];
      m[n - 1] = d[n - 2];
      for (let i = 1; i < n - 1; ++i) {
        m[i] = (d[i - 1] * d[i] <= 0) ? 0 : 0.5 * (d[i - 1] + d[i]);
      }
      for (let i = 0; i < n - 1; ++i) {
        if (Math.abs(d[i]) < 1e-6) {
          m[i] = 0;
          m[i + 1] = 0;
        } else {
          const a = m[i] / d[i], b = m[i + 1] / d[i];
          const h = Math.hypot(a, b);
          if (h > 3) {
            const t = 3 / h;
            m[i] = t * a * d[i];
            m[i + 1] = t * b * d[i];
          }
        }
      }
      let seg = 0;
      while (seg + 1 < n && s[seg + 1][0] < x) seg++;
      const h = dx[seg], t = (x - s[seg][0]) / h, t2 = t * t, t3 = t2 * t;
      const y = (2 * t3 - 3 * t2 + 1) * s[seg][1] + (t3 - 2 * t2 + t) * h * m[seg] +
                (-2 * t3 + 3 * t2) * s[seg + 1][1] + (t3 - t2) * h * m[seg + 1];
      return Math.max(0, Math.min(1, y));
    }

    function drawCurveCanvas() {
      if (!ensureCurveCanvas()) return;
      const dpr = window.devicePixelRatio || 1;
      const cw = curveCanvas.clientWidth || 248;
      const ch = curveCanvas.clientHeight || 156;
      if (cw <= 0 || ch <= 0) return;
      if (curveCanvas.width !== Math.round(cw * dpr) || curveCanvas.height !== Math.round(ch * dpr)) {
        curveCanvas.width = Math.round(cw * dpr);
        curveCanvas.height = Math.round(ch * dpr);
      }
      const ctx = curveCtx;
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.clearRect(0, 0, cw, ch);

      if (state.lastHist && state.lastHist.luma) {
        ctx.beginPath();
        ctx.moveTo(0, ch);
        for (let i = 0; i < 256; ++i) {
          ctx.lineTo((i / 255) * cw, ch - (state.lastHist.luma[i] / 255) * (ch * 0.72));
        }
        ctx.lineTo(cw, ch);
        ctx.closePath();
        ctx.fillStyle = "rgba(255, 255, 255, 0.06)";
        ctx.fill();
      }

      ctx.strokeStyle = "rgba(255, 255, 255, 0.08)";
      ctx.lineWidth = 1;
      for (let i = 1; i < 4; ++i) {
        const gx = (cw * i) / 4, gy = (ch * i) / 4;
        ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, ch); ctx.stroke();
        ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(cw, gy); ctx.stroke();
      }
      ctx.strokeStyle = "rgba(255, 255, 255, 0.14)";
      ctx.setLineDash([3, 3]);
      ctx.beginPath(); ctx.moveTo(0, ch); ctx.lineTo(cw, 0); ctx.stroke();
      ctx.setLineDash([]);

      const chColors = {
        curveLuma: "#f8fafc",
        curveLight: "#f5b579",
        curveR: "#f87171",
        curveG: "#4ade80",
        curveB: "#60a5fa",
      };
      const pts = state.grading[state.activeCurveCh];
      if (Array.isArray(pts) && pts.length >= 2) {
        ctx.beginPath();
        for (let i = 0; i <= 128; ++i) {
          const x = i / 128;
          const y = evalMonotonicSpline(pts, x);
          const px = x * cw;
          const py = (1 - y) * ch;
          if (i === 0) ctx.moveTo(px, py);
          else ctx.lineTo(px, py);
        }
        ctx.strokeStyle = chColors[state.activeCurveCh] || "#fff";
        ctx.lineWidth = 2;
        ctx.stroke();

        const gradeUI = getGradeUI();
        const selIdx = gradeUI ? gradeUI.selected() : -1;
        pts.forEach(([x, y], index) => {
          const px = x * cw, py = (1 - y) * ch;
          ctx.beginPath();
          ctx.arc(px, py, 5, 0, Math.PI * 2);
          ctx.fillStyle = index === selIdx ? "#f5b579" : "#0e1015";
          ctx.fill();
          ctx.lineWidth = 2;
          ctx.strokeStyle = chColors[state.activeCurveCh] || "#fff";
          ctx.stroke();
        });
      }
      ctx.restore();
    }

    function drawHistogram(hist) {
      if (!histCanvas || !histCtx) return;
      state.lastHist = hist;
      const dpr = window.devicePixelRatio || 1;
      const cw = histCanvas.clientWidth || 276;
      const ch = histCanvas.clientHeight || 78;
      if (histCanvas.width !== Math.round(cw * dpr) || histCanvas.height !== Math.round(ch * dpr)) {
        histCanvas.width = Math.round(cw * dpr);
        histCanvas.height = Math.round(ch * dpr);
      }
      const ctx = histCtx;
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.clearRect(0, 0, cw, ch);

      ctx.strokeStyle = "rgba(255,255,255,0.07)";
      ctx.lineWidth = 1;
      for (let i = 1; i < 5; ++i) {
        const x = Math.round((cw * i) / 5) + 0.5;
        ctx.beginPath();
        ctx.moveTo(x, 0);
        ctx.lineTo(x, ch);
        ctx.stroke();
      }

      if (!hist || !hist.r) {
        ctx.restore();
        return;
      }

      const drawFill = (arr, color) => {
        ctx.beginPath();
        ctx.moveTo(0, ch);
        for (let i = 0; i < 256; ++i) {
          const x = (i / 255) * cw;
          const y = ch - (arr[i] / 255) * (ch - 5);
          ctx.lineTo(x, y);
        }
        ctx.lineTo(cw, ch);
        ctx.closePath();
        ctx.fillStyle = color;
        ctx.fill();
      };

      ctx.globalCompositeOperation = "screen";
      drawFill(hist.r, "rgba(239, 78, 78, 0.72)");
      drawFill(hist.g, "rgba(68, 214, 118, 0.68)");
      drawFill(hist.b, "rgba(76, 146, 255, 0.75)");

      ctx.globalCompositeOperation = "source-over";
      ctx.beginPath();
      for (let i = 0; i < 256; ++i) {
        const x = (i / 255) * cw;
        const y = ch - (hist.luma[i] / 255) * (ch - 5);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = "rgba(255, 255, 255, 0.58)";
      ctx.lineWidth = 1.1;
      ctx.stroke();
      ctx.restore();

      const shPct = Number(hist.shadowClipPct || 0);
      const hiPct = Number(hist.highlightClipPct || 0);
      document.getElementById("clip-shadow-val").textContent = `${shPct.toFixed(1)}%`;
      document.getElementById("clip-highlight-val").textContent = `${hiPct.toFixed(1)}%`;
      document.getElementById("clip-shadow-badge").classList.toggle("warn", shPct >= 0.5);
      document.getElementById("clip-highlight-badge").classList.toggle("warn", hiPct >= 0.5);
      window.__chromaHistReady = true;
      drawCurveCanvas();
    }

    return { drawHistogram, evalMonotonicSpline, drawCurveCanvas };
  }
};
