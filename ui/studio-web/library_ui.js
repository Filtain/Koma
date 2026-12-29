// library_ui.js — Library Sidebar, EXIF Facet Filters, Grid View, Filmstrip & Batch Actions.
// Extracted from app.js to modularize catalog navigation, filtering, and multi-photo operations.
window.KomaLibraryUI = {
  init(ctx) {
    const {
      state, lib, postNative, showToast, textHTML, thumbUrl, getPrefetchIds,
      defaultEditForCurrentRecipe, serializeEdit, portableMount, sourceLabel,
      finishCurrentEdit, flushSaveEdit, rememberEdit, requestDevelop,
      applySavedEditToUI, updateAllLenses, glass,
      getGradeUI, getSetLightTableMode, getViewport, beginSwitchPreview,
    } = ctx;

    const btnLibrary = document.getElementById("btn-library");
    const btnGrid = document.getElementById("btn-grid");
    const btnClearFilters = document.getElementById("btn-lib-clear-filters");

    let metalCanvasTransitionTimer = null;
    function pauseMetalCanvasForTransition(ms = 390) {
      if (!state.metalCanvasEnabled) return;
      state.metalCanvasPaused = true;
      getViewport()?.sendMetalCanvasSync(true);
      clearTimeout(metalCanvasTransitionTimer);
      metalCanvasTransitionTimer = setTimeout(() => {
        state.metalCanvasPaused = false;
        getViewport()?.scheduleMetalCanvasSync();
      }, ms);
    }

    function setLibraryOpen(open) {
      lib.sidebarOpen = !!open;
      document.body.classList.toggle("lib-open", lib.sidebarOpen);
      btnLibrary?.classList.toggle("is-active", lib.sidebarOpen);
      pauseMetalCanvasForTransition(390);
      glass.wake();
      setTimeout(updateAllLenses, 360);
    }

    function setGridMode(on) {
      if (on) {
        getGradeUI()?.leave(false);
        getViewport()?.resetZoom();
        if (lib.lightTableMode) getSetLightTableMode()?.(false);
      }
      lib.gridMode = !!on;
      document.body.classList.toggle("grid-mode", lib.gridMode);
      btnGrid?.classList.toggle("is-active", lib.gridMode);
      getViewport()?.syncSoftProofUI();
      getViewport()?.renderVariantBar();
      if (lib.gridMode) {
        if (!lib.sidebarOpen) setLibraryOpen(true);
        renderLibraryGrid();
        getViewport()?.scheduleMetalCanvasSync();
      } else {
        pauseMetalCanvasForTransition(390);
      }
      glass.wake();
      setTimeout(updateAllLenses, 360);
    }

    for (const [id, action] of [["catalog-migrate", "migrateCatalog"], ["catalog-switch", "switchCatalog"]]) {
      document.getElementById(id)?.addEventListener("click", () => {
        flushSaveEdit();
        postNative(action);
      });
    }
    btnLibrary?.addEventListener("click", () => setLibraryOpen(!lib.sidebarOpen));
    btnGrid?.addEventListener("click", () => setGridMode(!lib.gridMode));

    function hasActiveFilters() {
      const f = lib.filter;
      return !!(
        (f.search && f.search.length > 0) ||
        (f.format && f.format !== "all") ||
        (f.minRating && f.minRating > 0) ||
        (f.colorTag && f.colorTag > 0) ||
        (f.camera && f.camera.length > 0) ||
        (f.lens && f.lens.length > 0) ||
        (f.minIso && f.minIso > 0)
      );
    }

    function syncClearFiltersBtn() {
      if (!btnClearFilters) return;
      btnClearFilters.hidden = !hasActiveFilters();
    }

    function queryLibNow() {
      syncClearFiltersBtn();
      postNative("queryLibrary", { filter: lib.filter });
    }

    function clearAllFilters(triggerQuery = true) {
      lib.filter.search = "";
      lib.filter.format = "all";
      lib.filter.minRating = 0;
      lib.filter.colorTag = -1;
      lib.filter.camera = "";
      lib.filter.lens = "";
      lib.filter.minIso = 0;

      const searchEl = document.getElementById("lib-search");
      if (searchEl) searchEl.value = "";
      const camSel = document.getElementById("lib-filter-camera");
      if (camSel) camSel.value = "";
      const lensSel = document.getElementById("lib-filter-lens");
      if (lensSel) lensSel.value = "";
      const isoSel = document.getElementById("lib-filter-iso");
      if (isoSel) isoSel.value = "0";
      document.querySelectorAll("#lib-filter-format [data-format]").forEach((b) => {
        const on = b.dataset.format === "all";
        b.classList.toggle("active", on);
        b.setAttribute("aria-pressed", String(on));
      });
      document.querySelectorAll("#lib-filter-stars .mini-pill").forEach((b) => {
        b.classList.toggle("active", b.dataset.rating === "0");
      });
      document.querySelectorAll("#lib-filter-colors .color-dot-btn").forEach((b) => {
        b.classList.toggle("active", b.dataset.color === "-1");
      });
      syncClearFiltersBtn();
      if (triggerQuery) queryLibNow();
    }

    btnClearFilters?.addEventListener("click", () => clearAllFilters(true));

    function setScope(scope, extra = {}) {
      lib.filter.scope = scope;
      lib.filter.folderPath = extra.folderPath || "";
      lib.filter.albumId = extra.albumId || "";
      document.querySelectorAll(".lib-nav-item").forEach((b) => b.classList.remove("active"));
      const titleMap = { all: "全部照片", recent: "最近导入", favorites: "已收藏", edited: "已调色", missing: "离线原片" };
      const titleEl = document.getElementById("grid-scope-title");
      if (titleEl) titleEl.textContent = extra.title || titleMap[scope] || "图库目录";
      queryLibNow();
    }

    document.querySelectorAll(".lib-nav-item[data-scope]").forEach((btn) => {
      btn.addEventListener("click", () => {
        setScope(btn.dataset.scope);
        if (btn.dataset.scope === "missing") setGridMode(true);
        btn.classList.add("active");
      });
    });

    let searchTimer = null;
    document.getElementById("lib-search")?.addEventListener("input", (e) => {
      clearTimeout(searchTimer);
      searchTimer = setTimeout(() => {
        lib.filter.search = e.target.value.trim();
        queryLibNow();
      }, 180);
    });

    document.getElementById("lib-filter-camera")?.addEventListener("change", (e) => {
      lib.filter.camera = e.target.value || "";
      queryLibNow();
    });
    document.getElementById("lib-filter-lens")?.addEventListener("change", (e) => {
      lib.filter.lens = e.target.value || "";
      queryLibNow();
    });
    document.getElementById("lib-filter-iso")?.addEventListener("change", (e) => {
      lib.filter.minIso = parseInt(e.target.value, 10) || 0;
      queryLibNow();
    });

    function renderExifFacetSelects(facets) {
      const camSel = document.getElementById("lib-filter-camera");
      const lensSel = document.getElementById("lib-filter-lens");
      const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
      if (camSel && facets?.cameras) {
        const prev = lib.filter.camera || "";
        camSel.innerHTML = `<option value="">${isEn ? "All Cameras" : "全部机身"}</option>`;
        facets.cameras.forEach((c) => {
          camSel.add(new Option(`${c.name} (${c.count})`, c.name));
        });
        camSel.value = facets.cameras.some((c) => c.name === prev) ? prev : "";
        if (prev && camSel.value !== prev) lib.filter.camera = "";
      }
      if (lensSel && facets?.lenses) {
        const prev = lib.filter.lens || "";
        lensSel.innerHTML = `<option value="">${isEn ? "All Lenses" : "全部镜头"}</option>`;
        facets.lenses.forEach((l) => {
          lensSel.add(new Option(`${l.name} (${l.count})`, l.name));
        });
        lensSel.value = facets.lenses.some((l) => l.name === prev) ? prev : "";
        if (prev && lensSel.value !== prev) lib.filter.lens = "";
      }
      syncClearFiltersBtn();
    }

    document.getElementById("lib-filter-format")?.addEventListener("click", (e) => {
      const button = e.target.closest("[data-format]");
      if (!button) return;
      lib.filter.format = button.dataset.format;
      for (const b of e.currentTarget.querySelectorAll("[data-format]")) {
        b.classList.toggle("active", b === button);
        b.setAttribute("aria-pressed", String(b === button));
      }
      queryLibNow();
    });

    document.getElementById("lib-filter-stars")?.addEventListener("click", (e) => {
      const btn = e.target.closest("[data-rating]");
      if (!btn) return;
      document.querySelectorAll("#lib-filter-stars .mini-pill").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      lib.filter.minRating = parseInt(btn.dataset.rating, 10);
      queryLibNow();
    });

    document.getElementById("lib-filter-colors")?.addEventListener("click", (e) => {
      const btn = e.target.closest("[data-color]");
      if (!btn) return;
      document.querySelectorAll("#lib-filter-colors .color-dot-btn").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      lib.filter.colorTag = parseInt(btn.dataset.color, 10);
      queryLibNow();
    });

    document.getElementById("lib-sort-select")?.addEventListener("change", (e) => {
      lib.filter.sortBy = e.target.value;
      queryLibNow();
    });

    // Albums
    const albumCreator = document.getElementById("album-creator");
    const albumInput = document.getElementById("input-album-name");
    document.getElementById("btn-new-album")?.addEventListener("click", () => {
      const vis = albumCreator.style.display !== "none";
      albumCreator.style.display = vis ? "none" : "block";
      if (!vis) { albumInput.value = ""; albumInput.focus(); }
    });
    albumInput?.addEventListener("keydown", (e) => {
      if (e.key === "Enter" && albumInput.value.trim()) {
        postNative("createAlbum", { name: albumInput.value.trim() });
        albumCreator.style.display = "none";
        albumInput.value = "";
      } else if (e.key === "Escape") {
        albumCreator.style.display = "none";
      }
    });

    function renderSidebarLists() {
      document.getElementById("lib-total-badge").textContent = String(lib.counts.all || 0);
      document.getElementById("cnt-all").textContent = String(lib.counts.all || 0);
      document.getElementById("cnt-recent").textContent = String(lib.counts.recent || 0);
      document.getElementById("cnt-favorites").textContent = String(lib.counts.favorites || 0);
      document.getElementById("cnt-edited").textContent = String(lib.counts.edited || 0);

      document.querySelectorAll(".lib-nav-item[data-scope]").forEach((b) => {
        b.classList.toggle("active", b.dataset.scope === lib.filter.scope);
      });

      const albList = document.getElementById("lib-albums-list");
      albList.innerHTML = "";
      if (lib.albums.length === 0) {
        albList.innerHTML = `<div style="font-size:11px;color:var(--text-muted);padding:4px;">暂无相册，点右上角 + 创建</div>`;
      } else {
        lib.albums.forEach((a) => {
          const btn = document.createElement("button");
          btn.className = "lib-nav-item" + (lib.filter.scope === "album" && lib.filter.albumId === a.id ? " active" : "");
          btn.innerHTML = `<span>${textHTML(a.name)}</span><span style="display:flex;align-items:center;gap:4px;"><span class="lib-cnt">${a.count}</span><span class="lib-album-del" title="删除相册">×</span></span>`;
          btn.addEventListener("click", (ev) => {
            if (ev.target.classList.contains("lib-album-del")) {
              postNative("deleteAlbum", { albumId: a.id });
              return;
            }
            setScope("album", { albumId: a.id, title: `相册 · ${a.name}` });
          });
          albList.appendChild(btn);
        });
      }

      const fldList = document.getElementById("lib-folders-list");
      fldList.innerHTML = "";
      if (lib.folders.length === 0) {
        fldList.innerHTML = `<div style="font-size:11px;color:var(--text-muted);padding:4px;">拖入文件夹后自动按目录归类</div>`;
      } else {
        lib.folders.forEach((f) => {
          const btn = document.createElement("button");
          btn.className = "lib-nav-item" + (lib.filter.scope === "folder" && lib.filter.folderPath === f.path ? " active" : "");
          btn.title = f.path;
          btn.innerHTML = `<span>📁 ${textHTML(f.name)}</span><span class="lib-cnt">${f.count}</span>`;
          btn.addEventListener("click", () => {
            setScope("folder", { folderPath: f.path, title: `文件夹 · ${f.name}` });
          });
          fldList.appendChild(btn);
        });
      }
    }

    function updateFilmstripActive(photoId) {
      const wrap = document.getElementById("filmstrip-scroll");
      if (wrap) {
        wrap.querySelectorAll(".filmstrip-item").forEach((el) => {
          const isAct = el.dataset.photoId === photoId;
          el.classList.toggle("active", isAct);
          if (isAct) el.scrollIntoView({ behavior: "smooth", inline: "nearest", block: "nearest" });
        });
      }
      if (lib.gridMode) {
        document.querySelectorAll("#lib-grid-container .lib-grid-card").forEach((card) => {
          card.classList.toggle("active-photo", card.dataset.photoId === photoId);
        });
      }
    }

    function selectPhotoById(photoId) {
      if (!photoId) return;
      if (lib.photos.find((p) => p.id === photoId)?.exists === false) {
        flushSaveEdit();
        postNative("relinkPhoto", { photoId });
        return;
      }
      finishCurrentEdit();
      state.loadingPhotoId = photoId;
      state.lastSelectTs = performance.now();
      lib.selectedIds = new Set([photoId]);
      updateFilmstripActive(photoId);
      const selection = beginSwitchPreview(photoId);
      const lat = document.getElementById("latency-readout");
      if (lat) lat.textContent = "切换中…";
      postNative("selectPhoto", {
        photoId, ...(selection ? { selection } : {}),
        fallbackEdit: defaultEditForCurrentRecipe(),
        prefetchIds: getPrefetchIds(photoId),
      });
    }

    function renderFilmstrip() {
      const hasStrip = lib.photos.length > 1;
      document.body.classList.toggle("has-filmstrip", hasStrip);
      const wrap = document.getElementById("filmstrip-scroll");
      wrap.innerHTML = "";
      if (!hasStrip) return;

      const frag = document.createDocumentFragment();
      lib.photos.forEach((p) => {
        const item = document.createElement("button");
        item.className = "filmstrip-item" + (p.id === (state.loadingPhotoId || state.photoId) ? " active" : "");
        item.dataset.photoId = p.id;
        item.title = p.exists === false ? "重新定位 · " + p.filename : p.filename;
        item.classList.toggle("offline", p.exists === false);
        item.innerHTML = `<img loading="lazy" data-thumb-id="${textHTML(p.id)}" src="${thumbUrl(p.id)}" alt="" />` +
                         (p.edited ? `<span class="filmstrip-dot"></span>` : "");
        item.addEventListener("click", () => {
          if (p.exists !== false && p.id === state.photoId && !state.loadingPhotoId) return;
          selectPhotoById(p.id);
        });
        frag.appendChild(item);
      });
      wrap.appendChild(frag);
    }

    function syncGridSelectionUI() {
      const selN = lib.selectedIds.size;
      const infoEl = document.getElementById("grid-sel-info");
      if (infoEl) {
        infoEl.textContent = selN > 0 ? `${lib.photos.length} 张照片 · 已选 ${selN} 张` : `${lib.photos.length} 张照片`;
      }
      document.querySelectorAll("#lib-grid-container .lib-grid-card").forEach((card) => {
        card.classList.toggle("selected", lib.selectedIds.has(card.dataset.photoId));
      });
    }

    function renderLibraryGrid() {
      const container = document.getElementById("lib-grid-container");
      container.innerHTML = "";
      const selN = lib.selectedIds.size;
      document.getElementById("grid-sel-info").textContent =
        selN > 0 ? `${lib.photos.length} 张照片 · 已选 ${selN} 张` : `${lib.photos.length} 张照片`;

      if (lib.photos.length === 0) {
        if (lib.counts.all && hasActiveFilters()) {
          const empty = document.createElement("div");
          empty.className = "lib-card-empty";
          const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
          empty.innerHTML = `<div>${isEn ? "No photos match the current filters." : "没有符合当前条件的照片，请切换目录或调整筛选条件。"}</div>` +
            `<button type="button" class="mini-action-btn" style="margin-top:10px;">${isEn ? "Clear All Filters" : "清空全部筛选"}</button>`;
          empty.querySelector("button")?.addEventListener("click", () => clearAllFilters(true));
          container.appendChild(empty);
        } else {
          container.innerHTML = lib.counts.all
            ? '<div class="lib-card-empty">没有符合当前条件的照片，请切换目录或调整筛选条件。</div>'
            : '<div class="lib-card-empty">点击「批量导入」或将照片、文件夹拖入这里。</div>';
        }
        return;
      }

      const frag = document.createDocumentFragment();
      lib.photos.forEach((p, idx) => {
        const card = document.createElement("div");
        card.dataset.photoId = p.id;
        card.className = "lib-grid-card" +
          (lib.selectedIds.has(p.id) ? " selected" : "") +
          (p.id === state.photoId ? " active-photo" : "");
        const stars = p.rating > 0 ? "★".repeat(p.rating) : "";
        const fav = p.favorite ? "♥" : "";
        card.innerHTML = `
          <div class="lib-thumb-box">
            <img class="lib-thumb-img" loading="lazy" data-thumb-id="${textHTML(p.id)}" src="${thumbUrl(p.id)}" alt="" />
            <div class="lib-card-badges">
              ${p.isRaw ? `<span class="lib-pill-raw">RAW</span>` : `<span></span>`}
              ${p.edited ? `<span class="lib-edited-dot" title="已调色"></span>` : ""}
            </div>
          </div>
          <div class="lib-card-meta">
            <div class="lib-card-name" title="${textHTML(p.filename)}">${textHTML(p.filename)}</div>
            <div class="lib-card-sub">
              <span class="lib-card-stars">${stars} ${fav}</span>
              <span>${textHTML(p.ext.toUpperCase())}</span>
            </div>
          </div>
        `;
        if (p.exists === false) {
          const button = document.createElement("button");
          button.className = "relink-original";
          button.textContent = "重新定位原片";
          button.addEventListener("click", (e) => { e.stopPropagation(); selectPhotoById(p.id); });
          button.addEventListener("dblclick", (e) => e.stopPropagation());
          card.querySelector(".lib-thumb-box").appendChild(button);
        }
        card.addEventListener("click", (e) => {
          if (e.shiftKey && lib.lastClickedIdx >= 0) {
            const lo = Math.min(lib.lastClickedIdx, idx);
            const hi = Math.max(lib.lastClickedIdx, idx);
            for (let i = lo; i <= hi; ++i) lib.selectedIds.add(lib.photos[i].id);
          } else if (e.metaKey || e.ctrlKey) {
            if (lib.selectedIds.has(p.id)) lib.selectedIds.delete(p.id);
            else lib.selectedIds.add(p.id);
          } else {
            lib.selectedIds = new Set([p.id]);
          }
          lib.lastClickedIdx = idx;
          syncGridSelectionUI();
        });
        card.addEventListener("dblclick", () => {
          setGridMode(false);
          selectPhotoById(p.id);
        });
        frag.appendChild(card);
      });
      container.appendChild(frag);
    }

    function getTargetPhotoIds() {
      if (lib.selectedIds.size > 0) return Array.from(lib.selectedIds);
      if (lib.gridMode) return [];
      return state.photoId ? [state.photoId] : [];
    }

    // Batch Catalog Actions (Copy / Paste / Album / Remove / Batch Export)
    function portableRecipe() {
      const edit = { ...serializeEdit(), mount: portableMount(state.mount) };
      delete edit.corrections;
      delete edit.rawGray;
      edit.grading.masks = edit.grading.masks.filter((m) => m.kind < 5);
      return edit;
    }

    document.getElementById("btn-copy-edit")?.addEventListener("click", () => {
      if (!state.hasPhoto) return showToast("请先打开一张已调色照片");
      lib.clipboardEdit = portableRecipe();
      if (state.grading.masks.some((m) => m.kind >= 5)) {
        showToast("批量配方不含 AI 选区，跨照片重新识别请用调色预设");
      } else if (state.rawGray) showToast("已复制配方，灰卡取样保留在各自照片中");
      else showToast(`已复制配方：${sourceLabel()}`);
    });

    function doPasteEdit() {
      if (!lib.clipboardEdit) return showToast("剪贴板为空，请先点「复制配方」");
      const ids = getTargetPhotoIds();
      if (ids.length === 0) return showToast("请先在目录中选择目标照片");
      const applyHere = ids.includes(state.photoId) && !state.loadingPhotoId;
      if (applyHere) finishCurrentEdit();
      postNative("pasteEdit", { photoIds: ids, edit: lib.clipboardEdit });
      if (applyHere) {
        applySavedEditToUI({ ...lib.clipboardEdit, corrections: state.corrections, rawGray: state.rawGray });
        rememberEdit();
        requestDevelop(true, false);
      }
    }
    document.getElementById("btn-paste-edit")?.addEventListener("click", doPasteEdit);
    document.getElementById("btn-grid-paste")?.addEventListener("click", doPasteEdit);

    function doBatchExport() {
      const ids = lib.selectedIds.size > 0 ? Array.from(lib.selectedIds) : lib.photos.map((p) => p.id);
      if (ids.length === 0) return showToast("当前目录中没有可导出的照片");
      flushSaveEdit();
      postNative("batchExport", { photoIds: ids, fallbackParams: portableRecipe() });
    }
    document.getElementById("btn-batch-export")?.addEventListener("click", doBatchExport);
    document.getElementById("btn-grid-export")?.addEventListener("click", doBatchExport);

    document.getElementById("btn-grid-select-all")?.addEventListener("click", () => {
      if (lib.selectedIds.size === lib.photos.length) lib.selectedIds.clear();
      else lib.photos.forEach((p) => lib.selectedIds.add(p.id));
      syncGridSelectionUI();
    });

    document.getElementById("btn-grid-add-album")?.addEventListener("click", () => {
      const ids = getTargetPhotoIds();
      if (ids.length === 0) return showToast("请先选择照片");
      if (lib.albums.length === 0) {
        setLibraryOpen(true);
        albumCreator.style.display = "block";
        albumInput.focus();
        return showToast("请先在左侧创建一个相册");
      }
      const targetAlb = lib.albums.find((a) => a.id === lib.filter.albumId) || lib.albums[lib.albums.length - 1];
      postNative("addToAlbum", { albumId: targetAlb.id, photoIds: ids });
    });

    document.getElementById("btn-remove-lib")?.addEventListener("click", () => {
      const ids = getTargetPhotoIds();
      if (ids.length === 0) return showToast("请先选择要移出目录的照片");
      postNative("removeFromLibrary", { photoIds: ids });
      lib.selectedIds.clear();
    });

    document.getElementById("btn-cancel-batch")?.addEventListener("click", () => {
      postNative("cancelBatchExport");
    });

    return {
      pauseMetalCanvasForTransition,
      setLibraryOpen,
      setGridMode,
      queryLibNow,
      setScope,
      renderExifFacetSelects,
      clearAllFilters,
      syncClearFiltersBtn,
      renderSidebarLists,
      updateFilmstripActive,
      selectPhotoById,
      renderFilmstrip,
      renderLibraryGrid,
      getTargetPhotoIds,
      portableRecipe,
      doPasteEdit,
      doBatchExport,
    };
  }
};
