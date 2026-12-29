// film_catalog.js — Film Dock & 35-Stock Physical Film Vault Modal Controller.
// Extracted from app.js to keep stock metadata, filtering, and dock lens positioning self-contained.
window.KomaFilmCatalog = {
  init(ctx) {
    const {
      state, lib, CURATED_FILM_IDS, FEATURED_FALLBACK, CURRENT_RENDER_VERSION,
      stockVariant, positionLens, updateAllLenses, syncOutputUI, updateMatTypography,
      syncMountUI, requestDevelop, wireTabs, showToast, glass,
      deferPhotoAction, getSetGridMode, getSyncSoftProofUI, getScheduleMetalCanvasSync,
    } = ctx;

    const dock = document.getElementById("film-dock");
    const cardTemplate = document.getElementById("film-card-template");
    const defaultFilm = FEATURED_FALLBACK.find(r => r.recipe_id === window.KomaFilmData.defaultRecipe);
    for (const film of FEATURED_FALLBACK) {
      const card = cardTemplate.content.firstElementChild.cloneNode(true);
      Object.assign(card.dataset, {
        recipe: film.recipe_id, code: film.film_code, mood: film.dock.mood,
        accent: film.dock.accent || film.accent,
      });
      card.classList.toggle("active", film.recipe_id === state.recipeId);
      card.querySelector(".film-swatch").style.background = film.dock.swatch;
      card.querySelector(".film-name").textContent = film.display_name_zh;
      card.querySelector(".film-mood").textContent = film.dock.mood;
      dock.insertBefore(card, cardTemplate);
    }
    const btnMoreFilms = document.getElementById("btn-more-films");
    const moreSwatch = document.getElementById("more-films-swatch");
    const moreName = document.getElementById("more-films-name");
    const moreMood = document.getElementById("more-films-mood");
    const catalogBackdrop = document.getElementById("catalog-backdrop");
    const catalogGrid = document.getElementById("catalog-grid");
    const catalogSearch = document.getElementById("catalog-search");
    const catalogSearchClear = document.getElementById("catalog-search-clear");
    const catalogCountPill = document.getElementById("catalog-count-pill");
    const btnCatalogCurated = document.getElementById("btn-catalog-curated");

    function updateMoreButtonVisual(entry, isDockFeatured) {
      if (!btnMoreFilms) return;
      const legacyDivider = document.getElementById("dock-legacy-divider");
      btnMoreFilms.hidden = false;
      if (legacyDivider) legacyDivider.hidden = false;
      if (!isDockFeatured && entry) {
        btnMoreFilms.classList.add("has-custom");
        if (entry.swatch_gradient) {
          moreSwatch.style.background = entry.swatch_gradient;
        } else {
          const sw = Array.isArray(entry.swatch) && entry.swatch.length >= 2
            ? entry.swatch
            : [entry.accent || "#e28670", "#22252f"];
          moreSwatch.style.background = `linear-gradient(135deg, ${sw[0]}, ${sw[1]})`;
        }
        moreName.textContent = entry.name_zh || entry.name_en || entry.code;
        moreMood.textContent = entry.mood || (entry.iso ? `ISO ${entry.iso}` : "胶片库");
      } else {
        btnMoreFilms.classList.remove("has-custom");
        moreSwatch.style.background = "";
        moreName.textContent = "全部胶片";
        moreMood.textContent = `${state.catalog.length || 35} 款胶卷`;
      }
    }

    // An explicit choice upgrades even a reselected film. Keep the scanner when
    // only the renderer changes, for both the darkroom and the live Agent.
    function applyFilmSelection(edit, recipeId, calibration) {
      if (edit.recipeId !== recipeId || edit.stockCalibration !== calibration) edit.scannerHead = "stock";
      if (state.isJpeg && edit.renderVersion === 3) edit.jpegDisabled = true;
      edit.recipeId = recipeId;
      edit.stockCalibration = calibration;
      edit.renderVersion = CURRENT_RENDER_VERSION;
    }

    function selectRecipeById(recipeId, triggerDevelop = true) {
      if (triggerDevelop && deferPhotoAction(() => {
        if (state.filmDisabled) return showToast("打开「胶片模拟」后可选择胶卷");
        selectRecipeById(recipeId);
      })) return;
      const entry = state.catalogById[recipeId];
      const dockBtn = dock.querySelector(`.film-card-btn[data-recipe="${recipeId}"]`);
      const isDockFeatured = !!dockBtn;
      const targetBtn = dockBtn || (entry ? btnMoreFilms : dock.querySelector(".film-card-btn"));
      if (!targetBtn) return;

      dock.querySelectorAll(".film-card-btn").forEach((b) => b.classList.remove("active"));
      targetBtn.classList.add("active");

      const targetId = entry?.id || targetBtn.dataset.recipe || window.KomaFilmData.defaultRecipe;
      // Reopening, undoing and pasting must replay the saved renderer.
      if (triggerDevelop) applyFilmSelection(state, targetId, stockVariant(targetId));
      else state.recipeId = targetId;
      if (entry) {
        state.filmCode = entry.code || entry.name_en || entry.id;
        state.filmMood = entry.mood || "";
        document.documentElement.style.setProperty("--accent-active", entry.accent || "#e28670");
      } else {
        state.filmCode = targetBtn.dataset.code || defaultFilm.film_code;
        state.filmMood = targetBtn.dataset.mood || defaultFilm.short_mood_zh;
        document.documentElement.style.setProperty("--accent-active", targetBtn.dataset.accent || defaultFilm.accent);
      }

      updateMoreButtonVisual(entry, isDockFeatured);
      positionLens(dock, targetBtn, ".dock-lens");
      syncOutputUI();
      updateMatTypography();

      if (state.catalogOpen && catalogGrid) {
        catalogGrid.querySelectorAll(".vault-card").forEach((c) => {
          c.classList.toggle("active", c.dataset.recipe === state.recipeId);
        });
      }
      if (triggerDevelop) {
        syncMountUI();
        requestDevelop(true);
      }
    }

    dock.querySelectorAll(".film-card-btn[data-recipe]").forEach((btn) => {
      btn.addEventListener("click", () => {
        if (!state.loadingPhotoId && state.filmDisabled) return showToast("打开「胶片模拟」后可选择胶卷");
        selectRecipeById(btn.dataset.recipe, true);
      });
    });

    function normalizeCatalogEntry(r) {
      const id = r.recipe_id || r.id || "";
      const accent = r.accent || "#e28670";
      const swBg = r.swatch_gradient || (
        Array.isArray(r.swatch) && r.swatch.length >= 2
          ? `linear-gradient(135deg, ${r.swatch[0]}, ${r.swatch[1]})`
          : `linear-gradient(135deg, ${accent}, #23262f)`
      );
      return {
        id,
        stockCalibration: r.default_calibration || "original",
        name_zh: r.display_name_zh || r.name_zh || r.display_name_en || r.name_en || id,
        name_en: r.display_name_en || r.name_en || id,
        code: r.film_code || r.code || r.display_name_en || id,
        brand: r.brand || "",
        iso: r.iso || 0,
        process: r.process || "C-41",
        category: r.category || "color_neg",
        mood: r.short_mood_zh || r.mood || "",
        tagline: r.mood_tagline_zh || r.tagline || "",
        tagline_en: r.mood_tagline_en || r.tagline_en || "",
        featured: !!r.featured,
        is_positive: !!r.is_positive,
        is_bw: !!r.is_bw,
        cinema_print: !!r.cinema_print,
        accent,
        swatch_gradient: swBg,
      };
    }

    function updateCatalogCounts() {
      const sourceList = state.catalogCuratedOnly
        ? state.catalog.filter((r) => CURATED_FILM_IDS.has(r.id))
        : state.catalog;
      const counts = { all: sourceList.length, color_neg: 0, cinema: 0, slide: 0, bw: 0 };
      sourceList.forEach((r) => {
        if (r.category && Object.prototype.hasOwnProperty.call(counts, r.category)) {
          counts[r.category]++;
        }
      });
      Object.entries(counts).forEach(([k, v]) => {
        const el = document.querySelector(`[data-cat-count="${k}"]`);
        if (el) el.textContent = String(v);
      });
      if (catalogCountPill) catalogCountPill.textContent = `${sourceList.length} 款`;
    }

    function hydrateCatalog(manifest) {
      const rawList = (manifest && Array.isArray(manifest.recipes) && manifest.recipes.length > 0)
        ? manifest.recipes
        : FEATURED_FALLBACK;
      const allNormalized = rawList.map(normalizeCatalogEntry).filter((r) => !!r.id);
      state.catalogById = {};
      allNormalized.forEach((r) => { state.catalogById[r.id] = r; });
      state.catalog = allNormalized;

      updateCatalogCounts();

      const cur = state.catalogById[state.recipeId];
      const isDockFeatured = !!dock.querySelector(`.film-card-btn[data-recipe="${state.recipeId}"]`);
      updateMoreButtonVisual(cur, isDockFeatured);
      syncOutputUI();
      if (state.catalogOpen) renderCatalogGrid();
    }

    function renderCatalogGrid() {
      if (!catalogGrid) return;
      const cat = state.catalogCategory;
      const q = state.catalogQuery.trim().toLowerCase();
      const filtered = state.catalog.filter((r) => {
        if (state.catalogCuratedOnly && !CURATED_FILM_IDS.has(r.id)) return false;
        if (cat !== "all" && r.category !== cat) return false;
        if (q) {
          const hay = `${r.name_zh || ""} ${r.name_en || ""} ${r.code || ""} ${r.brand || ""} ${r.mood || ""} ${r.tagline || ""} ${r.process || ""} iso${r.iso || ""}`.toLowerCase();
          if (!hay.includes(q)) return false;
        }
        return true;
      });

      catalogGrid.innerHTML = "";
      if (filtered.length === 0) {
        const empty = document.createElement("div");
        empty.className = "catalog-empty";
        const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
        empty.textContent = isEn
          ? "No matching film stock found. Try another brand, ISO, or clear the search."
          : "未找到匹配的胶片型号，请尝试其他品牌、ISO 或清空关键词";
        catalogGrid.appendChild(empty);
        return;
      }

      const frag = document.createDocumentFragment();
      const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
      filtered.forEach((r) => {
        const card = document.createElement("button");
        card.type = "button";
        card.className = "vault-card" + (r.id === state.recipeId ? " active" : "");
        card.dataset.recipe = r.id;
        const accent = r.accent || "#e28670";
        const swBg = r.swatch_gradient || `linear-gradient(135deg, ${accent}, #23262f)`;
        card.style.setProperty("--card-accent", accent);
        const esc = (s) => String(s || "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
        const isoLabel = r.iso ? `ISO ${esc(r.iso)}` : "";
        const procLabel = esc(r.process || "C-41");
        const displayName = esc(isEn ? (r.name_en || r.code || r.name_zh) : (r.name_zh || r.name_en));
        const subText = esc(r.code || r.name_en) + (!isEn && r.mood ? ` · ${esc(r.mood)}` : "");
        const taglineText = esc(isEn ? (r.tagline_en || r.tagline || "") : (r.tagline || ""));
        const brandText = r.brand ? esc(r.brand) : "";
        const flagshipTag = CURATED_FILM_IDS.has(r.id) ? `<span class="vault-flagship-badge">${isEn ? "Flagship" : "招牌"}</span>` : "";
        card.innerHTML = `
          <div class="vault-card-top">
            <span class="vault-swatch" style="background:${swBg}"></span>
            <div class="vault-titles">
              <div class="vault-name-row">
                <span class="vault-name">${displayName}</span>
                ${flagshipTag}
              </div>
              <span class="vault-sub">${subText}</span>
            </div>
          </div>
          <div class="vault-tagline">${taglineText}</div>
          <div class="vault-meta-row">
            <div class="vault-tags">
              ${isoLabel ? `<span class="vault-pill">${isoLabel}</span>` : ""}
              <span class="vault-pill">${procLabel}</span>
              ${brandText ? `<span class="vault-pill">${brandText}</span>` : ""}
            </div>
            <span class="vault-active-check">${isEn ? "Active ✓" : "当前使用 ✓"}</span>
          </div>
        `;
        card.addEventListener("click", () => {
          selectRecipeById(r.id, true);
          closeCatalog();
        });
        frag.appendChild(card);
      });
      catalogGrid.appendChild(frag);
    }

    function openCatalog() {
      if (state.catalogOpen) return;
      if (state.filmDisabled) return showToast("打开「胶片模拟」后可选择胶卷");
      const setGridMode = getSetGridMode();
      if (lib.gridMode && setGridMode) setGridMode(false);
      state.catalogOpen = true;
      document.body.classList.add("catalog-open");
      catalogBackdrop.classList.add("open");
      catalogBackdrop.setAttribute("aria-hidden", "false");
      getSyncSoftProofUI()?.();
      getScheduleMetalCanvasSync()?.();
      renderCatalogGrid();
      requestAnimationFrame(() => {
        const catTabs = document.getElementById("tabs-catalog-cat");
        if (catTabs) positionLens(catTabs, catTabs.querySelector(".glass-tab-item.active"), ".travel-lens");
        const activeCard = catalogGrid.querySelector(".vault-card.active");
        if (activeCard) activeCard.scrollIntoView({ block: "nearest", behavior: "smooth" });
      });
      glass.wake();
    }

    function closeCatalog() {
      if (!state.catalogOpen) return;
      state.catalogOpen = false;
      document.body.classList.remove("catalog-open");
      catalogBackdrop.classList.remove("open");
      catalogBackdrop.setAttribute("aria-hidden", "true");
      if (document.activeElement === catalogSearch) catalogSearch.blur();
      getSyncSoftProofUI()?.();
      getScheduleMetalCanvasSync()?.();
      requestAnimationFrame(updateAllLenses);
      glass.wake();
    }

    if (btnCatalogCurated) {
      btnCatalogCurated.addEventListener("click", () => {
        state.catalogCuratedOnly = !state.catalogCuratedOnly;
        btnCatalogCurated.classList.toggle("active", state.catalogCuratedOnly);
        btnCatalogCurated.setAttribute("aria-pressed", String(state.catalogCuratedOnly));
        updateCatalogCounts();
        renderCatalogGrid();
      });
    }

    btnMoreFilms?.addEventListener("click", () => {
      if (state.catalogOpen) closeCatalog();
      else openCatalog();
    });
    document.getElementById("btn-close-catalog")?.addEventListener("click", closeCatalog);
    catalogBackdrop?.addEventListener("click", (e) => {
      if (e.target === catalogBackdrop) closeCatalog();
    });

    wireTabs("tabs-catalog-cat", (val) => {
      state.catalogCategory = val;
      renderCatalogGrid();
    });

    catalogSearch?.addEventListener("input", () => {
      state.catalogQuery = catalogSearch.value;
      catalogSearchClear?.classList.toggle("visible", state.catalogQuery.length > 0);
      renderCatalogGrid();
    });
    catalogSearchClear?.addEventListener("click", () => {
      catalogSearch.value = "";
      state.catalogQuery = "";
      catalogSearchClear?.classList.remove("visible");
      renderCatalogGrid();
      catalogSearch.focus();
    });

    hydrateCatalog(null);

    return {
      updateMoreButtonVisual,
      applyFilmSelection,
      selectRecipeById,
      normalizeCatalogEntry,
      updateCatalogCounts,
      hydrateCatalog,
      renderCatalogGrid,
      openCatalog,
      closeCatalog,
    };
  }
};
