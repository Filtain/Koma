// studio_tools.js — RAW Linear Entry UI, Physical mm-Scale Light Table,
// Half-Frame Diptych Studio & Read-Only External Catalog Mounting.
window.KomaStudioTools = {
  init(ctx) {
    const {
      state, lib, glass,
      postNative, showToast, textHTML, thumbUrl, positionLens,
      requestDevelop, flushSaveEdit, gradeUI, resetZoom, setGridMode,
      syncSoftProofUI, renderVariantBar, scheduleMetalCanvasSync, selectPhotoById,
    } = ctx;

    const rawPanel = document.getElementById("raw-entry-panel");
    const slRawTemp = document.getElementById("sl-raw-temp");
    const slRawTint = document.getElementById("sl-raw-tint");
    const valRawTemp = document.getElementById("val-raw-temp");
    const valRawTint = document.getElementById("val-raw-tint");
    const valRawHl = document.getElementById("val-raw-hl");
    const tabsRawHl = document.getElementById("tabs-raw-hl");
    const RAW_HL_NAMES = ["物理保护", "柔和过渡", "深度重建", "保留原光"];

    function syncRawEntryUI() {
      if (!rawPanel) return;
      rawPanel.hidden = !(state.hasPhoto && state.isRaw && state.renderVersion >= 8);
      if (slRawTemp) slRawTemp.value = String(state.rawTemp >= 2000 ? state.rawTemp : 5500);
      if (valRawTemp) valRawTemp.textContent = state.rawTemp >= 2000 ? `${Math.round(state.rawTemp)} K` : "原机 WB";
      if (slRawTint) slRawTint.value = String(state.rawTint || 0);
      if (valRawTint) valRawTint.textContent = state.rawTint > 0 ? `+${Math.round(state.rawTint)}` : String(Math.round(state.rawTint || 0));
      if (valRawHl) valRawHl.textContent = RAW_HL_NAMES[state.rawHighlightMode] || "物理保护";
      if (tabsRawHl) {
        tabsRawHl.querySelectorAll(".glass-tab-item").forEach((b) =>
          b.classList.toggle("active", b.dataset.val === String(state.rawHighlightMode))
        );
        requestAnimationFrame(() => positionLens(tabsRawHl, tabsRawHl.querySelector(".glass-tab-item.active"), ".travel-lens"));
      }
    }

    slRawTemp?.addEventListener("input", () => {
      state.rawTemp = Math.round(Number(slRawTemp.value));
      if (valRawTemp) valRawTemp.textContent = `${state.rawTemp} K`;
      requestDevelop(false);
    });
    slRawTemp?.addEventListener("dblclick", () => {
      state.rawTemp = 0;
      syncRawEntryUI();
      requestDevelop(true);
    });
    slRawTint?.addEventListener("input", () => {
      state.rawTint = Math.round(Number(slRawTint.value));
      if (valRawTint) valRawTint.textContent = state.rawTint > 0 ? `+${state.rawTint}` : String(state.rawTint);
      requestDevelop(false);
    });
    slRawTint?.addEventListener("dblclick", () => {
      state.rawTint = 0;
      syncRawEntryUI();
      requestDevelop(true);
    });
    tabsRawHl?.addEventListener("click", (e) => {
      const btn = e.target.closest(".glass-tab-item");
      if (!btn) return;
      state.rawHighlightMode = parseInt(btn.dataset.val, 10) || 0;
      syncRawEntryUI();
      requestDevelop(true);
    });
    document.getElementById("btn-raw-reset")?.addEventListener("click", () => {
      state.rawTemp = 0;
      state.rawTint = 0;
      state.rawHighlightMode = 0;
      syncRawEntryUI();
      requestDevelop(true);
      showToast("已恢复相机原机白平衡与物理高光保护");
    });

    // Read-only Lightroom / Capture One Catalog Mounting
    document.getElementById("catalog-mount-ext")?.addEventListener("click", () => {
      postNative("mountExternalCatalog", {});
    });

    // Physical-Scale Light Table View (18mm / 135 / 120 / 4x5 true millimeter sizes)
    const btnLightTable = document.getElementById("btn-lighttable");
    const ltView = document.getElementById("light-table-view");
    const ltCanvas = document.getElementById("light-table-canvas");
    const ltScaleInput = document.getElementById("lt-scale");

    function physicalGateMm(formatMm, w, h) {
      const aspect = Math.max(0.35, Math.min(3.0, (w || 3) / Math.max(1, h || 2)));
      if (formatMm <= 20) return aspect <= 1 ? [18, 18 / aspect] : [18 * aspect, 18];
      if (formatMm <= 42) return aspect >= 1 ? [36, 36 / aspect] : [36 * aspect, 36];
      if (formatMm <= 75) return aspect >= 1 ? [Math.max(42, Math.min(84, 56 * aspect)), 56] : [56, Math.max(42, Math.min(84, 56 / aspect))];
      return aspect >= 1 ? [Math.max(90, Math.min(140, 100 * aspect)), 100] : [100, Math.max(90, Math.min(140, 100 / aspect))];
    }

    function photoFormatMm(p) {
      if (p.id === state.photoId) return state.formatMm || 36;
      return (typeof p.formatMm === "number" && p.formatMm >= 15) ? p.formatMm : 36;
    }

    function renderLightTable(resetPositions = false) {
      if (!ltCanvas) return;
      if (resetPositions) lib.ltPositions = {};
      const pxPerMm = 3.8 * (lib.ltScale || 1.0);
      const surfaceW = Math.max(640, (ltCanvas.parentElement?.clientWidth || 960) - 48);
      const gap = 22 * (lib.ltScale || 1.0);
      const rebate = Math.round(2.6 * pxPerMm);
      ltCanvas.innerHTML = "";
      const online = lib.photos.filter((p) => p.exists !== false);
      const meta = document.getElementById("lt-meta-info");
      if (meta) {
        meta.textContent = `${online.length} 张底片 · 1mm = ${pxPerMm.toFixed(1)}px · 拖拽自由排片 · 双击进入暗房`;
      }
      let curX = 24, curY = 26, rowH = 0, maxBottom = 420;
      online.forEach((p, idx) => {
        const fmt = photoFormatMm(p);
        const [wMm, hMm] = physicalGateMm(fmt, p.width, p.height);
        const imgW = Math.round(wMm * pxPerMm);
        const imgH = Math.round(hMm * pxPerMm);
        const boxW = imgW + rebate * 2;
        const boxH = imgH + rebate * 2 + 22;
        if (!lib.ltPositions[p.id]) {
          if (curX > 24 && curX + boxW > surfaceW) {
            curX = 24;
            curY += rowH + gap;
            rowH = 0;
          }
          lib.ltPositions[p.id] = { x: Math.round(curX), y: Math.round(curY) };
          curX += boxW + gap;
          rowH = Math.max(rowH, boxH);
        }
        const pos = lib.ltPositions[p.id];
        maxBottom = Math.max(maxBottom, pos.y + boxH + 60);

        const tile = document.createElement("div");
        tile.className = "lt-tile" + (lib.selectedIds.has(p.id) ? " selected" : "") + (p.id === state.photoId ? " current" : "");
        tile.dataset.id = p.id;
        tile.style.left = `${pos.x}px`;
        tile.style.top = `${pos.y}px`;
        tile.style.width = `${boxW}px`;
        const fmtTag = fmt <= 20 ? "HALF" : fmt <= 42 ? "135" : fmt <= 75 ? "120" : "4×5";
        tile.innerHTML = `
          <div class="lt-rebate" style="padding:${rebate}px">
            <img src="${thumbUrl(p.id)}" data-thumb-id="${textHTML(p.id)}" style="width:${imgW}px;height:${imgH}px" draggable="false" alt="${textHTML(p.filename)}" />
          </div>
          <div class="lt-caption"><span>${String(idx + 1).padStart(2, "0")} · ${fmtTag}</span><span>${Math.round(wMm)}×${Math.round(hMm)}mm</span></div>`;

        let drag = null;
        tile.addEventListener("pointerdown", (ev) => {
          if (ev.button !== 0) return;
          ev.stopPropagation();
          if (ev.metaKey || ev.shiftKey) {
            if (lib.selectedIds.has(p.id)) lib.selectedIds.delete(p.id);
            else lib.selectedIds.add(p.id);
            tile.classList.toggle("selected", lib.selectedIds.has(p.id));
          } else if (!lib.selectedIds.has(p.id)) {
            lib.selectedIds.clear();
            lib.selectedIds.add(p.id);
            ltCanvas.querySelectorAll(".lt-tile.selected").forEach((el) => el.classList.remove("selected"));
            tile.classList.add("selected");
          }
          drag = { sx: ev.clientX, sy: ev.clientY, ox: pos.x, oy: pos.y, moved: false };
          tile.classList.add("dragging");
          tile.setPointerCapture(ev.pointerId);
        });
        tile.addEventListener("pointermove", (ev) => {
          if (!drag) return;
          const dx = ev.clientX - drag.sx, dy = ev.clientY - drag.sy;
          if (Math.hypot(dx, dy) > 3) drag.moved = true;
          if (!drag.moved) return;
          pos.x = Math.max(8, Math.round(drag.ox + dx));
          pos.y = Math.max(8, Math.round(drag.oy + dy));
          tile.style.left = `${pos.x}px`;
          tile.style.top = `${pos.y}px`;
        });
        const endDrag = () => {
          if (!drag) return;
          tile.classList.remove("dragging");
          drag = null;
        };
        tile.addEventListener("pointerup", endDrag);
        tile.addEventListener("pointercancel", endDrag);
        tile.addEventListener("dblclick", () => {
          setLightTableMode(false);
          selectPhotoById(p.id);
        });
        ltCanvas.appendChild(tile);
      });
      ltCanvas.style.minHeight = `${maxBottom}px`;
    }

    function setLightTableMode(on) {
      if (on) {
        gradeUI.leave(false);
        resetZoom();
        if (lib.gridMode) setGridMode(false);
      }
      lib.lightTableMode = !!on;
      document.body.classList.toggle("light-table-mode", lib.lightTableMode);
      btnLightTable?.classList.toggle("is-active", lib.lightTableMode);
      syncSoftProofUI();
      renderVariantBar();
      scheduleMetalCanvasSync();
      if (lib.lightTableMode) renderLightTable(false);
      glass.wake();
    }

    btnLightTable?.addEventListener("click", () => setLightTableMode(!lib.lightTableMode));
    document.getElementById("lt-theme-pills")?.addEventListener("click", (e) => {
      const btn = e.target.closest("[data-lttheme]");
      if (!btn) return;
      lib.ltTheme = parseInt(btn.dataset.lttheme, 10) || 0;
      if (ltView) ltView.dataset.theme = String(lib.ltTheme);
      document.querySelectorAll("#lt-theme-pills .mini-pill").forEach((b) =>
        b.classList.toggle("active", b === btn)
      );
    });
    ltScaleInput?.addEventListener("input", () => {
      const prevScale = lib.ltScale || 1.0;
      const nextScale = Number(ltScaleInput.value) || 1.0;
      const ratio = nextScale / Math.max(0.1, prevScale);
      lib.ltScale = nextScale;
      // Proportionally rescale user-dragged tile positions instead of wiping manual layout
      if (lib.ltPositions && Object.keys(lib.ltPositions).length) {
        for (const id of Object.keys(lib.ltPositions)) {
          const p = lib.ltPositions[id];
          if (p) {
            p.x = Math.max(8, Math.round(p.x * ratio));
            p.y = Math.max(8, Math.round(p.y * ratio));
          }
        }
      }
      renderLightTable(false);
    });
    document.getElementById("btn-lt-auto")?.addEventListener("click", () => renderLightTable(true));
    document.getElementById("btn-lt-export")?.addEventListener("click", () => {
      flushSaveEdit?.();
      const online = lib.photos.filter((p) => p.exists !== false);
      const chosen = lib.selectedIds.size >= 2
        ? online.filter((p) => lib.selectedIds.has(p.id))
        : online;
      if (!chosen.length) return showToast("灯箱中还没有可导出的在线照片");
      postNative("exportContactSheet", {
        photoIds: chosen.map((p) => p.id),
        title: `KOMA LIGHT TABLE · ${document.getElementById("grid-scope-title")?.textContent || "CONTACT SHEET"}`,
        theme: lib.ltTheme,
      });
    });

    // Half-Frame Diptych Studio Modal
    const diptychBackdrop = document.getElementById("diptych-backdrop");
    const dipLeftSel = document.getElementById("diptych-left-select");
    const dipRightSel = document.getElementById("diptych-right-select");
    const dipStyleSel = document.getElementById("diptych-style");
    const dipCropSel = document.getElementById("diptych-crop34");
    const dipSeptum = document.getElementById("diptych-septum");

    function requestDiptychPreview() {
      if (!dipLeftSel?.value || !dipRightSel?.value) return;
      const loading = document.getElementById("diptych-loading");
      if (loading) { loading.hidden = false; loading.textContent = "正在用各自配方冲印半格双联预览…"; }
      postNative("previewDiptych", {
        leftPhotoId: dipLeftSel.value,
        rightPhotoId: dipRightSel.value,
        style: parseInt(dipStyleSel?.value || "0", 10),
        crop34: (dipCropSel?.value || "1") === "1",
        septum: Number(dipSeptum?.value || 0.022),
      });
    }

    function openDiptychModal(explicitIds = null) {
      flushSaveEdit?.();
      const online = lib.photos.filter((p) => p.exists !== false);
      if (online.length < 2) return showToast("制作半格双联至少需要图库中有 2 张在线照片");
      if (dipLeftSel && dipRightSel) {
        dipLeftSel.innerHTML = "";
        dipRightSel.innerHTML = "";
        online.forEach((p, idx) => {
          const label = `${String(idx + 1).padStart(2, "0")} · ${p.filename}`;
          dipLeftSel.add(new Option(label, p.id));
          dipRightSel.add(new Option(label, p.id));
        });
        const sel = Array.isArray(explicitIds) && explicitIds.length >= 2
          ? explicitIds
          : [...lib.selectedIds].filter((id) => online.some((p) => p.id === id));
        if (sel.length >= 2) {
          dipLeftSel.value = sel[0];
          dipRightSel.value = sel[1];
        } else {
          const curIdx = Math.max(0, online.findIndex((p) => p.id === state.photoId));
          dipLeftSel.value = online[curIdx].id;
          dipRightSel.value = online[(curIdx + 1) % online.length].id;
        }
      }
      state.diptychOpen = true;
      diptychBackdrop?.classList.add("open");
      diptychBackdrop?.setAttribute("aria-hidden", "false");
      syncSoftProofUI();
      scheduleMetalCanvasSync();
      requestDiptychPreview();
    }

    function closeDiptychModal() {
      state.diptychOpen = false;
      diptychBackdrop?.classList.remove("open");
      diptychBackdrop?.setAttribute("aria-hidden", "true");
      syncSoftProofUI();
      scheduleMetalCanvasSync();
    }

    document.getElementById("btn-open-diptych")?.addEventListener("click", () => openDiptychModal());
    document.getElementById("btn-grid-diptych")?.addEventListener("click", () => openDiptychModal());
    document.getElementById("btn-lt-diptych")?.addEventListener("click", () => openDiptychModal());
    document.getElementById("btn-close-diptych")?.addEventListener("click", closeDiptychModal);
    diptychBackdrop?.addEventListener("click", (e) => { if (e.target === diptychBackdrop) closeDiptychModal(); });
    document.getElementById("btn-diptych-swap")?.addEventListener("click", () => {
      if (!dipLeftSel || !dipRightSel) return;
      const tmp = dipLeftSel.value;
      dipLeftSel.value = dipRightSel.value;
      dipRightSel.value = tmp;
      requestDiptychPreview();
    });
    for (const el of [dipLeftSel, dipRightSel, dipStyleSel, dipCropSel]) {
      el?.addEventListener("change", requestDiptychPreview);
    }
    dipSeptum?.addEventListener("change", requestDiptychPreview);
    document.getElementById("btn-diptych-export")?.addEventListener("click", () => {
      if (!dipLeftSel?.value || !dipRightSel?.value) return;
      postNative("exportDiptych", {
        leftPhotoId: dipLeftSel.value,
        rightPhotoId: dipRightSel.value,
        style: parseInt(dipStyleSel?.value || "0", 10),
        crop34: (dipCropSel?.value || "1") === "1",
        septum: Number(dipSeptum?.value || 0.022),
      });
    });

    return { syncRawEntryUI, renderLightTable, setLightTableMode, openDiptychModal, closeDiptychModal };
  }
};
