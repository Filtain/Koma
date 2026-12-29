// compare_grid.js — Synchronized 2-Up / 4-Up Multi-Photo Compare & Vision Burst Clustering UI.
window.KomaCompareGrid = {
  init(ctx) {
    const {
      state, lib, postNative, showToast, textHTML,
      setGridMode, selectPhotoById, syncSoftProofUI, scheduleMetalCanvasSync, syncActiveMetaUI,
      onLibraryMutated,
    } = ctx;

    const backdrop = document.getElementById("burst-compare-backdrop");
    const panesEl = document.getElementById("burst-compare-panes");
    const zoomLabel = document.getElementById("bc-zoom-label");
    const stacksBar = document.getElementById("bc-stacks-bar");
    const btnApplyBest = document.getElementById("btn-bc-apply-best");
    const btnModeToggle = document.getElementById("btn-bc-mode-toggle");
    const btnCluster = document.getElementById("btn-grid-cluster");

    let activeIds = [];
    let scoreById = {};
    let lastClusters = null;
    let activeClusterIdx = 0;
    let focusedPaneId = "";
    let compareMode = "orig"; // "orig" (focus check) | "graded" (graded look)
    let clusteringBusy = false;
    let zoom = 1.0;
    let panX = 0.0;
    let panY = 0.0;
    let drag = null;

    const isEn = () => !!(window.KomaI18n && window.KomaI18n.lang === "en");
    const t = (zh, en) => (isEn() ? en : zh);

    function clampComparePan(nextX, nextY) {
      if (zoom <= 1.01) return { x: 0, y: 0 };
      const sampleStage = panesEl?.querySelector(".bc-stage");
      const sw = sampleStage ? sampleStage.clientWidth : 480;
      const sh = sampleStage ? sampleStage.clientHeight : 360;
      const maxX = Math.max(40, (sw * (zoom - 1)) * 0.55);
      const maxY = Math.max(40, (sh * (zoom - 1)) * 0.55);
      return {
        x: Math.max(-maxX, Math.min(maxX, nextX)),
        y: Math.max(-maxY, Math.min(maxY, nextY)),
      };
    }

    function applySyncTransform() {
      const clamped = clampComparePan(panX, panY);
      panX = clamped.x;
      panY = clamped.y;
      if (zoomLabel) zoomLabel.textContent = zoom <= 1.01 ? t("适应", "Fit") : `${Math.round(zoom * 100)}%`;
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

    function syncModeToggleUI() {
      if (!btnModeToggle) return;
      const graded = compareMode === "graded";
      btnModeToggle.classList.toggle("active", graded);
      btnModeToggle.textContent = graded
        ? t("视图：已调成片", "View: Graded")
        : t("视图：原片核焦", "View: Focus Check");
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

    function ratePhoto(pid, val) {
      const p = lib.photos.find((x) => x.id === pid);
      if (!p) return;
      const next = val === 0 ? 0 : ((p.rating || 0) === val ? 0 : val);
      p.rating = next;
      if (pid === state.photoId) {
        state.rating = next;
        syncActiveMetaUI?.();
      }
      postNative("updateMeta", { photoIds: [pid], rating: next });
      const card = panesEl?.querySelector(`.bc-pane[data-photo-id="${CSS.escape(pid)}"]`);
      card?.querySelectorAll(".bc-star").forEach((b) =>
        b.classList.toggle("on", (parseInt(b.dataset.star, 10) || 0) <= next)
      );
      if (onLibraryMutated) onLibraryMutated();
    }

    function renderPanes() {
      if (!panesEl) return;
      const count = activeIds.length;
      panesEl.dataset.cols = count <= 2 ? "2" : "4";
      panesEl.innerHTML = "";
      if (!focusedPaneId || !activeIds.includes(focusedPaneId)) {
        focusedPaneId = activeIds[0] || "";
      }
      activeIds.forEach((pid) => {
        const p = lib.photos.find((x) => x.id === pid);
        if (!p) return;
        const sc = scoreById[pid];
        const card = document.createElement("div");
        card.className = "bc-pane" + (sc?.isBestPick ? " is-best" : "") + (pid === focusedPaneId ? " is-focused" : "");
        card.dataset.photoId = pid;
        const badgeHtml = sc
          ? `<span class="bc-score-badge ${sc.isBestPick ? "best" : ""}">${sc.isBestPick ? t("★ 最佳 · ", "★ Best · ") : ""}${t("综合", "Score")} ${Math.round(sc.overallScore)} · ${t("锐度", "Sharp")} ${Math.round(sc.sharpnessScore)}</span>`
          : "";
        let starsHtml = "";
        for (let s = 1; s <= 5; ++s) {
          starsHtml += `<button type="button" class="bc-star ${(p.rating || 0) >= s ? "on" : ""}" data-star="${s}" title="${s}${t(" 星", "★")}">★</button>`;
        }
        const imgUrl = window.KomaBridge.url("__compare_photo", {
          id: pid,
          mode: compareMode,
          v: compareMode === "graded" ? Date.now() : undefined,
        });
        card.innerHTML = `
          <div class="bc-pane-head">
            <div class="bc-pane-meta">
              <span class="bc-name" title="${textHTML(p.filename)}">${textHTML(p.filename)}</span>
              <span class="bc-exif">${textHTML(formatExifLine(p))}</span>
            </div>
            ${badgeHtml}
          </div>
          <div class="bc-stage">
            <img class="bc-img" src="${imgUrl}" draggable="false" alt="${textHTML(p.filename)}" />
          </div>
          <div class="bc-pane-foot">
            <div class="bc-stars">${starsHtml}</div>
            <div class="bc-foot-actions">
              <button type="button" class="mini-pill bc-fav ${p.favorite ? "active" : ""}" title="${t("收藏", "Favorite")}">♥</button>
              <button type="button" class="mini-pill bc-open">${t("进入暗房", "Open in Darkroom")}</button>
            </div>
          </div>`;

        card.addEventListener("pointerenter", () => {
          focusedPaneId = pid;
          panesEl.querySelectorAll(".bc-pane").forEach((el) =>
            el.classList.toggle("is-focused", el.dataset.photoId === pid)
          );
        });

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
          focusedPaneId = pid;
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
            ratePhoto(pid, parseInt(btn.dataset.star, 10) || 0);
          });
        });
        card.querySelector(".bc-fav")?.addEventListener("click", (ev) => {
          p.favorite = !p.favorite;
          ev.currentTarget.classList.toggle("active", p.favorite);
          if (pid === state.photoId) {
            state.favorite = p.favorite;
            syncActiveMetaUI?.();
          }
          postNative("updateMeta", { photoIds: [pid], favorite: p.favorite });
          if (onLibraryMutated) onLibraryMutated();
        });
        card.querySelector(".bc-open")?.addEventListener("click", () => {
          close();
          if (lib.gridMode) setGridMode(false);
          selectPhotoById(pid);
        });
        panesEl.appendChild(card);
      });
      syncModeToggleUI();
      applySyncTransform();
    }

    function selectClusterByIndex(idx) {
      if (!lastClusters?.clusters?.length) return;
      const total = lastClusters.clusters.length;
      activeClusterIdx = ((idx % total) + total) % total;
      const cl = lastClusters.clusters[activeClusterIdx];
      const ids = (cl.members || []).map((m) => m.photoId).filter(Boolean).slice(0, 4);
      if (ids.length) {
        activeIds = ids;
        setZoom(1.0);
        renderStacksBar();
        renderPanes();
      }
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
      lastClusters.clusters.forEach((cl, idx) => {
        const pill = document.createElement("button");
        pill.type = "button";
        pill.className = "mini-pill bc-stack-pill" +
          (cl.isBurst ? " is-burst" : "") +
          (idx === activeClusterIdx ? " active" : "");
        const bestName = cl.bestPick?.filename || "";
        pill.textContent = cl.isBurst
          ? t(`连拍 #${cl.clusterId} (${cl.count} 张) · 最佳 ${bestName}`,
              `Burst #${cl.clusterId} (${cl.count}) · Best ${bestName}`)
          : t(`单张 #${cl.clusterId} · ${bestName}`,
              `Single #${cl.clusterId} · ${bestName}`);
        pill.addEventListener("click", () => selectClusterByIndex(idx));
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
        showToast(t("多图同步对比至少需要图库中有 2 张在线照片",
                    "Synced compare needs at least 2 online photos in the library"));
        return;
      }
      lastClusters = clusterData;
      activeClusterIdx = 0;
      scoreById = {};
      if (clusterData?.clusters) {
        const burstIdx = clusterData.clusters.findIndex((c) => c.isBurst);
        if (burstIdx >= 0) activeClusterIdx = burstIdx;
        for (const cl of clusterData.clusters) {
          for (const m of (cl.members || [])) {
            if (m.photoId) scoreById[m.photoId] = m;
          }
        }
      }
      activeIds = chosen.slice(0, 4);
      focusedPaneId = activeIds[0] || "";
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
      if (!state.burstCompareOpen) return;
      state.burstCompareOpen = false;
      backdrop?.classList.remove("open");
      backdrop?.setAttribute("aria-hidden", "true");
      syncSoftProofUI();
      scheduleMetalCanvasSync();
    }

    function runVisionClustering() {
      if (clusteringBusy) return;
      const online = lib.photos.filter((p) => p.exists !== false);
      const chosen = lib.selectedIds.size >= 2
        ? online.filter((p) => lib.selectedIds.has(p.id))
        : online;
      if (chosen.length < 2) {
        showToast(t("连拍聚类至少需要 2 张在线照片",
                    "Burst clustering needs at least 2 online photos"));
        return;
      }
      clusteringBusy = true;
      if (btnCluster) btnCluster.disabled = true;
      const count = Math.min(60, chosen.length);
      showToast(t(`正在本机分析 ${count} 张照片的相似度…`,
                  `Comparing ${count} photos on this device…`));
      postNative("clusterBurstPhotos", {
        photoIds: chosen.slice(0, 60).map((p) => p.id),
        distanceThreshold: 0.55,
        applyBestPickRatings: false,
      });
    }

    function onClusterResult(res) {
      clusteringBusy = false;
      if (btnCluster) btnCluster.disabled = false;
      if (!res?.ok || !res.clusters?.length) {
        showToast(res?.message || t("连拍聚类未能完成", "Burst clustering failed"));
        return;
      }
      const bursts = res.clusters.filter((c) => c.isBurst);
      const firstBurst = bursts[0] || res.clusters[0];
      const ids = (firstBurst.members || []).map((m) => m.photoId).filter(Boolean).slice(0, 4);
      const algo = window.KomaBridge.platform === "windows" ? t("本地相似度", "Visual similarity") : "Vision";
      showToast(t(`${algo}聚类完成：${res.evaluatedCount} 张 → ${res.clusterCount} 组（含 ${bursts.length} 组连拍）`,
                  `${algo} clustering done: ${res.evaluatedCount} photos → ${res.clusterCount} groups (${bursts.length} bursts)`));
      open(ids.length ? ids : res.bestPicks.slice(0, 4).map((b) => b.photoId), res);
    }

    // Keyboard shortcuts while Compare modal is open (capture phase so we intercept before app.js):
    // Escape, Left/Right clusters, 0-5 rate focused pane
    window.addEventListener("keydown", (e) => {
      if (!state.burstCompareOpen) return;
      if (e.key === "Escape") {
        e.preventDefault();
        e.stopImmediatePropagation();
        close();
        return;
      }
      if (e.key === "ArrowLeft" && lastClusters?.clusters?.length > 1) {
        e.preventDefault();
        e.stopImmediatePropagation();
        selectClusterByIndex(activeClusterIdx - 1);
      } else if (e.key === "ArrowRight" && lastClusters?.clusters?.length > 1) {
        e.preventDefault();
        e.stopImmediatePropagation();
        selectClusterByIndex(activeClusterIdx + 1);
      } else if (!e.metaKey && !e.ctrlKey && !e.altKey && e.key >= "0" && e.key <= "5" && focusedPaneId) {
        e.preventDefault();
        e.stopImmediatePropagation();
        ratePhoto(focusedPaneId, parseInt(e.key, 10));
      }
    }, true);

    document.getElementById("btn-grid-compare")?.addEventListener("click", () => open());
    btnCluster?.addEventListener("click", runVisionClustering);
    document.getElementById("btn-close-burst-compare")?.addEventListener("click", close);
    backdrop?.addEventListener("click", (e) => { if (e.target === backdrop) close(); });
    document.getElementById("btn-bc-zoom-fit")?.addEventListener("click", () => setZoom(1.0));
    document.getElementById("btn-bc-zoom-100")?.addEventListener("click", () => setZoom(2.0));
    document.getElementById("btn-bc-zoom-200")?.addEventListener("click", () => setZoom(3.0));
    btnModeToggle?.addEventListener("click", () => {
      compareMode = (compareMode === "orig") ? "graded" : "orig";
      renderPanes();
    });
    btnApplyBest?.addEventListener("click", () => {
      if (!lastClusters?.bestPicks?.length) return;
      const bestIds = lastClusters.bestPicks.map((b) => b.photoId).filter(Boolean);
      postNative("updateMeta", { photoIds: bestIds, rating: 4, favorite: true });
      bestIds.forEach((id) => {
        const p = lib.photos.find((x) => x.id === id);
        if (p) { p.rating = 4; p.favorite = true; }
      });
      renderPanes();
      if (onLibraryMutated) onLibraryMutated();
      showToast(t(`已为全部 ${bestIds.length} 组最佳挑片标记 ★4 + 收藏`,
                  `Marked all ${bestIds.length} best picks as ★4 + Favorite`));
    });

    return {
      open,
      close,
      runVisionClustering,
      onClusterResult,
      getPan: () => ({ zoom, panX, panY }),
      setZoom,
      getMode: () => compareMode,
    };
  }
};
