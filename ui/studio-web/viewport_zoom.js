// viewport_zoom.js — Canvas Zoom/Pan, Native MetalCanvas Sync, Soft-Proof/EDR, Split Compare & Virtual Copies.
// Extracted from app.js to isolate viewport geometry, gesture physics, and A/B variant presentation.
window.KomaViewportZoom = {
  init(ctx) {
    const {
      state, lib, postNative, showToast, glass, hasMount,
      serializeEdit, applySavedEditToUI, requestDevelop, requestGrading, flushSaveEdit, rememberEdit,
      drawHistogram, drawCurveCanvas, updateAllLenses,
      getGradeUI, getPhotoUI, getCompareKey,
    } = ctx;

    const btnCompare = document.getElementById("btn-compare");
    const compareBox = document.getElementById("compare-box");
    const splitHandle = document.getElementById("split-handle");
    const origClipWrap = document.getElementById("orig-clip-wrap");
    const origImg = document.getElementById("orig-photo");
    const filmImgEl = document.getElementById("film-photo");
    const zoomPill = document.getElementById("zoom-pill");
    const btnZoomIn = document.getElementById("btn-zoom-in");
    const btnZoomOut = document.getElementById("btn-zoom-out");
    const btnZoomFit = document.getElementById("btn-zoom-fit");
    const zoomHdBadge = document.getElementById("zoom-hd-badge");
    const softProofSelect = document.getElementById("soft-proof-select");
    const variantBar = document.getElementById("variant-bar");
    const variantPills = document.getElementById("variant-pills");
    const btnVariantAdd = document.getElementById("btn-variant-add");
    const btnVariantAB = document.getElementById("btn-variant-ab");
    const btnVariantExportAll = document.getElementById("btn-variant-export-all");
    const splitLeftTag = document.getElementById("split-left-tag");

    let hdUpgradeTimer = null;

    function clampPan(z, px, py) {
      if (z <= 1.001) return [0, 0];
      const maxP = Math.max(0, 0.5 - 0.5 / z);
      return [Math.max(-maxP, Math.min(maxP, px)), Math.max(-maxP, Math.min(maxP, py))];
    }

    function actualPixelZoom() {
      const natW = state.sourceWidth > 1 ? state.sourceWidth : (filmImgEl?.naturalWidth || state.photoWidth || 0);
      const boxW = compareBox?.clientWidth || 0;
      if (natW > 0 && boxW > 0) {
        const ratio = natW / boxW;
        return Math.max(1.5, Math.min(4.0, ratio > 1.15 ? ratio : 2.0));
      }
      return 2.0;
    }

    function applyZoomVisual() {
      const z = state.zoom;
      const zoomed = z > 1.001;
      const tf = zoomed
        ? `scale(${z.toFixed(4)}) translate(${(state.panX * 100).toFixed(4)}%, ${(state.panY * 100).toFixed(4)}%)`
        : "";
      if (filmImgEl) filmImgEl.style.transform = tf;
      if (origImg) origImg.style.transform = tf;
      const maskCanvasEl = document.getElementById("mask-canvas");
      if (maskCanvasEl) maskCanvasEl.style.transform = tf;
      if (compareBox) compareBox.classList.toggle("is-zoomed", zoomed);
      if (zoomPill) {
        const show = state.hasPhoto && !lib.gridMode && !lib.lightTableMode && !state.catalogOpen &&
                     !state.diptychOpen && !state.burstCompareOpen && state.inspectorTab !== "photo";
        zoomPill.hidden = !show;
        zoomPill.classList.toggle("zoomed", zoomed);
        if (btnZoomFit) {
          if (!zoomed) {
            btnZoomFit.textContent = (window.KomaI18n && window.KomaI18n.lang === "en") ? "Fit" : "适应";
          } else {
            const natW = state.sourceWidth > 1 ? state.sourceWidth : (filmImgEl?.naturalWidth || state.photoWidth || 0);
            const boxW = compareBox?.clientWidth || 0;
            const pct = (natW > 0 && boxW > 0)
              ? Math.round((z * boxW / natW) * 100)
              : Math.round(z * 100);
            btnZoomFit.textContent = `${pct}%`;
          }
        }
        if (zoomHdBadge) zoomHdBadge.hidden = !(zoomed && state.hdPreviewReady);
      }
      // On-demand 3200px HD decode when zooming >= 1.5x on high-res photos
      if (z >= 1.5 && state.hasPhoto && state.photoId && !state.hdPreviewReady && !state.hdPreviewPending &&
          Math.max(state.sourceWidth || 0, state.sourceHeight || 0) > 1650) {
        if (hdUpgradeTimer) clearTimeout(hdUpgradeTimer);
        const targetPid = state.photoId;
        hdUpgradeTimer = setTimeout(() => {
          hdUpgradeTimer = null;
          if (state.photoId !== targetPid || state.zoom < 1.5 || state.hdPreviewReady || state.hdPreviewPending) return;
          state.hdPreviewPending = true;
          postNative("upgradePreviewHD", { photoId: targetPid, maxEdge: 3200, requestId: ++state.hdPreviewRequestId });
        }, 180);
      } else if (z < 1.25 && hdUpgradeTimer) {
        clearTimeout(hdUpgradeTimer);
        hdUpgradeTimer = null;
      }
      scheduleMetalCanvasSync();
    }

    function setZoomAt(nextZoom, anchorU = 0.5, anchorV = 0.5) {
      if (!state.hasPhoto || lib.gridMode || state.catalogOpen || state.inspectorTab === "photo") return;
      const clampedZ = Math.max(1.0, Math.min(8.0, nextZoom));
      const oldZ = state.zoom;
      if (clampedZ <= 1.001) {
        state.zoom = 1.0;
        state.panX = 0.0;
        state.panY = 0.0;
      } else {
        const invDelta = (1.0 / clampedZ) - (1.0 / oldZ);
        const nx = state.panX + (anchorU - 0.5) * invDelta;
        const ny = state.panY + (anchorV - 0.5) * invDelta;
        const [cx, cy] = clampPan(clampedZ, nx, ny);
        state.zoom = clampedZ;
        state.panX = cx;
        state.panY = cy;
      }
      applyZoomVisual();
    }

    function resetZoom() {
      if (state.zoom === 1.0 && state.panX === 0 && state.panY === 0) {
        applyZoomVisual();
        return;
      }
      state.zoom = 1.0;
      state.panX = 0.0;
      state.panY = 0.0;
      applyZoomVisual();
    }

    function toggleFitOrActual(anchorU = 0.5, anchorV = 0.5) {
      if (state.zoom > 1.05) resetZoom();
      else setZoomAt(actualPixelZoom(), anchorU, anchorV);
    }

    btnZoomIn?.addEventListener("click", () => setZoomAt(state.zoom * 1.35));
    btnZoomOut?.addEventListener("click", () => setZoomAt(state.zoom / 1.35));
    btnZoomFit?.addEventListener("click", () => toggleFitOrActual(0.5, 0.5));

    // Trackpad pinch (ctrlKey + wheel) or Cmd+wheel zooms around cursor; 2-finger pan when zoomed
    const viewportEl = document.getElementById("viewport");
    viewportEl?.addEventListener("wheel", (e) => {
      if (!state.hasPhoto || lib.gridMode || state.catalogOpen || state.inspectorTab === "photo") return;
      if (e.ctrlKey || e.metaKey) {
        e.preventDefault();
        const rect = compareBox.getBoundingClientRect();
        const u = rect.width > 0 ? Math.max(0, Math.min(1, (e.clientX - rect.left) / rect.width)) : 0.5;
        const v = rect.height > 0 ? Math.max(0, Math.min(1, (e.clientY - rect.top) / rect.height)) : 0.5;
        const factor = Math.exp(-e.deltaY * (e.ctrlKey ? 0.012 : 0.0035));
        setZoomAt(state.zoom * factor, u, v);
      } else if (state.zoom > 1.001) {
        e.preventDefault();
        const rect = compareBox.getBoundingClientRect();
        const w = Math.max(rect.width, 1), h = Math.max(rect.height, 1);
        const [cx, cy] = clampPan(
          state.zoom,
          state.panX - e.deltaX / (w * state.zoom),
          state.panY - e.deltaY / (h * state.zoom)
        );
        state.panX = cx;
        state.panY = cy;
        applyZoomVisual();
      }
    }, { passive: false });

    // Double-click canvas to toggle Fit <-> 100%/200% at click point
    compareBox?.addEventListener("dblclick", (e) => {
      if (!state.hasPhoto || lib.gridMode || state.catalogOpen || state.inspectorTab === "photo") return;
      if (compareBox.classList.contains("sampling") || e.target.closest("#split-handle")) return;
      const maskCanvas = document.getElementById("mask-canvas");
      if (maskCanvas && !maskCanvas.hidden) return;
      const rect = compareBox.getBoundingClientRect();
      const u = rect.width > 0 ? Math.max(0, Math.min(1, (e.clientX - rect.left) / rect.width)) : 0.5;
      const v = rect.height > 0 ? Math.max(0, Math.min(1, (e.clientY - rect.top) / rect.height)) : 0.5;
      toggleFitOrActual(u, v);
    });

    // Drag to pan when zoomed in
    let panningCanvas = false, panStartX = 0, panStartY = 0, panInitX = 0, panInitY = 0;
    compareBox?.addEventListener("pointerdown", (e) => {
      if (e.button !== 0 || state.zoom <= 1.001) return;
      if (e.target.closest("#split-handle") || compareBox.classList.contains("sampling")) return;
      if (state.inspectorTab === "photo") return;
      const maskCanvas = document.getElementById("mask-canvas");
      if (maskCanvas && !maskCanvas.hidden) return;
      panningCanvas = true;
      panStartX = e.clientX;
      panStartY = e.clientY;
      panInitX = state.panX;
      panInitY = state.panY;
      compareBox.classList.add("is-panning");
      compareBox.setPointerCapture(e.pointerId);
    });
    compareBox?.addEventListener("pointermove", (e) => {
      if (!panningCanvas) return;
      const rect = compareBox.getBoundingClientRect();
      const w = Math.max(rect.width, 1), h = Math.max(rect.height, 1);
      const [cx, cy] = clampPan(
        state.zoom,
        panInitX + (e.clientX - panStartX) / (w * state.zoom),
        panInitY + (e.clientY - panStartY) / (h * state.zoom)
      );
      state.panX = cx;
      state.panY = cy;
      applyZoomVisual();
    });
    const endPan = () => {
      if (!panningCanvas) return;
      panningCanvas = false;
      compareBox?.classList.remove("is-panning");
    };
    compareBox?.addEventListener("pointerup", endPan);
    compareBox?.addEventListener("pointercancel", endPan);

    function syncSoftProofUI() {
      const wrap = document.getElementById("soft-proof-wrap");
      const sel = document.getElementById("soft-proof-select");
      const edrBtn = document.getElementById("btn-edr");
      const zp = document.getElementById("zoom-pill");
      if (zp) {
        zp.hidden = !(state.hasPhoto && !lib.gridMode && !lib.lightTableMode && !state.catalogOpen && !state.diptychOpen && !state.burstCompareOpen && state.inspectorTab !== "photo");
      }
      if (!wrap || !sel) return;
      const inDarkroomOrGrade = state.inspectorTab === "film" || state.inspectorTab === "color";
      const visible = state.hasPhoto && !lib.gridMode && !lib.lightTableMode && !state.catalogOpen && !state.diptychOpen && !state.burstCompareOpen && inDarkroomOrGrade && state.renderVersion >= 8;
      wrap.hidden = !visible;
      wrap.dataset.proofing = String(state.softProof !== "none");
      if (sel.value !== state.softProof) sel.value = state.softProof;
      if (edrBtn) {
        edrBtn.hidden = !(visible && state.metalCanvasEnabled);
        edrBtn.classList.toggle("is-active", !!state.edrDisplay);
      }
    }

    document.getElementById("btn-edr")?.addEventListener("click", () => {
      state.edrDisplay = !state.edrDisplay;
      syncSoftProofUI();
      postNative("setEdrDisplay", { enabled: state.edrDisplay });
      showToast(state.edrDisplay ? "已开启 Apple XDR 高动态高光预览" : "已切换回标准 SDR 纸白显示");
      glass.wake();
    });

    softProofSelect?.addEventListener("change", () => {
      state.softProof = softProofSelect.value || "none";
      syncSoftProofUI();
      postNative("setSoftProof", { mode: state.softProof });
      glass.wake();
    });

    let metalCanvasRaf = null;
    let lastMetalCanvasPayload = "";
    function sendMetalCanvasSync(forceHide = false) {
      if (!state.metalCanvasEnabled) return;
      const activeView = (getPhotoUI()?.view() || 0) || (getGradeUI()?.view() || 0);
      const ins = state.frameInset || { top: 0, right: 0, bottom: 0, left: 0 };
      const hasInset = (ins.top > 0.001 || ins.right > 0.001 || ins.bottom > 0.001 || ins.left > 0.001);
      const rect = compareBox ? compareBox.getBoundingClientRect() : { left: 0, top: 0, width: 0, height: 0 };
      const eligible = !forceHide &&
        !state.metalCanvasPaused &&
        state.hasPhoto &&
        !state.loadingPhotoId &&
        !lib.gridMode &&
        !lib.lightTableMode &&
        !state.catalogOpen &&
        !state.diptychOpen &&
        !state.burstCompareOpen &&
        !hasMount() &&
        !state.dateBack &&
        !hasInset &&
        state.inspectorTab !== "photo" &&
        activeView === 0 &&
        rect.width > 16 &&
        rect.height > 16;
      const payload = {
        active: eligible,
        x: Math.round(rect.left),
        y: Math.round(rect.top),
        width: Math.round(rect.width),
        height: Math.round(rect.height),
        split: Number(state.splitPos.toFixed(4)),
        comparing: !!state.splitCompare,
        holdOriginal: !!state.spaceHeld,
        zoom: Number(state.zoom.toFixed(4)),
        panX: Number(state.panX.toFixed(5)),
        panY: Number(state.panY.toFixed(5)),
      };
      const key = JSON.stringify(payload);
      if (key === lastMetalCanvasPayload) return;
      lastMetalCanvasPayload = key;
      postNative("syncMetalCanvas", payload);
    }

    function scheduleMetalCanvasSync() {
      if (!state.metalCanvasEnabled) return;
      if (metalCanvasRaf !== null) return;
      metalCanvasRaf = requestAnimationFrame(() => {
        metalCanvasRaf = null;
        sendMetalCanvasSync(false);
      });
    }

    if (typeof ResizeObserver === "function" && compareBox) {
      new ResizeObserver(() => scheduleMetalCanvasSync()).observe(compareBox);
    }

    function syncSplitLeftTag() {
      if (!splitLeftTag) return;
      if (state.spaceHeld || !state.variantCompareId) {
        splitLeftTag.textContent = "数码原图";
      } else {
        splitLeftTag.textContent = state.variantCompareLabel || "对照方案";
      }
    }

    function applySplitVisual() {
      getGradeUI()?.position();
      getPhotoUI()?.position();
      const ins = state.frameInset || { top: 0, right: 0, bottom: 0, left: 0 };
      const hasInset = (ins.top > 0.001 || ins.right > 0.001 || ins.bottom > 0.001 || ins.left > 0.001);
      if (hasInset) {
        origImg.style.top = `${(ins.top * 100).toFixed(3)}%`;
        origImg.style.left = `${(ins.left * 100).toFixed(3)}%`;
        origImg.style.width = `${((1 - ins.left - ins.right) * 100).toFixed(3)}%`;
        origImg.style.height = `${((1 - ins.top - ins.bottom) * 100).toFixed(3)}%`;
      } else {
        origImg.style.top = "0";
        origImg.style.left = "0";
        origImg.style.width = "100%";
        origImg.style.height = "100%";
      }
      if (state.spaceHeld || (state.splitCompare && !state.variantCompareId)) {
        const url = window.KomaBridge.url("__original", { v: getCompareKey() });
        if (origImg.src !== url) origImg.src = url;
      }
      if (state.spaceHeld) {
        syncSplitLeftTag();
        if (origClipWrap) origClipWrap.style.clipPath = "inset(0 0% 0 0)";
        splitHandle.classList.remove("active");
        compareBox.classList.add("comparing");
      } else if (state.splitCompare) {
        if (state.variantCompareId && state.variantCompareVersion) {
          origImg.src = window.KomaBridge.url("__variant_compare", { v: state.variantCompareVersion });
        }
        syncSplitLeftTag();
        const pctRight = (1 - state.splitPos) * 100;
        if (origClipWrap) origClipWrap.style.clipPath = `inset(0 ${pctRight.toFixed(2)}% 0 0)`;
        splitHandle.style.left = `${(state.splitPos * 100).toFixed(2)}%`;
        splitHandle.classList.add("active");
        compareBox.classList.add("comparing");
      } else {
        syncSplitLeftTag();
        if (origClipWrap) origClipWrap.style.clipPath = "inset(0 100% 0 0)";
        splitHandle.classList.remove("active");
        compareBox.classList.remove("comparing");
      }
      scheduleMetalCanvasSync();
    }

    function clearVariantCompareUI(notifyNative = true) {
      const wasComparing = !!state.variantCompareId;
      state.variantCompareId = "";
      state.variantCompareLabel = "";
      state.variantCompareVersion = 0;
      if (btnVariantAB) btnVariantAB.classList.remove("active");
      syncSplitLeftTag();
      if (wasComparing) {
        origImg.src = window.KomaBridge.url("__original", { v: getCompareKey() });
        if (notifyNative) postNative("clearVariantCompare", {});
      }
    }

    function startVariantCompare(target) {
      if (!target || !state.photoId) return;
      state.variantCompareId = target.id;
      state.variantCompareLabel = target.name || "对照方案";
      if (!state.splitCompare) {
        state.splitCompare = true;
        btnCompare?.classList.add("is-active");
      }
      if (btnVariantAB) btnVariantAB.classList.add("active");
      syncSplitLeftTag();
      renderVariantBar();
      postNative("compareVariant", {
        photoId: state.photoId,
        variantId: target.id,
        label: state.variantCompareLabel,
        edit: target.edit || {},
      });
    }

    function renderVariantBar() {
      if (!variantBar || !variantPills) return;
      variantBar.hidden = !state.hasPhoto || lib.gridMode;
      if (btnVariantExportAll) {
        btnVariantExportAll.hidden = state.variants.length < 2;
      }
      if (btnVariantAB) {
        btnVariantAB.hidden = state.variants.length < 2;
        btnVariantAB.classList.toggle("active", !!state.variantCompareId);
      }
      variantPills.innerHTML = "";
      if (!state.variants.length) return;
      state.variants.forEach((v) => {
        const chip = document.createElement("div");
        chip.className = "variant-chip"
          + (v.id === state.activeVariantId ? " active" : "")
          + (v.id === state.variantCompareId ? " comparing" : "");
        chip.title = "单击切换方案 · 双击重命名";
        const nameEl = document.createElement("span");
        nameEl.className = "variant-chip-name";
        nameEl.textContent = v.name || "方案";
        chip.appendChild(nameEl);

        if (state.variants.length > 1) {
          const del = document.createElement("button");
          del.type = "button";
          del.className = "variant-chip-del";
          del.textContent = "×";
          del.title = "删除此虚拟副本";
          del.addEventListener("click", (ev) => {
            ev.stopPropagation();
            if (!state.photoId) return;
            if (state.variantCompareId === v.id) clearVariantCompareUI(true);
            postNative("deleteVariant", { photoId: state.photoId, variantId: v.id });
          });
          chip.appendChild(del);
        }

        chip.addEventListener("click", () => {
          if (v.id === state.activeVariantId) return;
          flushSaveEdit();
          const prev = state.variants.find((x) => x.id === state.activeVariantId);
          if (prev) prev.edit = serializeEdit();
          if (state.variantCompareId === v.id) {
            const other = prev || state.variants.find((x) => x.id !== v.id);
            state.activeVariantId = v.id;
            applySavedEditToUI(v.edit || {});
            rememberEdit?.(true);
            requestDevelop(true);
            flushSaveEdit();
            if (other) startVariantCompare(other);
            else clearVariantCompareUI(true);
            return;
          }
          state.activeVariantId = v.id;
          applySavedEditToUI(v.edit || {});
          rememberEdit?.(true);
          requestDevelop(true);
          flushSaveEdit();
          renderVariantBar();
          showToast(`已切换至「${v.name}」`);
        });

        nameEl.addEventListener("dblclick", (ev) => {
          ev.stopPropagation();
          const input = document.createElement("input");
          input.type = "text";
          input.maxLength = 32;
          input.className = "variant-rename-input";
          input.value = v.name || "";
          chip.replaceWith(input);
          input.focus();
          input.select();
          const commit = () => {
            const nextName = input.value.trim();
            if (nextName && nextName !== v.name && state.photoId) {
              v.name = nextName;
              if (state.variantCompareId === v.id) {
                state.variantCompareLabel = nextName;
                syncSplitLeftTag();
              }
              postNative("renameVariant", { photoId: state.photoId, variantId: v.id, name: nextName });
            }
            renderVariantBar();
          };
          input.addEventListener("blur", commit);
          input.addEventListener("keydown", (ke) => {
            if (ke.key === "Enter") input.blur();
            if (ke.key === "Escape") { input.value = v.name || ""; input.blur(); }
          });
        });

        variantPills.appendChild(chip);
      });
    }

    btnVariantAdd?.addEventListener("click", () => {
      if (!state.hasPhoto || !state.photoId) return;
      flushSaveEdit();
      const curEdit = serializeEdit();
      const curActive = state.variants.find((x) => x.id === state.activeVariantId);
      if (curActive) curActive.edit = curEdit;
      const nextNum = state.variants.length === 0 ? 2 : state.variants.length + 1;
      const primaryFilm = state.filmDisabled ? "原片" : (state.catalogById[state.recipeId]?.name_zh || "方案 1");
      postNative("createVariant", {
        photoId: state.photoId,
        primaryName: `方案 1 · ${primaryFilm}`.slice(0, 24),
        name: `副本 ${nextNum}`,
        currentEdit: curEdit,
        edit: curEdit,
      });
    });

    btnVariantExportAll?.addEventListener("click", () => {
      if (!state.hasPhoto || !state.photoId || state.variants.length < 2) return;
      flushSaveEdit();
      postNative("exportAllVariants", { photoId: state.photoId });
    });

    btnVariantAB?.addEventListener("click", () => {
      if (state.variants.length < 2) return;
      if (state.variantCompareId) {
        clearVariantCompareUI(true);
        state.splitCompare = false;
        btnCompare?.classList.remove("is-active");
        applySplitVisual();
        renderVariantBar();
        return;
      }
      const idx = state.variants.findIndex((v) => v.id === state.activeVariantId);
      const other = state.variants[(idx + 1) % state.variants.length] || state.variants.find((v) => v.id !== state.activeVariantId);
      if (other) startVariantCompare(other);
    });

    btnCompare?.addEventListener("click", () => {
      // Photo tools suspend their handles during split view. Allow the same
      // toggle here so both users and editor commands can resume editing.
      state.splitCompare = !state.splitCompare;
      if (!state.splitCompare && state.variantCompareId) {
        clearVariantCompareUI(true);
        renderVariantBar();
      }
      btnCompare.classList.toggle("is-active", state.splitCompare);
      applySplitVisual();
      getGradeUI()?.sync();
      requestGrading(false);
    });

    let draggingSplit = false;
    splitHandle?.addEventListener("pointerdown", (e) => {
      draggingSplit = true;
      splitHandle.setPointerCapture(e.pointerId);
    });
    window.addEventListener("pointermove", (e) => {
      if (!draggingSplit) return;
      const rect = compareBox.getBoundingClientRect();
      state.splitPos = Math.max(0.02, Math.min(0.98, (e.clientX - rect.left) / Math.max(rect.width, 1)));
      applySplitVisual();
    });
    const endSplitDrag = () => { draggingSplit = false; };
    window.addEventListener("pointerup", endSplitDrag);
    window.addEventListener("pointercancel", endSplitDrag);
    window.addEventListener("blur", endSplitDrag);

    // -------------------------------------------------------------------------
    // Resizable Right Inspector Panel (Left Edge = Width, Bottom Edge = Height,
    // Bottom-Left Corner = Width + Height; Double-click any handle to reset)
    // -------------------------------------------------------------------------
    const INSPECTOR_STORAGE_KEY = "koma.inspectorSize";
    const inspectorEl = document.getElementById("inspector");
    const handleW = document.getElementById("inspector-resize-w");
    const handleH = document.getElementById("inspector-resize-h");
    const handleCorner = document.getElementById("inspector-resize-corner");
    let customPanelW = null;
    let customPanelH = null;
    let resizeRaf = null;

    function clampInspectorW(w) {
      const maxW = Math.min(560, Math.max(320, Math.floor(window.innerWidth * 0.48)));
      return Math.round(Math.max(260, Math.min(maxW, w)));
    }
    function clampInspectorH(h) {
      const maxH = Math.max(320, Math.floor(window.innerHeight - 80));
      return Math.round(Math.max(260, Math.min(maxH, h)));
    }

    function syncAfterInspectorResize() {
      if (resizeRaf !== null) return;
      resizeRaf = requestAnimationFrame(() => {
        resizeRaf = null;
        if (state.lastHist && drawHistogram) drawHistogram(state.lastHist);
        else if (drawCurveCanvas) drawCurveCanvas();
        if (updateAllLenses) updateAllLenses();
        scheduleMetalCanvasSync();
        glass.wake();
      });
    }

    function applyInspectorSize(w, h, persist = false) {
      if (!inspectorEl) return;
      if (typeof w === "number" && Number.isFinite(w)) {
        customPanelW = clampInspectorW(w);
        document.body.style.setProperty("--user-panel-width", `${customPanelW}px`);
        document.body.style.setProperty("--panel-width", `${customPanelW}px`);
      }
      if (typeof h === "number" && Number.isFinite(h)) {
        customPanelH = clampInspectorH(h);
        document.body.style.setProperty("--user-panel-height", `${customPanelH}px`);
        inspectorEl.classList.add("has-custom-height");
      }
      if (persist) {
        try {
          localStorage.setItem(INSPECTOR_STORAGE_KEY, JSON.stringify({
            width: customPanelW,
            height: customPanelH,
          }));
        } catch (_) {}
      }
      syncAfterInspectorResize();
    }

    function resetInspectorSize(silent = false) {
      customPanelW = null;
      customPanelH = null;
      document.body.style.removeProperty("--user-panel-width");
      document.body.style.removeProperty("--panel-width");
      document.body.style.removeProperty("--user-panel-height");
      inspectorEl?.classList.remove("has-custom-height");
      try { localStorage.removeItem(INSPECTOR_STORAGE_KEY); } catch (_) {}
      syncAfterInspectorResize();
      if (!silent) {
        const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
        showToast(isEn ? "Reset inspector panel size" : "已复位右侧面板默认尺寸");
      }
    }

    function wireInspectorResizeHandle(el, mode) {
      if (!el || !inspectorEl) return;
      let dragging = false;
      el.addEventListener("pointerdown", (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        dragging = true;
        el.classList.add("active");
        document.body.classList.add("resizing-inspector");
        el.setPointerCapture(e.pointerId);
      });
      el.addEventListener("pointermove", (e) => {
        if (!dragging) return;
        const rect = inspectorEl.getBoundingClientRect();
        const nextW = (mode === "w" || mode === "both") ? (rect.right - e.clientX) : null;
        const nextH = (mode === "h" || mode === "both") ? (e.clientY - rect.top) : null;
        applyInspectorSize(nextW, nextH, false);
      });
      const finish = () => {
        if (!dragging) return;
        dragging = false;
        el.classList.remove("active");
        document.body.classList.remove("resizing-inspector");
        applyInspectorSize(customPanelW, customPanelH, true);
      };
      el.addEventListener("pointerup", finish);
      el.addEventListener("pointercancel", finish);
      el.addEventListener("dblclick", (e) => {
        e.preventDefault();
        resetInspectorSize(false);
      });
    }

    wireInspectorResizeHandle(handleW, "w");
    wireInspectorResizeHandle(handleH, "h");
    wireInspectorResizeHandle(handleCorner, "both");

    // Restore persisted inspector dimensions on startup
    try {
      const saved = JSON.parse(localStorage.getItem(INSPECTOR_STORAGE_KEY) || "null");
      if (saved && (typeof saved.width === "number" || typeof saved.height === "number")) {
        applyInspectorSize(
          typeof saved.width === "number" ? saved.width : null,
          typeof saved.height === "number" ? saved.height : null,
          false
        );
      }
    } catch (_) {}

    window.addEventListener("resize", () => {
      if (customPanelW !== null || customPanelH !== null) {
        applyInspectorSize(customPanelW, customPanelH, false);
      }
    });

    return {
      clampPan,
      actualPixelZoom,
      applyZoomVisual,
      setZoomAt,
      resetZoom,
      toggleFitOrActual,
      syncSoftProofUI,
      sendMetalCanvasSync,
      scheduleMetalCanvasSync,
      applySplitVisual,
      syncSplitLeftTag,
      clearVariantCompareUI,
      startVariantCompare,
      renderVariantBar,
      setInspectorSize: (w, h) => applyInspectorSize(w, h, true),
      resetInspectorSize,
    };
  }
};
