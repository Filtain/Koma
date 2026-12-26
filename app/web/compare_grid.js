// compare_grid.js — Synchronized 2-Up / 4-Up Multi-Photo Compare & Vision Burst Clustering UI.
window.KomaCompareGrid = {
  init(ctx) {
    const {
      state, lib, postNative, showToast, textHTML,
      setGridMode, selectPhotoById, syncSoftProofUI, scheduleMetalCanvasSync,
    } = ctx;

    const backdrop = document.getElementById("burst-compare-backdrop");
    const panesEl = document.getElementById("burst-compare-panes");
    const zoomLabel = document.getElementById("bc-zoom-label");
    const stacksBar = document.getElementById("bc-stacks-bar");
    const btnApplyBest = document.getElementById("btn-bc-apply-best");

    let activeIds = [];
    let scoreById = {};
    let lastClusters = null;
    let zoom = 1.0;
    let panX = 0.0;
    let panY = 0.0;
    let drag = null;

    function applySyncTransform() {
      if (zoomLabel) zoomLabel.textContent = zoom <= 1.01 ? "适应" : `${Math.round(zoom * 100)}%`;
      panesEl?.querySelectorAll(".bc-img").forEach((img) => {
        img.style.transform = `translate(${panX}px, ${panY}px) scale(${zoom})`;
      });
    }

    function setZoom(next) {
      zoom = Math.max(1.0, Math.min(4.0, Math.round(next * 100) / 100));
      if (zoom <= 1.01) {
        zoom = 1.0;
        panX = 0;
        panY = 0;
      }
      applySyncTransform();
    }

    function formatExifLine(p) {
      const parts = [];
      if (p.camera) parts.push(p.camera);
      if (p.lens) parts.push(p.lens);
      if (p.focalMm > 0) parts.push(`${Math.round(p.focalMm)}mm`);
      if (p.aperture > 0) parts.push(`f/${p.aperture}`);
      if (p.shutter) parts.push(p.shutter);
      if (p.iso > 0) parts.push(`ISO ${p.iso}`);
      return parts.join(" · ") || `${p.width || 0}×${p.height || 0}`;
    }

    function renderPanes() {
      if (!panesEl) return;
      const count = activeIds.length;
      panesEl.dataset.cols = count <= 2 ? "2" : "4";
      panesEl.innerHTML = "";
      activeIds.forEach((pid) => {
        const p = lib.photos.find((x) => x.id === pid);
        if (!p) return;
        const sc = scoreById[pid];
        const card = document.createElement("div");
        card.className = "bc-pane" + (sc?.isBestPick ? " is-best" : "");
        card.dataset.photoId = pid;
        const badgeHtml = sc
          ? `<span class="bc-score-badge ${sc.isBestPick ? "best" : ""}">${sc.isBestPick ? "★ 最佳 · " : ""}综合 ${Math.round(sc.overallScore)} · 锐度 ${Math.round(sc.sharpnessScore)}</span>`
          : "";
        let starsHtml = "";
        for (let s = 1; s <= 5; ++s) {
          starsHtml += `<button type="button" class="bc-star ${(p.rating || 0) >= s ? "on" : ""}" data-star="${s}" title="${s} 星">★</button>`;
        }
        card.innerHTML = `
          <div class="bc-pane-head">
            <div class="bc-pane-meta">
              <span class="bc-name" title="${textHTML(p.filename)}">${textHTML(p.filename)}</span>
              <span class="bc-exif">${textHTML(formatExifLine(p))}</span>
            </div>
            ${badgeHtml}
          </div>
          <div class="bc-stage">
            <img class="bc-img" src="chromafilm://app/__compare_photo?id=${encodeURIComponent(pid)}" draggable="false" alt="${textHTML(p.filename)}" />
          </div>
          <div class="bc-pane-foot">
            <div class="bc-stars">${starsHtml}</div>
            <div class="bc-foot-actions">
              <button type="button" class="mini-pill bc-fav ${p.favorite ? "active" : ""}" title="收藏">♥</button>
              <button type="button" class="mini-pill bc-open">进入暗房</button>
            </div>
          </div>`;

        const stage = card.querySelector(".bc-stage");
        stage.addEventListener("wheel", (e) => {
          e.preventDefault();
          const factor = e.deltaY < 0 ? 1.2 : 0.84;
          setZoom(zoom * factor);
        }, { passive: false });
        stage.addEventListener("dblclick", () => {
          setZoom(zoom > 1.2 ? 1.0 : 2.0);
        });
        stage.addEventListener("pointerdown", (e) => {
          if (e.button !== 0 || zoom <= 1.01) return;
          drag = { sx: e.clientX, sy: e.clientY, ox: panX, oy: panY };
          stage.setPointerCapture(e.pointerId);
        });
        stage.addEventListener("pointermove", (e) => {
          if (!drag) return;
          panX = drag.ox + (e.clientX - drag.sx);
          panY = drag.oy + (e.clientY - drag.sy);
          applySyncTransform();
        });
        const stopDrag = () => { drag = null; };
        stage.addEventListener("pointerup", stopDrag);
        stage.addEventListener("pointercancel", stopDrag);

        card.querySelectorAll(".bc-star").forEach((btn) => {
          btn.addEventListener("click", () => {
            const val = parseInt(btn.dataset.star, 10) || 0;
            const next = (p.rating || 0) === val ? 0 : val;
            p.rating = next;
            postNative("updateMeta", { photoIds: [pid], rating: next });
            card.querySelectorAll(".bc-star").forEach((b) =>
              b.classList.toggle("on", (parseInt(b.dataset.star, 10) || 0) <= next)
            );
          });
        });
        card.querySelector(".bc-fav")?.addEventListener("click", (ev) => {
          p.favorite = !p.favorite;
          ev.currentTarget.classList.toggle("active", p.favorite);
          postNative("updateMeta", { photoIds: [pid], favorite: p.favorite });
        });
        card.querySelector(".bc-open")?.addEventListener("click", () => {
          close();
          if (lib.gridMode) setGridMode(false);
          selectPhotoById(pid);
        });
        panesEl.appendChild(card);
      });
      applySyncTransform();
    }

    function renderStacksBar() {
      if (!stacksBar) return;
      if (!lastClusters || !lastClusters.clusters?.length) {
        stacksBar.hidden = true;
        if (btnApplyBest) btnApplyBest.hidden = true;
        return;
      }
      stacksBar.hidden = false;
      if (btnApplyBest) btnApplyBest.hidden = false;
      stacksBar.innerHTML = "";
      lastClusters.clusters.forEach((cl) => {
        const pill = document.createElement("button");
        pill.type = "button";
        pill.className = "mini-pill bc-stack-pill" + (cl.isBurst ? " is-burst" : "");
        const bestName = cl.bestPick?.filename || "";
        pill.textContent = cl.isBurst
          ? `连拍 #${cl.clusterId} (${cl.count} 张) · 最佳 ${bestName}`
          : `单张 #${cl.clusterId} · ${bestName}`;
        pill.addEventListener("click", () => {
          const ids = (cl.members || []).map((m) => m.photoId).filter(Boolean).slice(0, 4);
          if (ids.length) {
            activeIds = ids;
            setZoom(1.0);
            renderPanes();
          }
        });
        stacksBar.appendChild(pill);
      });
    }

    function open(photoIds, clusterData = null) {
      const online = lib.photos.filter((p) => p.exists !== false);
      let chosen = Array.isArray(photoIds) && photoIds.length
        ? photoIds.filter((id) => online.some((p) => p.id === id))
        : [...lib.selectedIds].filter((id) => online.some((p) => p.id === id));
      if (chosen.length < 2 && !clusterData) {
        chosen = online.slice(0, Math.min(4, online.length)).map((p) => p.id);
      }
      if (chosen.length < 2 && !clusterData) {
        showToast("多图同步对比至少需要图库中有 2 张在线照片");
        return;
      }
      lastClusters = clusterData;
      scoreById = {};
      if (clusterData?.clusters) {
        for (const cl of clusterData.clusters) {
          for (const m of (cl.members || [])) {
            if (m.photoId) scoreById[m.photoId] = m;
          }
        }
      }
      activeIds = chosen.slice(0, 4);
      state.burstCompareOpen = true;
      backdrop?.classList.add("open");
      backdrop?.setAttribute("aria-hidden", "false");
      setZoom(1.0);
      renderStacksBar();
      renderPanes();
      syncSoftProofUI();
      scheduleMetalCanvasSync();
    }

    function close() {
      state.burstCompareOpen = false;
      backdrop?.classList.remove("open");
      backdrop?.setAttribute("aria-hidden", "true");
      syncSoftProofUI();
      scheduleMetalCanvasSync();
    }

    function runVisionClustering() {
      const online = lib.photos.filter((p) => p.exists !== false);
      const chosen = lib.selectedIds.size >= 2
        ? online.filter((p) => lib.selectedIds.has(p.id))
        : online;
      if (chosen.length < 2) {
        showToast("连拍聚类至少需要 2 张在线照片");
        return;
      }
      showToast(`正在使用本机 Apple Vision 聚类分析 ${Math.min(60, chosen.length)} 张照片…`);
      postNative("clusterBurstPhotos", {
        photoIds: chosen.slice(0, 60).map((p) => p.id),
        distanceThreshold: 0.55,
        applyBestPickRatings: false,
      });
    }

    function onClusterResult(res) {
      if (!res?.ok || !res.clusters?.length) {
        showToast(res?.message || "连拍聚类未能完成");
        return;
      }
      const bursts = res.clusters.filter((c) => c.isBurst);
      const firstBurst = bursts[0] || res.clusters[0];
      const ids = (firstBurst.members || []).map((m) => m.photoId).filter(Boolean).slice(0, 4);
      showToast(`Vision 聚类完成：${res.evaluatedCount} 张 → ${res.clusterCount} 组（含 ${bursts.length} 组连拍）`);
      open(ids.length ? ids : res.bestPicks.slice(0, 4).map((b) => b.photoId), res);
    }

    document.getElementById("btn-grid-compare")?.addEventListener("click", () => open());
    document.getElementById("btn-grid-cluster")?.addEventListener("click", runVisionClustering);
    document.getElementById("btn-close-burst-compare")?.addEventListener("click", close);
    backdrop?.addEventListener("click", (e) => { if (e.target === backdrop) close(); });
    document.getElementById("btn-bc-zoom-fit")?.addEventListener("click", () => setZoom(1.0));
    document.getElementById("btn-bc-zoom-100")?.addEventListener("click", () => setZoom(2.0));
    document.getElementById("btn-bc-zoom-200")?.addEventListener("click", () => setZoom(3.0));
    btnApplyBest?.addEventListener("click", () => {
      if (!lastClusters?.bestPicks?.length) return;
      const bestIds = lastClusters.bestPicks.map((b) => b.photoId).filter(Boolean);
      postNative("updateMeta", { photoIds: bestIds, rating: 4, favorite: true });
      bestIds.forEach((id) => {
        const p = lib.photos.find((x) => x.id === id);
        if (p) { p.rating = 4; p.favorite = true; }
      });
      renderPanes();
      showToast(`已为全部 ${bestIds.length} 组最佳挑片标记 ★4 + 收藏`);
    });

    return { open, close, runVisionClustering, onClusterResult };
  }
};
