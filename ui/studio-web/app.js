/**
 * ChromaFilm Liquid Glass Darkroom, Library & Color Grading Controller
 * Shared by the WKWebView and WebView2 desktop hosts.
 */

(() => {
  // A compact subject or sky mask may contain only its raster and adjustments.
  // Keep explicit zeros, disabled layers and user names when filling UI defaults.
  function restoreMasks(value) {
    if (!Array.isArray(value)) return [];
    const en = window.KomaI18n?.lang === "en";
    return value.map((mask, index) => {
      if (!mask?.raster || (mask.kind !== 5 && mask.kind !== 6)) return mask;
      const title = mask.kind === 5 ? (en ? "Subject" : "主体") : (en ? "Sky" : "天空");
      return {
        name: title + " " + (index + 1), strokes: [], enabled: true, inverse: false,
        opacity: 1, feather: .5, ev: 0, contrast: 0, highlights: 0, shadows: 0,
        temp: 0, tint: 0, saturation: 0, ...mask
      };
    });
  }

  function defaultGrading() {
    return {
      enabled: true,
      temp: 0,
      tint: 0,
      exposureEv: 0,
      contrast: 0,
      highlights: 0,
      shadows: 0,
      whites: 0,
      blacks: 0,
      vibrance: 0,
      saturation: 0,
      muted: [], masks: [],
      texture: 0, clarity: 0, dehaze: 0, sharpen: 0, lumaNR: 0, chromaNR: 0,
      wheelGlobal: [0, 0, 0], blending: 0, balance: 0,
      curveLight: [[0, 0], [1, 1]],
      pointHue: -1, pointSat: 0, pointLum: 0, pointRange: 35, pointSatRange: .5, pointLumRange: .4,
      pointShift: 0, pointSaturation: 0, pointLight: 0,
      vignetteMid: 0, vignetteRound: 0, vignetteProtect: 0,
      mistAmount: 0, mistRadius: 0.45, mistThreshold: 0.52, mistWarmth: 0,
      flashAmount: 0, flashFalloff: 0.5,
      wheelShadows: [0, 0, 0],
      wheelMidtones: [0, 0, 0],
      wheelHighlights: [0, 0, 0],
      hslHue: [0, 0, 0, 0, 0, 0, 0, 0],
      hslSat: [0, 0, 0, 0, 0, 0, 0, 0],
      hslLum: [0, 0, 0, 0, 0, 0, 0, 0],
      curveLuma: [[0, 0], [1, 1]],
      curveR: [[0, 0], [1, 1]],
      curveG: [[0, 0], [1, 1]],
      curveB: [[0, 0], [1, 1]],
      vignetteAmount: 0,
      vignetteFeather: 0.55,
    };
  }

// BEGIN GENERATED RENDER VERSION
// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
  const CURRENT_RENDER_VERSION = 9;
// END GENERATED RENDER VERSION
  const filmData = window.KomaFilmData;
  const FEATURED_FALLBACK = filmData.curated;
  const defaultFilm = FEATURED_FALLBACK.find(r => r.recipe_id === filmData.defaultRecipe);
  const CURATED_FILM_IDS = new Set(FEATURED_FALLBACK.map(r => r.recipe_id));
  const stockVariant = id => state.catalogById[id]?.stockCalibration || "original";
  const savedVariants = new Map(Object.entries(filmData.variants).map(([id, v]) => [id, Object.keys(v)]));
  const state = {
    hasPhoto: false,
    loadingPhotoId: "",
    photoId: "",
    fileName: "",
    isJpeg: false,
    isRaw: false,
    rawGray: null,
    rawTemp: 0,
    rawTint: 0,
    rawHighlightMode: 0,
    diptychOpen: false,
    recipeId: defaultFilm.recipe_id,
    stockCalibration: defaultFilm.default_calibration || "original",
    scannerHead: "stock",
    filmCode: defaultFilm.film_code,
    filmMood: defaultFilm.short_mood_zh,
    renderVersion: CURRENT_RENDER_VERSION,
    jpegDisabled: false,
    filmDisabled: false,
    catalogOpen: false,
    catalogCategory: "all",
    catalogQuery: "",
    catalogCuratedOnly: false,
    catalog: [],
    catalogById: {},
    lastSelectTs: 0,
    outputMode: 0,
    userExposureEv: 0.0,
    userWarmth: 0.0,
    printExposureEv: 0.0,
    formatMm: 36.0,
    pushStops: 0.0,
    enableGrain: true,
    grainAmount: 1.0,
    halationAmount: 1.0,
    edrDisplay: false,
    mount: {style:"none"},
    metadata: {},
    dateBack: false,
    dateStyle: 0,
    dateText: "",
    extractedDate: "",
    frameInset: { top: 0, right: 0, bottom: 0, left: 0 },
    legacyMat: false,
    splitCompare: false,
    splitPos: 0.5,
    spaceHeld: false,
    zoom: 1.0,
    panX: 0.0,
    panY: 0.0,
    hdPreviewReady: false,
    hdPreviewPending: false,
    hdPreviewRequestId: 0,
    variants: [],
    activeVariantId: "",
    variantCompareId: "",
    variantCompareLabel: "",
    variantCompareVersion: 0,
    autoEv: 0.0,
    rating: 0,
    favorite: false,
    grading: defaultGrading(),
    inspectorTab: "film",
    photoWidth:1,photoHeight:1,sourceWidth:1,sourceHeight:1,
    corrections:window.KomaGeometry.defaults(),
    activeCurveCh: "curveLuma",
    activeHslIdx: 0,
    activeWheelZone: "wheelShadows",
    lastHist: null,
    softProof: "none",
    metalCanvasEnabled: false,
    metalCanvasPaused: false,
  };

  const lib = {
    sidebarOpen: false,
    gridMode: false,
    lightTableMode: false,
    ltTheme: 0,
    ltScale: 1.0,
    ltPositions: {},
    filter: {
      scope: "all",
      folderPath: "",
      albumId: "",
      minRating: 0,
      format: "all",
      colorTag: -1,
      search: "",
      sortBy: "imported",
    },
    counts: { all: 0, recent: 0, favorites: 0, edited: 0 },
    folders: [],
    albums: [],
    photos: [],
    selectedIds: new Set(),
    lastClickedIdx: -1,
    clipboardEdit: null,
    thumbVersions: {},
  };

  function textHTML(value) {
    const span=document.createElement("span");
    span.textContent=String(value ?? "");
    return span.innerHTML.replaceAll('"',"&quot;");
  }

  function thumbUrl(photoId) {
    const v = lib.thumbVersions[photoId] || 1;
    return window.KomaBridge.url("__thumb", { id: photoId, v });
  }

  function getPrefetchIds(photoId) {
    if (!lib.photos || lib.photos.length < 2) return [];
    const idx = lib.photos.findIndex((p) => p.id === photoId);
    if (idx < 0) return [];
    const out = [];
    const next = lib.photos[(idx + 1) % lib.photos.length];
    const prev = lib.photos[(idx - 1 + lib.photos.length) % lib.photos.length];
    if (next && next.exists !== false && next.id !== photoId) out.push(next.id);
    if (prev && prev.exists !== false && prev.id !== photoId && !out.includes(prev.id)) out.push(prev.id);
    return out;
  }

  function defaultEditForCurrentRecipe() {
    return {
      renderVersion: CURRENT_RENDER_VERSION,
      stockCalibration: stockVariant(state.recipeId),
      scannerHead: "stock",
      recipeId: state.recipeId,
      filmCode: state.filmCode,
      filmDisabled: state.filmDisabled,
      filmMood: state.filmMood,
      outputMode: 0,
      userExposureEv: 0.0,
      userWarmth: 0.0,
      printExposureEv: 0.0,
      formatMm: 36.0,
      pushStops: 0.0,
      enableGrain: 1,
      filmBorder: 0,
      mount: newMount("none"),
      dateBack: state.dateBack ? 1 : 0,
      dateStyle: state.dateStyle,
      dateText: state.dateText,
      withMat: 0,
      grading: defaultGrading(),
    };
  }

  const glass = new window.LiquidGlassRenderer(document.getElementById("liquid-glass-gl"));

  function postNative(action, payload = {}) {
    if (["develop","darkroom","grading","framing"].includes(action)) {
      payload = {...payload, photoId: state.photoId};
    }
    window.KomaBridge.post(action, payload);
  }

  function swapGlassText(el, text) {
    el.innerHTML = "";
    [...text].forEach((ch, idx) => {
      const span = document.createElement("span");
      span.className = "glass-letter";
      span.style.setProperty("--glass-c", String(idx));
      span.textContent = ch === " " ? "\u00A0" : ch;
      el.appendChild(span);
    });
  }

  function deviceLabel(full, gpu) {
    if (window.KomaBridge?.platform !== "windows") return full;
    const short = /\b(?:RTX|GTX)\s*\d{3,4}(?:\s+Ti)?\b|\bIris(?:\(R\))?\s+Xe\b/i.exec(gpu || "");
    return short ? short[0].replace("(R)", "") : gpu || full;
  }

  let toastTimer = null;
  function showToast(msg) {
    const el = document.getElementById("glass-toast");
    el.textContent = msg?.includes?.("⌘") && window.KomaI18n ? window.KomaI18n.t(msg) : msg;
    el.classList.add("show");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => el.classList.remove("show"), 2400);
  }

  function positionLens(container, activeItem, lensSelector = ".travel-lens") {
    if (!container || !activeItem) return;
    const lens = container.querySelector(lensSelector);
    if (!lens) return;
    const cRect = container.getBoundingClientRect();
    const aRect = activeItem.getBoundingClientRect();
    if (aRect.width <= 0) return;
    const pad = parseFloat(getComputedStyle(container).paddingLeft) || 3;
    lens.style.width = `${aRect.width}px`;
    lens.style.transform = `translateX(${aRect.left - cRect.left + (container.scrollLeft || 0) - pad}px)`;
    glass.wake();
  }

  function updateAllLenses() {
    document.querySelectorAll(".glass-tabs").forEach((tabs) => {
      const active = tabs.querySelector(".glass-tab-item.active");
      positionLens(tabs, active, ".travel-lens");
    });
    const dock = document.getElementById("film-dock");
    positionLens(dock, dock.querySelector(".film-card-btn.active"), ".dock-lens");
  }

  const filmSwitch=document.getElementById("sw-film");
  function sourceLabel(){return state.filmDisabled ? "原片调色" : state.filmCode}
  function syncFilmSource(){
    const direct=state.filmDisabled;
    document.body.classList.toggle("direct-grade",direct);
    if(filmSwitch.getAttribute("aria-checked")!==String(!direct))
      postNative("setImportSource",{filmDisabled:direct});
    filmSwitch.setAttribute("aria-checked",String(!direct));
    filmSwitch.title=direct?"恢复胶片模拟和暗房设置":"关闭胶片模拟，直接在原片上调色";
    filmSwitch.lastElementChild.classList.toggle("on",!direct);
    document.getElementById("film-source-label").textContent=sourceLabel();
    document.getElementById("grade-before").title=direct?"按住查看调色前的原片":"按住查看仅胶片效果";
  }
  function updateMatTypography() {
    syncFilmSource();
    const fmtLabel =
      state.formatMm <= 20 ? "HALF FRAME" :
      state.formatMm <= 40 ? "35MM" :
      state.formatMm <= 70 ? "120 MEDIUM FORMAT" : "4×5 LARGE FORMAT";
    document.getElementById("mat-film-code").textContent = state.filmDisabled?"ORIGINAL":state.filmCode;
    document.getElementById("mat-caption-right").textContent = state.filmDisabled?"":`${state.filmMood} · ${fmtLabel}`;
    document.getElementById("split-right-tag").textContent = sourceLabel();
  }

  function serializeEdit() {
    const corrections=window.KomaGeometry.serialized(state.corrections);
    return {
      ...(Object.keys(corrections).length?{corrections}:{}),
      renderVersion: state.renderVersion,
      stockCalibration: state.stockCalibration,
      scannerHead: state.scannerHead,
      jpegDisabled: state.jpegDisabled,
      ...(state.isRaw && state.renderVersion >= 7 && state.rawGray ? {rawGray: [...state.rawGray]} : {}),
      ...(state.isRaw && state.renderVersion >= 8 && state.rawTemp >= 2000 ? {rawTemp: Math.round(state.rawTemp)} : {}),
      ...(state.isRaw && state.renderVersion >= 8 && Math.abs(state.rawTint) > 0.01 ? {rawTint: Math.round(state.rawTint)} : {}),
      ...(state.isRaw && state.renderVersion >= 8 && state.rawHighlightMode > 0 ? {rawHighlightMode: state.rawHighlightMode} : {}),
      recipeId: state.recipeId,
      filmCode: state.filmCode,
      filmDisabled: state.filmDisabled,
      filmMood: state.filmMood,
      outputMode: state.outputMode,
      userExposureEv: state.userExposureEv,
      userWarmth: state.userWarmth,
      printExposureEv: state.printExposureEv,
      formatMm: state.formatMm,
      pushStops: state.pushStops,
      enableGrain: state.enableGrain ? 1 : 0,
      ...(Math.abs(state.grainAmount - 1.0) > 0.001 ? {grainAmount: Math.round(state.grainAmount * 100) / 100} : {}),
      ...(Math.abs(state.halationAmount - 1.0) > 0.001 ? {halationAmount: Math.round(state.halationAmount * 100) / 100} : {}),
      filmBorder: state.mount.style === "film" ? 1 : 0,
      mount: JSON.parse(JSON.stringify(state.mount)),
      dateBack: state.dateBack ? 1 : 0,
      dateStyle: state.dateStyle,
      dateText: state.dateText,
      withMat: state.legacyMat ? 1 : 0,
      grading: JSON.parse(JSON.stringify(state.grading)),
    };
  }

  // Keep only parameter snapshots for the open photo. A drag is one undo step
  // even if rendering or the debounced disk save runs throughout the gesture.
  const undoBtn = document.getElementById("edit-undo");
  const redoBtn = document.getElementById("edit-redo");
  let edits = [], editIndex = -1, activeGesture = null, lastGesture = null;
  window.addEventListener("pointerdown", () => { activeGesture = {}; }, true);
  for (const event of ["pointerup", "pointercancel", "blur"]) {
    window.addEventListener(event, () => { activeGesture = null; });
  }
  function syncHistory() {
    undoBtn.disabled = editIndex <= 0;
    redoBtn.disabled = editIndex < 0 || editIndex >= edits.length - 1;
  }
  function newRevision() {
    return Array.from(crypto.getRandomValues(new Uint32Array(4)),n=>n.toString(16).padStart(8,"0")).join("");
  }
  let editRevision=newRevision();
  function rememberEdit(reset = false) {
    const snapshot = JSON.stringify(serializeEdit());
    if (reset || snapshot !== edits[editIndex]) editRevision=newRevision();
    if (reset) {
      edits = [snapshot];
      editIndex = 0;
      lastGesture = null;
    } else if (snapshot !== edits[editIndex]) {
      edits.length = editIndex + 1;
      if (activeGesture && lastGesture === activeGesture && editIndex > 0) {
        edits[editIndex] = snapshot;
      } else {
        edits.push(snapshot);
        if (edits.length > 51) edits.shift();
        editIndex = edits.length - 1;
      }
      lastGesture = activeGesture;
    }
    syncHistory();
  }
  function typingText() {
    return document.activeElement?.matches('input:not([type="range"]),textarea,[contenteditable="true"]');
  }
  function historyStep(step) {
    if (typingText()) return document.execCommand(step < 0 ? "undo" : "redo");
    if (!state.hasPhoto || state.loadingPhotoId || state.catalogOpen || lib.gridMode ||
        lib.lightTableMode || state.burstCompareOpen || state.diptychOpen) return;
    const next = editIndex + step;
    if (next < 0 || next >= edits.length) return;
    finishCurrentEdit();
    editIndex = next;
    editRevision=newRevision();
    lastGesture = null;
    applySavedEditToUI(JSON.parse(edits[editIndex]));
    syncHistory();
    requestDevelop(true, false);
    scheduleSaveEdit(false);
  }
  undoBtn.addEventListener("click", () => historyStep(-1));
  redoBtn.addEventListener("click", () => historyStep(1));

  const saves = window.KomaSaves.create({
    post: postNative,
    status: document.getElementById("save-status"),
    language: () => window.KomaI18n?.lang
  });
  let saveEditTimer = null, saveDeadline = null;
  for (const event of ["pointerup", "pointercancel", "pagehide", "blur"]) {
    window.addEventListener(event, () => { if (saveEditTimer !== null) flushSaveEdit(); });
  }
  let savedCorrections="";
  function scheduleSaveEdit(record = true) {
    if (!state.hasPhoto || !state.photoId || state.loadingPhotoId) return;
    if (record) rememberEdit();
    clearTimeout(saveEditTimer);
    saves.markDirty();
    saveEditTimer = setTimeout(flushSaveEdit, 350);
    if (saveDeadline === null) saveDeadline = setTimeout(flushSaveEdit, 1300);
  }

  // Save before switching photos or letting a batch operation read the library.
  function flushSaveEdit() {
    if (saveEditTimer === null) return;
    clearTimeout(saveEditTimer);
    clearTimeout(saveDeadline);
    saveDeadline = saveEditTimer = null;
    const edit=serializeEdit(), key=JSON.stringify(edit.corrections||{});
    if (state.activeVariantId) {
      const av = state.variants.find((x) => x.id === state.activeVariantId);
      if (av) av.edit = edit;
    }
    saves.submit({ request: newRevision(), photoId: state.photoId, variantId: state.activeVariantId || "", edit, refreshThumbnail:key!==savedCorrections });
    savedCorrections=key;
    const row = lib.photos.find((p) => p.id === state.photoId);
    if (row && !row.edited) {
      row.edited = true;
      const item = document.querySelector(`.filmstrip-item[data-photo-id="${CSS.escape(state.photoId)}"]`);
      if (item && !item.querySelector(".filmstrip-dot")) {
        const dot = document.createElement("span");
        dot.className = "filmstrip-dot";
        item.appendChild(dot);
      }
      if (lib.gridMode) renderLibraryGrid();
    }
  }

  // ---------------------------------------------------------------------------
  // Metal Render Dispatchers (Stage A Develop / Stage B Darkroom / Stage C Grading)
  // ---------------------------------------------------------------------------

  let devTimer = null;
  function requestDevelop(immediate = false, save = true) {
    if (!state.hasPhoto || state.loadingPhotoId) return;
    clearTimeout(devTimer);
    if (save) scheduleSaveEdit();
    const send = () => {
      const edit = serializeEdit();
      postNative("develop", { ...edit, edit });
    };
    if (immediate) send();
    else devTimer = setTimeout(send, 38);
  }

  let darkRaf = null;
  function requestDarkroom() {
    if (!state.hasPhoto || state.loadingPhotoId || state.filmDisabled) return;
    scheduleSaveEdit();
    if (darkRaf) return;
    darkRaf = requestAnimationFrame(() => {
      darkRaf = null;
      if(state.filmDisabled)return;
      postNative("darkroom", {
        recipeId: state.recipeId,
        stockCalibration: state.stockCalibration,
        scannerHead: state.scannerHead,
        renderVersion: state.renderVersion,
        outputMode: state.outputMode,
        printExposureEv: state.printExposureEv,
        userWarmth: state.userWarmth,
        grading: state.grading,
        edit: serializeEdit(),
      });
    });
  }

  let gradeRaf = null;
  function requestGrading(save=true) {
    if (!state.hasPhoto || state.loadingPhotoId) return;
    if(save) scheduleSaveEdit();
    if (gradeRaf) return;
    gradeRaf = requestAnimationFrame(() => {
      gradeRaf = null;
      const message={gradeView:photoUI.view()||gradeUI.view(),renderVersion:state.renderVersion,grading:state.grading,edit:serializeEdit()};
      if(message.gradeView===16||(message.gradeView>=32&&message.gradeView<44)){
        const preview=gradeUI.previewGrade();
        if(preview) message.previewGrade=preview;
      }
      postNative("grading",message);
    });
  }

  let frameRaf = null;
  function requestFraming() {
    if (!state.hasPhoto || state.loadingPhotoId) return;
    scheduleSaveEdit();
    if (frameRaf) return;
    frameRaf = requestAnimationFrame(() => {
      frameRaf = null;
      postNative("framing", { renderVersion: state.renderVersion, gradeView: photoUI.view(), edit: serializeEdit() });
    });
  }

  function finishCurrentEdit() {
    flushSaveEdit();
    clearTimeout(devTimer);
    clearTimeout(dateInputTimer);
    for (const raf of [darkRaf, gradeRaf, frameRaf]) {
      if (raf !== null) cancelAnimationFrame(raf);
    }
    darkRaf = gradeRaf = frameRaf = null;
  }

  // ---------------------------------------------------------------------------
  // Real-Time GPU 4-Channel Color Histogram & Monotonic Tone Curve (Modularized)
  // ---------------------------------------------------------------------------
  let gradeUI = null;
  const scopesCurve = window.KomaScopesCurve.create({ state, getGradeUI: () => gradeUI });
  const drawHistogram = scopesCurve.drawHistogram;
  const evalMonotonicSpline = scopesCurve.evalMonotonicSpline;
  const drawCurveCanvas = scopesCurve.drawCurveCanvas;

  function applyUnifiedLook(lookEdit, label) {
    if (!state.hasPhoto || state.loadingPhotoId || !lookEdit) return;
    if (lookEdit.recipeId) {
      state.filmDisabled = !!lookEdit.filmDisabled;
      applyFilmSelection(state, lookEdit.recipeId, lookEdit.stockCalibration || stockVariant(lookEdit.recipeId));
      selectRecipeById(lookEdit.recipeId, false);
    }
    if (typeof lookEdit.outputMode === "number") {
      state.outputMode = lookEdit.outputMode;
    }
    if (typeof lookEdit.scannerHead === "string") {
      state.scannerHead = lookEdit.scannerHead;
    }
    if (typeof lookEdit.formatMm === "number" && lookEdit.formatMm > 0) {
      state.formatMm = lookEdit.formatMm;
      document.getElementById("val-format").textContent = `${state.formatMm} mm`;
      document.querySelectorAll("#tabs-format .glass-tab-item").forEach((b) =>
        b.classList.toggle("active", b.dataset.val === String(state.formatMm))
      );
    }
    if (typeof lookEdit.pushStops === "number") {
      state.pushStops = lookEdit.pushStops;
      const pn = Math.round(state.pushStops);
      document.getElementById("val-push").textContent = pn === 0 ? "标准 0" : (pn > 0 ? `迫冲 +${pn}` : `降冲 ${pn}`);
      document.querySelectorAll("#tabs-push .glass-tab-item").forEach((b) =>
        b.classList.toggle("active", b.dataset.val === String(pn))
      );
    }
    if (typeof lookEdit.printExposureEv === "number") {
      state.printExposureEv = lookEdit.printExposureEv;
      slPrint.value = String(state.printExposureEv);
      document.getElementById("val-print-ev").textContent = `${state.printExposureEv >= 0 ? "+" : ""}${state.printExposureEv.toFixed(2)} EV`;
    }
    if (typeof lookEdit.userExposureEv === "number") {
      state.userExposureEv = lookEdit.userExposureEv;
      slExp.value = String(state.userExposureEv);
      document.getElementById("val-exposure").textContent = `${state.userExposureEv >= 0 ? "+" : ""}${state.userExposureEv.toFixed(2)} EV`;
    }
    if (typeof lookEdit.userWarmth === "number") {
      state.userWarmth = lookEdit.userWarmth;
      slWarm.value = String(state.userWarmth);
      document.getElementById("val-warmth").textContent = `${state.userWarmth >= 0 ? "+" : ""}${state.userWarmth.toFixed(2)}`;
    }
    if (lookEdit.enableGrain !== undefined) {
      state.enableGrain = !!lookEdit.enableGrain;
      const swg = document.getElementById("sw-grain");
      if (swg) { swg.classList.toggle("on", state.enableGrain); swg.setAttribute("aria-checked", String(state.enableGrain)); }
    }
    if (typeof lookEdit.grainAmount === "number") {
      state.grainAmount = Math.max(0, Math.min(2, lookEdit.grainAmount));
    }
    if (typeof lookEdit.halationAmount === "number") {
      state.halationAmount = Math.max(0, Math.min(2, lookEdit.halationAmount));
    }
    if (lookEdit.grading) {
      state.grading = { ...defaultGrading(), ...JSON.parse(JSON.stringify(lookEdit.grading)), enabled: true };
      state.grading.masks = restoreMasks(state.grading.masks);
    }
    if (lookEdit.mount) {
      restoreMount({ mount: lookEdit.mount });
    }
    if (lookEdit.dateBack !== undefined) {
      state.dateBack = !!lookEdit.dateBack;
      if (lookEdit.dateStyle !== undefined) state.dateStyle = Number(lookEdit.dateStyle) || 0;
    }
    syncFilmSource();
    syncOutputUI();
    syncOpticsSlidersUI();
    syncFramingUI();
    syncMountUI();
    gradeUI.sync();
    updateMatTypography();
    requestAnimationFrame(updateAllLenses);
    requestDevelop(true);
    if (label) showToast(`已应用「${label}」 · ⌘Z 撤销`);
  }

  gradeUI = window.KomaGrade({state,develop:()=>requestDevelop(true),defaults:defaultGrading,render:requestGrading,
    post:postNative,toast:showToast,draw:drawCurveCanvas,spline:evalMonotonicSpline,lenses:updateAllLenses,applyLook:applyUnifiedLook});
  const photoUI=window.KomaPhotoUI({state,toast:showToast,render:requestGrading,develop:requestDevelop,
    selectTab:tab=>document.querySelector('#tabs-inspector-mode [data-val="'+tab+'"]').click()});

  const syncAllGradingUI = gradeUI.sync;
  gradeUI.sync();

  // Layer 1 Film Darkroom Controls & Inspector Mode Switcher
  // ---------------------------------------------------------------------------

  function wireTabs(id, onChange) {
    const el = document.getElementById(id);
    if (!el) return;
    el.querySelectorAll(".glass-tab-item").forEach((btn) => {
      btn.addEventListener("click", () => {
        el.querySelectorAll(".glass-tab-item").forEach((b) => b.classList.remove("active"));
        btn.classList.add("active");
        positionLens(el, btn, ".travel-lens");
        onChange(btn.dataset.val, btn);
      });
    });
  }

  wireTabs("tabs-inspector-mode", (val) => {
    if(val!=="color") gradeUI.leave(true);
    document.body.classList.toggle("color-active",val==="color");
    const previous=state.inspectorTab;
    state.inspectorTab = val;
    if(val==="photo" && state.splitCompare) document.getElementById("btn-compare").click();
    document.body.classList.toggle("photo-active",val==="photo");
    document.getElementById("pane-photo").classList.toggle("active",val==="photo");
    photoUI.tab(val,previous);
    document.getElementById("pane-mount").classList.toggle("active", val === "mount");
    document.getElementById("pane-film").classList.toggle("active", val === "film");
    document.getElementById("pane-color").classList.toggle("active", val === "color");
    if (val === "color") {
      requestAnimationFrame(() => { drawCurveCanvas(); gradeUI.sync(); });
    }
    if (val === "photo") resetZoom();
    syncSoftProofUI();
    scheduleMetalCanvasSync();
    requestAnimationFrame(updateAllLenses);
  });

  var libraryUI = null;
  var viewportZoom = null;
  var compareKey = "";
  const btnCompare = document.getElementById("btn-compare");
  const origImg = document.getElementById("orig-photo");
  const zoomHdBadge = document.getElementById("zoom-hd-badge");

  // CFOutputMode numbers are also persisted in the library. Mode 0 has a
  // stock-specific optical path. The three paper surfaces keep fixed IDs.
  const outputTabs = document.getElementById("tabs-output");
  const outputModes = new Map([
    [0, { color: "负片扫描", bw: "黑白扫描", slide: "正片透射", cinema: "2383 拷贝" }],
    [1, { color: "RA-4 光面", bw: "银盐光面", slide: "正片光面" }],
    [2, { color: "RA-4 绒面", bw: "银盐绒面", slide: "正片绒面" }],
    [3, { color: "Baryta 哑光", bw: "银盐哑光", slide: "正片哑光" }],
  ]);
  for (const id of outputModes.keys()) {
    const button = document.createElement("button");
    button.type = "button";
    button.className = "glass-tab-item";
    button.dataset.val = String(id);
    outputTabs.appendChild(button);
  }

  const legacyRender = document.getElementById("legacy-render");
  function syncUpgradeLabel() {
    const label = state.isJpeg && state.renderVersion === 4 ? "JPG 优化 · 升级" : "升级至 v" + CURRENT_RENDER_VERSION;
    legacyRender.textContent = window.KomaI18n?.t(label) ?? label;
  }
  legacyRender.addEventListener("click", () => {
    if (state.renderVersion < 6) state.jpegDisabled = state.isJpeg && state.renderVersion === 3;
    state.renderVersion = CURRENT_RENDER_VERSION;
    syncOutputUI();
    requestDevelop(true);
  });

  // A JPEG switch must not downgrade the optical pipeline on v6 edits.
  const jpegAdapt = document.getElementById("jpeg-adapt");
  jpegAdapt.addEventListener("click", () => {
    if (!state.isJpeg || jpegAdapt.hidden) return;
    if (state.renderVersion < 6) {
      state.jpegDisabled = state.renderVersion >= 4;
      state.renderVersion = CURRENT_RENDER_VERSION;
    } else {
      state.jpegDisabled = !state.jpegDisabled;
    }
    syncOutputUI();
    requestDevelop(true);
  });

  const supportsPortraScan = edit => edit?.renderVersion >= 6 &&
    filmData.portraitScanners.includes(filmData.variants[edit.recipeId]?.[edit.stockCalibration] || edit.recipeId);
  const scannerPicker = document.getElementById("scanner-picker");
  scannerPicker.addEventListener("click", e => {
    const next = e.target.closest("[data-head]")?.dataset.head;
    if (!next || scannerPicker.hidden || state.scannerHead === next) return;
    if (next === "portraScan1" && !supportsPortraScan(state)) return;
    state.scannerHead = next;
    syncOutputUI();
    requestDarkroom();
  });

  function syncOutputUI() {
    const film = state.catalogById[state.recipeId];
    const material = film?.is_positive ? "slide" : film?.is_bw ? "bw" : "color";
    const cinema = !!film?.cinema_print;
    scannerPicker.hidden = !film || material !== "color" || cinema || state.outputMode !== 0 || state.renderVersion < 6;
    scannerPicker.querySelector('[data-head="portraScan1"]').hidden = !supportsPortraScan(state);
    scannerPicker.querySelector(".section-value").textContent =
      state.scannerHead === "portraScan1" ? "实拍配色 · 试验版" : "81 波段 · 模拟";
    for (const button of scannerPicker.querySelectorAll("[data-head]")) {
      button.setAttribute("aria-pressed", String(button.dataset.head === state.scannerHead));
    }
    for (const button of outputTabs.querySelectorAll(".glass-tab-item")) {
      const id = Number(button.dataset.val);
      const labels = outputModes.get(id);
      button.textContent = id === 0 && cinema ? labels.cinema : labels[material];
      button.classList.toggle("active", id === state.outputMode);
      button.setAttribute("aria-pressed", String(id === state.outputMode));
    }
    // A background WebView can defer animation frames while reopening an edit.
    positionLens(outputTabs, outputTabs.querySelector(".glass-tab-item.active"));
    const previousJpeg = state.isJpeg && state.renderVersion === 4;
    syncUpgradeLabel();
    legacyRender.hidden = state.renderVersion === CURRENT_RENDER_VERSION;
    if (state.isRaw) gradeUI.sync();
    jpegAdapt.hidden = !state.isJpeg || previousJpeg || state.renderVersion < 3;
    const adapted = state.renderVersion >= 4 && !state.jpegDisabled;
    jpegAdapt.setAttribute("aria-pressed", String(adapted));
    jpegAdapt.textContent = adapted ? "JPG 优化 · 开" : "JPG 优化 · 关";
    document.getElementById("output-exposure-label").textContent =
      state.outputMode !== 0 ? "印放曝光 · +EV 变暗" :
      cinema ? "拷贝亮度 · +EV 变亮" :
      film?.is_positive ? "灯箱曝光 · +EV 变亮" : "扫描增益 · +EV 变亮";
    viewportZoom?.syncSoftProofUI();
    requestAnimationFrame(updateAllLenses);
  }

  // Film Dock & 35-Stock Physical Film Vault (Modularized in film_catalog.js)
  var filmCatalog = window.KomaFilmCatalog.init({
    state, lib, CURATED_FILM_IDS, FEATURED_FALLBACK, CURRENT_RENDER_VERSION,
    stockVariant, positionLens, updateAllLenses, syncOutputUI, updateMatTypography,
    syncMountUI, requestDevelop, wireTabs, showToast, glass,
    deferPhotoAction,
    getSetGridMode: () => libraryUI?.setGridMode,
    getSyncSoftProofUI: () => viewportZoom?.syncSoftProofUI,
    getScheduleMetalCanvasSync: () => viewportZoom?.scheduleMetalCanvasSync,
  });
  var {
    updateMoreButtonVisual, applyFilmSelection, selectRecipeById,
    hydrateCatalog, renderCatalogGrid, openCatalog, closeCatalog,
  } = filmCatalog;

  wireTabs("tabs-output", (val) => {
    state.outputMode = Number(val);
    syncOutputUI();
    requestDarkroom();
  });

  wireTabs("tabs-format", (val) => {
    state.formatMm = parseFloat(val);
    document.getElementById("val-format").textContent = `${val} mm`;
    updateMatTypography();
    requestDevelop(true);
  });

  wireTabs("tabs-push", (val) => {
    state.pushStops = parseFloat(val);
    const n = parseInt(val, 10);
    document.getElementById("val-push").textContent = n === 0 ? "标准 0" : (n > 0 ? `迫冲 +${n}` : `降冲 ${n}`);
    requestDevelop(true);
  });

  const slExp = document.getElementById("sl-exposure");
  const slWarm = document.getElementById("sl-warmth");
  const slPrint = document.getElementById("sl-print-ev");

  slExp.addEventListener("input", () => {
    state.userExposureEv = parseFloat(slExp.value);
    document.getElementById("val-exposure").textContent = `${state.userExposureEv >= 0 ? "+" : ""}${state.userExposureEv.toFixed(2)} EV`;
    requestDevelop(false);
  });
  slExp.addEventListener("dblclick", () => { slExp.value = "0"; slExp.dispatchEvent(new Event("input")); });

  slWarm.addEventListener("input", () => {
    state.userWarmth = parseFloat(slWarm.value);
    document.getElementById("val-warmth").textContent = `${state.userWarmth >= 0 ? "+" : ""}${state.userWarmth.toFixed(2)}`;
    requestDarkroom();
  });
  slWarm.addEventListener("dblclick", () => { slWarm.value = "0"; slWarm.dispatchEvent(new Event("input")); });

  slPrint.addEventListener("input", () => {
    state.printExposureEv = parseFloat(slPrint.value);
    document.getElementById("val-print-ev").textContent = `${state.printExposureEv >= 0 ? "+" : ""}${state.printExposureEv.toFixed(2)} EV`;
    requestDarkroom();
  });
  slPrint.addEventListener("dblclick", () => { slPrint.value = "0"; slPrint.dispatchEvent(new Event("input")); });

  function wireSwitch(id, initial, onToggle) {
    const el = document.getElementById(id);
    if (!el) return;
    el.classList.toggle("on", initial);
    el.setAttribute("aria-checked", String(initial));
    el.addEventListener("click", () => {
      const next = !el.classList.contains("on");
      el.classList.toggle("on", next);
      el.setAttribute("aria-checked", String(next));
      onToggle(next);
    });
  }

  function openDirectColor(){document.querySelector('#tabs-inspector-mode [data-val="color"]').click()}
  document.getElementById("direct-color").onclick=openDirectColor;
  filmSwitch.onclick=()=>{
    if(state.loadingPhotoId)return;
    state.filmDisabled=!state.filmDisabled;
    updateMatTypography();syncMountUI();
    if(state.filmDisabled && state.inspectorTab==="film")openDirectColor();
    requestDevelop(true);
    requestAnimationFrame(updateAllLenses);
  };
  syncFilmSource();

  wireSwitch("sw-grain", true, (on) => { state.enableGrain = on; syncOpticsSlidersUI(); syncOutputUI(); requestDevelop(true); });

  const slGrainAmt = document.getElementById("sl-grain-amount");
  const slHalAmt = document.getElementById("sl-halation-amount");
  const valGrainAmt = document.getElementById("val-grain-amount");
  const valHalAmt = document.getElementById("val-halation-amount");
  const grainAmtGroup = document.getElementById("grain-amount-group");

  function syncOpticsSlidersUI() {
    if (slGrainAmt) slGrainAmt.value = String(state.grainAmount);
    if (valGrainAmt) valGrainAmt.textContent = `${Math.round(state.grainAmount * 100)}%`;
    if (grainAmtGroup) grainAmtGroup.style.opacity = state.enableGrain ? "1" : "0.42";
    if (slHalAmt) slHalAmt.value = String(state.halationAmount);
    if (valHalAmt) valHalAmt.textContent = `${Math.round(state.halationAmount * 100)}%`;
  }
  slGrainAmt?.addEventListener("input", () => {
    state.grainAmount = Math.round(parseFloat(slGrainAmt.value) * 100) / 100;
    if (valGrainAmt) valGrainAmt.textContent = `${Math.round(state.grainAmount * 100)}%`;
    requestDevelop(false);
  });
  slGrainAmt?.addEventListener("dblclick", () => {
    state.grainAmount = 1.0;
    syncOpticsSlidersUI();
    requestDevelop(true);
  });
  slHalAmt?.addEventListener("input", () => {
    state.halationAmount = Math.round(parseFloat(slHalAmt.value) * 100) / 100;
    if (valHalAmt) valHalAmt.textContent = `${Math.round(state.halationAmount * 100)}%`;
    requestDevelop(false);
  });
  slHalAmt?.addEventListener("dblclick", () => {
    state.halationAmount = 1.0;
    syncOpticsSlidersUI();
    requestDevelop(true);
  });

  const btnBorder = document.getElementById("btn-border");
  const mountNode = id => document.getElementById("mount-" + id);
  const styles = {
    gallery: ["画廊留白", 8, "#ffffff"], blur: ["虚化悬浮", 15],
    gear: ["相机铭牌", 0, "#191a1b"], palette: ["取色色卡", 5, "#eff1f3"],
    instant: ["拍立得相纸", 6, "#f9f6ed"], film: ["胶片片边", 0],
  };
  const labels = { camera:"机身", lens:"镜头", focal:"焦距", aperture:"光圈", shutter:"快门",
    iso:"ISO", date:"日期", recipe:"胶片", signature:"署名" };
  const mainFields = Object.keys(labels).slice(0,6);
  const sliders = { width:["边距",0,30], radius:["圆角",0,12], shadow:["阴影",0,90], blur:["虚化",1,12], size:["字号",65,155] };
  let presets = [], mountClipboard = null;
  function newMount(style) {
    const [,width,color] = styles[style] || [];
    return { style, mode:"full", width:width ?? 0, color:color || "#ffffff", ratio:"auto",
      shadow:style === "blur" ? 50 : 0, radius:style === "blur" ? 1.6 : 0, blur:4,
      font:"auto", align:"auto", size:100, fields:[...mainFields], values:{} };
  }
  function restoreMount(saved) {
    const style = saved?.mount?.style || (saved?.filmBorder ? "film" : "none");
    state.mount = { ...newMount(style), ...JSON.parse(JSON.stringify(saved?.mount || (saved?.filmBorder ? {mode:"off"} : {}))) };
  }
  // Never transfer a manually corrected lens, camera or exposure to another photo.
  function portableMount(m) {
    return { ...m, fields:[...m.fields], values:m.values.signature ? {signature:m.values.signature} : {} };
  }
  function mountChanged() {
    syncFramingUI();
    requestFraming();
    glass.wake();
  }
  function chooseMount(style, reset = false) {
    const old = state.mount;
    const next = newMount(style);
    if (!reset) {
      for (const key of ["mode","fields","values","ratio"]) next[key] = old[key];
    }
    state.mount = next;
    setLegacyMat(false);
    mountChanged();
  }
  function updatePresets() {
    const select = mountNode("presets");
    select.replaceChildren(new Option("我的装裱预设",""));
    presets.forEach((p,i) => select.add(new Option(p.name,String(i))));
  }
  for (const [id,[name]] of Object.entries(styles)) {
    const button = document.createElement("button");
    button.dataset.style = id;
    button.append(document.createElement("i"), name);
    button.onclick = () => { if (id !== state.mount.style) chooseMount(id); };
    mountNode("grid").append(button);
  }
  for (const [id,name] of Object.entries(labels)) {
    const row = document.createElement("label");
    row.innerHTML = '<input type="checkbox"><span></span>' + (id === "recipe" ? "<small></small>" :
      '<input class="date-text-input" type="text" maxlength="80" spellcheck="false">');
    row.querySelector("span").textContent = name;
    const [toggle, input] = row.querySelectorAll("input");
    toggle.dataset.field = id;
    toggle.setAttribute("aria-label","显示" + name);
    toggle.onchange = () => {
      const selected = new Set(state.mount.fields);
      if (toggle.checked) selected.add(id); else selected.delete(id);
      state.mount.fields = [...selected];
      mountChanged();
    };
    if (input) {
      input.setAttribute("aria-label",name);
      input.oninput = () => {
        state.mount.values[id] = input.value;
        mountChanged();
      };
    }
    mountNode("fields").append(row);
  }
  for (const [key,[name,min,max]] of Object.entries(sliders)) {
    const row = document.createElement("label");
    row.innerHTML = name + '<input type="range" class="glass-slider"><output></output>';
    Object.assign(row.querySelector("input"),{min,max,step:key === "radius" ? .1 : 1});
    row.querySelector("input").dataset.mount = key;
    mountNode("sliders").append(row);
  }
  document.querySelectorAll("[data-mount]").forEach(input => {
    input.oninput = () => {
      state.mount[input.dataset.mount] = input.type === "range" ? Number(input.value) : input.value;
      mountChanged();
    };
  });
  mountNode("modes").onclick = e => {
    if (!e.target.dataset.mode) return;
    state.mount.mode = e.target.dataset.mode;
    mountChanged();
  };
  mountNode("none").onclick = () => chooseMount("none");
  mountNode("reset").onclick = () => chooseMount(state.mount.style,true);
  mountNode("presets").onchange = e => {
    const preset = presets[e.target.value];
    if (!preset) return;
    restoreMount({mount:preset.mount});
    setLegacyMat(false);
    e.target.value = "";
    mountChanged();
  };
  mountNode("save").onclick = () => {
    mountNode("naming").hidden = false;
    mountNode("name").focus();
  };
  mountNode("cancel").onclick = () => { mountNode("naming").hidden = true; };
  mountNode("name").onkeydown = e => {
    if (e.key === "Enter" && !e.isComposing) mountNode("confirm").click();
    if (e.key === "Escape") mountNode("cancel").click();
  };
  mountNode("confirm").onclick = () => {
    const name = mountNode("name").value.trim();
    if (!name || presets.some(p=>p.name === name)) return showToast("请输入未使用的预设名称");
    presets.push({name, mount:portableMount(state.mount)});
    postNative("saveMountPresets",{presets});
    updatePresets();
    mountNode("name").value = "";
    mountNode("naming").hidden = true;
    showToast("已保存样式与署名，拍摄参数随原片读取");
  };
  mountNode("copy").onclick = () => {
    if (!state.hasPhoto) return showToast("请先打开一张照片");
    flushSaveEdit();
    mountClipboard = portableMount(state.mount);
    document.getElementById("btn-grid-mount").hidden = false;
    setGridMode(true);
    showToast("选中目标照片后点「粘贴装裱」，保留各自的调色");
  };
  document.getElementById("btn-grid-mount").onclick = () => {
    const ids = getTargetPhotoIds();
    if (!ids.length || !mountClipboard) return showToast("请先选择照片");
    flushSaveEdit();
    if (ids.includes(state.photoId) && !state.loadingPhotoId) {
      const values = state.mount.values;
      setLegacyMat(false);
      restoreMount({mount:mountClipboard});
      state.mount.values = {...values,signature:mountClipboard.values.signature || ""};
      mountChanged();
      flushSaveEdit();
    }
    postNative("pasteMount",{photoIds:ids, mount:mountClipboard, fallbackEdit:{...defaultEditForCurrentRecipe(), dateBack:0, dateText:""}});
  };

  function hasMount() {
    return state.mount.style !== "none" || state.legacyMat;
  }

  function syncMountUI() {
    const m = state.mount;
    const off = m.style === "none", noText = m.mode === "off", film = m.style === "film";
    const framed = hasMount();
    btnBorder.classList.toggle("is-active",framed);
    btnBorder.setAttribute("aria-pressed",String(framed));
    btnBorder.title = framed ? "取消装裱" : "添加默认边框并打开照片装裱";
    mountNode("title").textContent = state.legacyMat ? "外框模板 · 旧版留白" : "外框模板";
    mountNode("none").classList.toggle("active",!framed);
    mountNode("save").disabled = off;
    if (off) mountNode("naming").hidden = true;
    mountNode("none").setAttribute("aria-pressed",String(!framed));
    mountNode("settings").hidden = off;
    for (const button of mountNode("grid").children) {
      const active = button.dataset.style === m.style;
      button.classList.toggle("active",active);
      button.setAttribute("aria-pressed",String(active));
    }
    if (off) return;
    mountNode("fields").hidden = m.mode !== "custom";
    mountNode("paper").hidden = film || m.style === "blur";
    mountNode("type").hidden = noText;
    for (const button of mountNode("modes").children) {
      button.classList.toggle("active",button.dataset.mode === m.mode);
      button.setAttribute("aria-pressed",String(button.dataset.mode === m.mode));
    }
    document.querySelectorAll("[data-mount]").forEach(input => {
      const key = input.dataset.mount;
      if (input.value !== String(m[key])) input.value = m[key];
      if (input.type === "range") {
        input.parentElement.hidden = key === "size" ? noText : film || (key === "blur" && m.style !== "blur");
        input.nextElementSibling.value = m[key] + "%";
      }
    });
    document.querySelectorAll("[data-field]").forEach(toggle => {
      const key = toggle.dataset.field;
      toggle.checked = m.fields.includes(key);
      const input = toggle.parentElement.lastElementChild;
      if (key === "recipe") input.textContent = state.filmDisabled?"ORIGINAL":state.filmCode;
      else {
        input.disabled = !toggle.checked;
        if (input.value !== (m.values[key] || "")) input.value = m.values[key] || "";
        input.placeholder = state.metadata[key] || (key === "signature" ? "署名或题注" : "可手动补充");
      }
    });
    const fields = m.mode === "custom" ? m.fields : m.mode === "compact" ? ["camera","focal"] : mainFields;
    const visible = fields.map(k=>k === "recipe" ? (state.filmDisabled?"ORIGINAL":state.filmCode) : m.values[k]?.trim() || state.metadata[k]).filter(Boolean);
    const status = mountNode("status");
    status.textContent = noText ? "" : visible.join("  ·  ") || "没有可显示的拍摄信息，可在自定义中补充。";
    if (film) status.textContent += "  片边随暗房画幅和胶卷变化，保留原厂印记。";
    status.hidden = !status.textContent;
  }

  state.mount = newMount("none");
  syncMountUI();
  const swDateBack = document.getElementById("sw-date-back");
  const dateBackOptions = document.getElementById("date-back-options");
  const inputDateText = document.getElementById("input-date-text");

  function syncFramingUI() {
    syncMountUI();
    if (swDateBack) {
      swDateBack.classList.toggle("on", !!state.dateBack);
      swDateBack.setAttribute("aria-checked", String(!!state.dateBack));
    }
    if (dateBackOptions) dateBackOptions.classList.toggle("open", !!state.dateBack);
    document.querySelectorAll("#date-style-pills .mini-pill").forEach((b) => {
      b.classList.toggle("active", parseInt(b.dataset.dstyle, 10) === state.dateStyle);
    });
    if (inputDateText && document.activeElement !== inputDateText) {
      inputDateText.value = state.dateText || "";
      inputDateText.placeholder = state.extractedDate ? `EXIF: ${state.extractedDate}` : "自动读取 EXIF 拍摄日期";
    }
    scheduleMetalCanvasSync();
  }

  // The toolbar toggles the frame. Opening the inspector tab alone never changes it.
  let pendingMountPhoto = "";
  function toggleMount() {
    chooseMount(hasMount() ? "none" : "gallery");
  }
  btnBorder.addEventListener("click", () => {
    if (lib.gridMode) setGridMode(false);
    document.querySelector('#tabs-inspector-mode [data-val="mount"]').click();
    document.getElementById("pane-mount").scrollTop = 0;
    if (state.loadingPhotoId) {
      // Two clicks during the same decode cancel each other.
      pendingMountPhoto = pendingMountPhoto === state.loadingPhotoId ? "" : state.loadingPhotoId;
      return;
    }
    if (!state.hasPhoto) return showToast("请先打开一张照片");
    toggleMount();
  });
  wireSwitch("sw-date-back", false, (on) => {
    state.dateBack = on;
    syncFramingUI();
    requestFraming();
    glass.wake();
  });
  document.getElementById("date-style-pills")?.addEventListener("click", (e) => {
    const btn = e.target.closest("[data-dstyle]");
    if (!btn) return;
    state.dateStyle = parseInt(btn.dataset.dstyle, 10) || 0;
    syncFramingUI();
    requestFraming();
  });
  let dateInputTimer = null;
  inputDateText?.addEventListener("input", () => {
    state.dateText = inputDateText.value.trim();
    scheduleSaveEdit();
    clearTimeout(dateInputTimer);
    dateInputTimer = setTimeout(() => requestFraming(), 160);
  });
  document.getElementById("btn-date-exif")?.addEventListener("click", () => {
    state.dateText = "";
    syncFramingUI();
    requestFraming();
    showToast(state.extractedDate ? `已恢复 EXIF 日期：${state.extractedDate}` : "已切换为自动日期");
  });

  // Keep older catalog previews and exports intact until a frame is chosen or removed.
  function setLegacyMat(on) {
    state.legacyMat = on;
    document.getElementById("mat-shell").classList.toggle("mat-enabled", on);
  }

  function applySavedEditToUI(saved) {
    photoUI.restore(saved?.corrections);
    state.filmDisabled=!!saved?.filmDisabled;
    restoreMount(saved);
    // Missing markers on older edits must keep the original material response.
    const replay = saved?.renderVersion >= 6 && savedVariants.get(saved.recipeId)?.includes(saved.stockCalibration);
    state.stockCalibration = saved ? (replay ? saved.stockCalibration : "original") : stockVariant(state.recipeId);
    const validHead = saved?.renderVersion >= 6 && (["narrow","broad"].includes(saved.scannerHead) ||
      (saved.scannerHead === "portraScan1" && supportsPortraScan(saved)));
    state.scannerHead = validHead ? saved.scannerHead : "stock";
    state.jpegDisabled = !!(saved?.renderVersion >= 6 && saved.jpegDisabled);
    state.rawGray = state.isRaw && saved?.renderVersion>=7 && Array.isArray(saved.rawGray) &&
      saved.rawGray.length===3 && saved.rawGray.every(x=>Number.isFinite(x) && x>=.012 && x<=.95)
      ? [...saved.rawGray] : null;
    state.rawTemp = state.isRaw && saved?.renderVersion>=8 && Number(saved.rawTemp) >= 2000 && Number(saved.rawTemp) <= 12000
      ? Math.round(Number(saved.rawTemp)) : 0;
    state.rawTint = state.isRaw && saved?.renderVersion>=8 && Number.isFinite(Number(saved.rawTint))
      ? Math.max(-100, Math.min(100, Math.round(Number(saved.rawTint)))) : 0;
    state.rawHighlightMode = state.isRaw && saved?.renderVersion>=8 && [0,1,2,3].includes(Number(saved.rawHighlightMode))
      ? Number(saved.rawHighlightMode) : 0;
    if (!saved || typeof saved !== "object") {
      state.renderVersion = CURRENT_RENDER_VERSION;
      state.userExposureEv = 0;
      state.userWarmth = 0;
      state.printExposureEv = 0;
      state.formatMm = 36;
      state.pushStops = 0;
      state.outputMode = 0;
      state.enableGrain = true;
      state.grainAmount = 1.0;
      state.halationAmount = 1.0;
      state.grading = defaultGrading();
    } else {
      state.renderVersion = Math.min(CURRENT_RENDER_VERSION, Math.max(1, Math.trunc(Number(saved.renderVersion)) || 1));
      if (saved.recipeId) selectRecipeById(saved.recipeId, false);
      const mode = Number(saved.outputMode);
      state.outputMode = outputModes.has(mode) ? mode : 0;
      state.userExposureEv = Number(saved.userExposureEv || 0);
      state.userWarmth = Number(saved.userWarmth || 0);
      state.printExposureEv = Number(saved.printExposureEv || 0);
      state.formatMm = Number(saved.formatMm || 36);
      state.pushStops = Number(saved.pushStops || 0);
      state.enableGrain = saved.enableGrain !== 0;
      state.grainAmount = Number.isFinite(Number(saved.grainAmount)) ? Math.max(0, Math.min(2, Number(saved.grainAmount))) : 1.0;
      state.halationAmount = Number.isFinite(Number(saved.halationAmount)) ? Math.max(0, Math.min(2, Number(saved.halationAmount))) : 1.0;

      state.dateBack = !!saved.dateBack;
      state.dateStyle = Number(saved.dateStyle || 0);
      state.dateText = typeof saved.dateText === "string" ? saved.dateText : "";
      const base=defaultGrading();
      const savedGrade=JSON.parse(JSON.stringify(saved.grading || {}));
      // Older catalogs can omit channels or store only their edited bands.
      for(const [key,v] of Object.entries(base)) {
        if(!(key in savedGrade))continue;
        const val=savedGrade[key];
        if(key==="masks")base.masks=restoreMasks(val);
        else if(key==="muted")base[key]=Array.isArray(val)?val.filter(x=>typeof x==="string"):[];
        else if(key==="enabled")base[key]=!!val;
        else if(key.startsWith("curve")) {
          if(Array.isArray(val)&&val.length>=2&&val.every(p=>Array.isArray(p)&&p.length===2&&p.every(Number.isFinite)))
            base[key]=val;
        } else if(Array.isArray(v)) {
          if(Array.isArray(val))base[key]=v.map((n,i)=>Number.isFinite(val[i])?val[i]:n);
        } else if(Number.isFinite(val))base[key]=val;
      }
      state.grading=base;
    }

    slExp.value = String(state.userExposureEv);
    slWarm.value = String(state.userWarmth);
    slPrint.value = String(state.printExposureEv);
    document.getElementById("val-exposure").textContent = `${state.userExposureEv >= 0 ? "+" : ""}${state.userExposureEv.toFixed(2)} EV`;
    document.getElementById("val-warmth").textContent = `${state.userWarmth >= 0 ? "+" : ""}${state.userWarmth.toFixed(2)}`;
    document.getElementById("val-print-ev").textContent = `${state.printExposureEv >= 0 ? "+" : ""}${state.printExposureEv.toFixed(2)} EV`;
    document.getElementById("val-format").textContent = `${state.formatMm} mm`;
    const pn = Math.round(state.pushStops);
    document.getElementById("val-push").textContent = pn === 0 ? "标准 0" : (pn > 0 ? `迫冲 +${pn}` : `降冲 ${pn}`);

    const setTab = (id, val) => {
      const el = document.getElementById(id);
      el.querySelectorAll(".glass-tab-item").forEach((b) => b.classList.toggle("active", b.dataset.val === String(val)));
    };
    syncOutputUI();
    setTab("tabs-format", state.formatMm);
    setTab("tabs-push", pn);
    document.getElementById("sw-grain").classList.toggle("on", state.enableGrain);
    document.getElementById("sw-grain").setAttribute("aria-checked", String(state.enableGrain));
    syncOpticsSlidersUI();
    setLegacyMat(!!saved?.withMat);
    syncRawEntryUI();
    syncFramingUI();

    syncAllGradingUI();
    updateMatTypography();
    requestAnimationFrame(updateAllLenses);
  }

  // Active photo rating & favorite bar
  function syncActiveMetaUI() {
    document.querySelectorAll("#active-stars .star-btn").forEach((b) => {
      b.classList.toggle("lit", parseInt(b.dataset.star, 10) <= state.rating);
    });
    document.getElementById("btn-active-fav").classList.toggle("lit", !!state.favorite);
  }

  function ratePhoto(star, toggle) {
    if (deferPhotoAction(() => ratePhoto(star, toggle))) return;
    if (!state.photoId) return;
    state.rating = toggle && state.rating === star ? 0 : star;
    syncActiveMetaUI();
    postNative("updateMeta", { photoIds: [state.photoId], rating: state.rating });
  }

  document.getElementById("active-stars").addEventListener("click", (e) => {
    const btn = e.target.closest(".star-btn");
    if (btn) ratePhoto(Number(btn.dataset.star), true);
  });

  function toggleFavorite() {
    if (deferPhotoAction(toggleFavorite) || !state.photoId) return;
    state.favorite = !state.favorite;
    syncActiveMetaUI();
    postNative("updateMeta", { photoIds: [state.photoId], favorite: state.favorite });
  }
  document.getElementById("btn-active-fav").addEventListener("click", toggleFavorite);

  // ---------------------------------------------------------------------------
  // In-App Library Sidebar, Grid View, Filmstrip & Viewport Zoom (Modularized)
  // ---------------------------------------------------------------------------
  // Keep the old editor/selection authoritative until native decode finishes.
  // A late thumbnail must never replace an exact cached frame or a newer photo.
  const switchPreview = document.getElementById("switch-preview");
  let pendingPreview = null;
  let selectionSerial = 0;
  // A provisional image is visible before its saved edits, rating and export
  // source are available. Pending actions belong to this selection only.
  function deferPhotoAction(action) {
    if (!state.loadingPhotoId) return false;
    if (pendingPreview?.photoId === state.loadingPhotoId) {
      pendingPreview.actions.push(action);
    } else {
      showToast("请等待照片载入完成");
    }
    return true;
  }

  function clearSwitchPreview() {
    clearTimeout(pendingPreview?.timer);
    pendingPreview = null;
    switchPreview.hidden = true;
    switchPreview.replaceChildren();
  }

  function showSwitchPreview(request, url, exact) {
    const image = new Image();
    image.alt = "";
    image.onload = () => {
      if (pendingPreview !== request || request.exact) return;
      request.exact = exact;
      switchPreview.replaceChildren(image);
      switchPreview.hidden = false;
    };
    image.src = url;
  }

  function beginSwitchPreview(photoId) {
    if (!window.KomaBridge.isNative()) return;
    const repeating = !!pendingPreview;
    clearTimeout(pendingPreview?.timer);
    sendMetalCanvasSync(true);
    const request = pendingPreview = { photoId, selection: ++selectionSerial, exact: false, actions: [] };
    // Keyboard repeat can be faster than a single thumbnail request. Reuse
    // the decoded strip image without moving or resizing its DOM node.
    if (repeating) {
      const thumb = document.querySelector("#filmstrip-scroll .filmstrip-item.active img");
      if (thumb?.dataset.thumbId === photoId && thumb.complete && thumb.naturalWidth) {
        const canvas = document.createElement("canvas");
        canvas.width = thumb.naturalWidth;
        canvas.height = thumb.naturalHeight;
        const ctx = canvas.getContext("2d");
        if (ctx) {
          ctx.drawImage(thumb, 0, 0);
          switchPreview.replaceChildren(canvas);
          switchPreview.hidden = false;
          return request.selection;
        }
      }
      showSwitchPreview(request, thumbUrl(photoId), false);
      return request.selection;
    }
    // Let a finished frame win without a flash of the filmstrip thumbnail.
    request.timer = setTimeout(() => {
      if (pendingPreview === request && !request.exact)
        showSwitchPreview(request, thumbUrl(photoId), false);
    }, 45);
    return request.selection;
  }

  libraryUI = window.KomaLibraryUI.init({
    beginSwitchPreview,
    state, lib, postNative, showToast, textHTML, thumbUrl, getPrefetchIds,
    defaultEditForCurrentRecipe, serializeEdit, portableMount, sourceLabel,
    finishCurrentEdit, flushSaveEdit, rememberEdit, requestDevelop,
    applySavedEditToUI, updateAllLenses, glass,
    getGradeUI: () => gradeUI,
    getSetLightTableMode: () => setLightTableMode,
    getViewport: () => viewportZoom,
  });
  var {
    setLibraryOpen, setGridMode, queryLibNow, setScope, renderExifFacetSelects,
    clearAllFilters, renderSidebarLists, updateFilmstripActive, selectPhotoById,
    renderFilmstrip, renderLibraryGrid, getTargetPhotoIds, portableRecipe,
    doPasteEdit, doBatchExport,
  } = libraryUI;

  document.getElementById("btn-open").addEventListener("click", () => postNative("importFiles"));
  document.getElementById("dropzone").addEventListener("click", () => postNative("importFiles"));

  viewportZoom = window.KomaViewportZoom.init({
    state, lib, postNative, showToast, glass, hasMount,
    serializeEdit, applySavedEditToUI, requestDevelop, requestGrading, flushSaveEdit, rememberEdit,
    drawHistogram, drawCurveCanvas, updateAllLenses,
    getGradeUI: () => gradeUI,
    getPhotoUI: () => photoUI,
    getCompareKey: () => compareKey,
  });
  var {
    actualPixelZoom, applyZoomVisual, setZoomAt, resetZoom, toggleFitOrActual,
    syncSoftProofUI, sendMetalCanvasSync, scheduleMetalCanvasSync,
    applySplitVisual, syncSplitLeftTag, clearVariantCompareUI,
    startVariantCompare, renderVariantBar, setInspectorSize, resetInspectorSize,
  } = viewportZoom;

  function stepPhoto(delta) {
    if (lib.photos.length < 2) return;
    const curId = state.loadingPhotoId || state.photoId;
    const idx = lib.photos.findIndex((p) => p.id === curId);
    const nextIdx = (idx < 0) ? 0 : (idx + delta + lib.photos.length) % lib.photos.length;
    const next = lib.photos[nextIdx];
    if (next) selectPhotoById(next.id);
  }

  window.addEventListener("keydown", (e) => {
    if ((e.metaKey || e.ctrlKey) && !e.altKey && e.key.toLowerCase() === "z" && !typingText()) {
      e.preventDefault();
      historyStep(e.shiftKey ? 1 : -1);
      return;
    }
    if (e.key === "Escape" && state.diptychOpen) {
      e.preventDefault();
      closeDiptychModal();
      return;
    }
    if (e.key === "Escape" && state.catalogOpen) {
      e.preventDefault();
      closeCatalog();
      return;
    }
    if (e.key === "Escape" && state.pendingProposal) {
      e.preventDefault();
      rejectProposal("rejected");
      return;
    }
    if (document.activeElement && (document.activeElement.tagName === "INPUT" || document.activeElement.tagName === "SELECT" || document.activeElement.tagName === "TEXTAREA")) return;
    if (state.burstCompareOpen || state.diptychOpen) return;
    if ((e.key === "f" || e.key === "F") && !e.metaKey && !e.ctrlKey && !e.altKey) {
      e.preventDefault();
      if (state.catalogOpen) closeCatalog();
      else openCatalog();
      return;
    }
    if (state.catalogOpen) return;
    if ((e.metaKey || e.ctrlKey) && !e.altKey && !typingText()) {
      if (e.key === "=" || e.key === "+") { e.preventDefault(); setZoomAt(state.zoom * 1.35); return; }
      if (e.key === "-" || e.key === "_") { e.preventDefault(); setZoomAt(state.zoom / 1.35); return; }
      if (e.key === "0") { e.preventDefault(); resetZoom(); return; }
      if (e.key === "1") { e.preventDefault(); setZoomAt(actualPixelZoom()); return; }
    }
    if ((e.key === "z" || e.key === "Z") && !e.metaKey && !e.ctrlKey && !e.altKey && state.hasPhoto && !lib.gridMode && !lib.lightTableMode && state.inspectorTab !== "photo") {
      e.preventDefault();
      toggleFitOrActual(0.5, 0.5);
      return;
    }
    if (e.code === "Space" && e.target===filmSwitch)return;
    if (e.code === "Space" && state.hasPhoto && !state.spaceHeld && !lib.gridMode && !lib.lightTableMode && state.inspectorTab !== "photo") {
      e.preventDefault();
      state.spaceHeld = true;
      applySplitVisual();
    } else if (e.key === "ArrowRight" && !e.metaKey && !lib.gridMode && !lib.lightTableMode) {
      e.preventDefault();
      stepPhoto(1);
    } else if (e.key === "ArrowLeft" && !e.metaKey && !lib.gridMode && !lib.lightTableMode) {
      e.preventDefault();
      stepPhoto(-1);
    } else if ((e.key === "l" || e.key === "L") && !e.metaKey) {
      setLibraryOpen(!lib.sidebarOpen);
    } else if ((e.key === "g" || e.key === "G") && !e.metaKey) {
      setGridMode(!lib.gridMode);
    } else if ((e.key === "t" || e.key === "T") && !e.metaKey && !e.ctrlKey && !e.altKey) {
      setLightTableMode(!lib.lightTableMode);
    } else if (!e.metaKey && !e.ctrlKey && e.key >= "0" && e.key <= "5" && state.photoId) {
      const star = parseInt(e.key, 10);
      if (state.loadingPhotoId && !lib.gridMode) return ratePhoto(star, false);
      state.rating = star;
      syncActiveMetaUI();
      postNative("updateMeta", { photoIds: getTargetPhotoIds(), rating: star });
    }
  });
  window.addEventListener("keyup", (e) => {
    if (e.code === "Space" && state.spaceHeld) {
      state.spaceHeld = false;
      applySplitVisual();
    }
  });

  document.getElementById("btn-auto-meter").addEventListener("click", () => {
    state.rawGray = null;
    gradeUI.sync();
    state.userExposureEv = 0.0;
    slExp.value = "0";
    document.getElementById("val-exposure").textContent = "+0.00 EV";
    requestDevelop(true);
    showToast(`已锚定物理测光 (${state.autoEv >= 0 ? "+" : ""}${state.autoEv.toFixed(2)} EV)`);
  });

  let autoGradeBusy = false;
  const btnAutoGrade = document.getElementById("btn-auto-grade");
  btnAutoGrade?.addEventListener("click", () => {
    if (autoGradeBusy) return;
    if (!state.hasPhoto || state.loadingPhotoId) return showToast("请先打开一张照片");
    const intent = document.getElementById("ag-intent")?.value || "editorial_film";
    autoGradeBusy = true;
    btnAutoGrade.disabled = true;
    btnAutoGrade.classList.add("is-busy");
    showToast("正在 Metal GPU 上运行闭环自动定调…");
    postNative("autoGradeDesktop", { intent });
  });

  document.getElementById("btn-export-lut")?.addEventListener("click", () => {
    if (!state.hasPhoto) return showToast("请先打开一张照片");
    postNative("exportCubeLut", { edit: serializeEdit() });
  });

  document.getElementById("btn-reset").addEventListener("click", () => {
    state.renderVersion = CURRENT_RENDER_VERSION;
    state.rawGray = null;
    state.rawTemp = 0;
    state.rawTint = 0;
    state.rawHighlightMode = 0;
    state.outputMode = 0;
    state.scannerHead = "stock";
    state.formatMm = 36;
    state.enableGrain = true;
    state.dateBack = false;
    state.userExposureEv = 0;
    state.userWarmth = 0;
    state.printExposureEv = 0;
    state.pushStops = 0;
    state.grainAmount = 1.0;
    state.halationAmount = 1.0;
    syncRawEntryUI();
    gradeUI.sync();
    syncOutputUI();
    syncOpticsSlidersUI();
    syncFramingUI();
    const swg = document.getElementById("sw-grain");
    if (swg) { swg.classList.add("on"); swg.setAttribute("aria-checked", "true"); }
    slExp.value = "0";
    slWarm.value = "0";
    slPrint.value = "0";
    document.getElementById("val-exposure").textContent = "+0.00 EV";
    document.getElementById("val-warmth").textContent = "0.00";
    document.getElementById("val-print-ev").textContent = "+0.00 EV";
    document.getElementById("val-format").textContent = "36 mm";
    document.querySelectorAll("#tabs-format .glass-tab-item").forEach((b) => b.classList.toggle("active", b.dataset.val === "36"));
    const pushTabs = document.getElementById("tabs-push");
    pushTabs.querySelectorAll(".glass-tab-item").forEach((b) => b.classList.toggle("active", b.dataset.val === "0"));
    document.getElementById("val-push").textContent = "标准 0";
    updateMatTypography();
    updateAllLenses();
    requestDevelop(true);
    showToast("已复位暗房参数");
  });

  const btnExport = document.getElementById("btn-export");
  const exportLabel = document.getElementById("export-label");
  const exportIcon = document.getElementById("export-icon");
  const ICON_DL = `<svg viewBox="0 0 24 24" width="15" height="15" stroke="currentColor" fill="none" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3v12m0 0l-4-4m4 4l4-4M4 17v2a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-2"/></svg>`;
  const ICON_SPIN = `<svg viewBox="0 0 24 24" width="15" height="15" stroke="currentColor" fill="none" stroke-width="2.2" stroke-linecap="round"><path d="M12 3a9 9 0 1 0 9 9"/></svg>`;
  const ICON_OK = `<svg viewBox="0 0 24 24" width="15" height="15" stroke="currentColor" fill="none" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"><path class="glass-check-path" d="M5 13l4 4L19 7"/></svg>`;

  btnExport.addEventListener("click", () => {
    if (lib.gridMode && (lib.selectedIds.size > 1 || !lib.selectedIds.has(state.photoId))) {
      doBatchExport();
      return;
    }
    exportActivePhoto();
  });

  function exportActivePhoto() {
    if (state.loadingPhotoId) {
      if (pendingPreview?.photoId === state.loadingPhotoId) pendingPreview.exportRequested = true;
      else showToast("请等待照片载入完成");
      return;
    }
    if (!state.hasPhoto) {
      showToast("请先拖入或批量导入照片");
      return;
    }
    flushSaveEdit();
    const edit = serializeEdit();
    if (window.KomaBridge.isNative()) edit.photoId = state.photoId;
    postNative("exportFile", edit);
  }

  // ---------------------------------------------------------------------------
  // Native AI Proposal Review Loop (User-First: Stage -> Compare -> Accept / Copy / Reject)
  // ---------------------------------------------------------------------------
  const proposalBar = document.getElementById("ai-proposal-bar");
  const proposalTitleEl = document.getElementById("ai-proposal-title");
  const proposalMetaEl = document.getElementById("ai-proposal-meta");
  const proposalSummaryEl = document.getElementById("ai-proposal-summary");
  const btnProposalCompare = document.getElementById("btn-proposal-compare");
  const btnProposalAccept = document.getElementById("btn-proposal-accept");
  const btnProposalVariant = document.getElementById("btn-proposal-variant");
  const btnProposalReject = document.getElementById("btn-proposal-reject");

  state.pendingProposal = null;
  state.lastProposalDecision = null;
  let proposalSeq = 0;

  function summarizeProposalDeltas(base, next) {
    const parts = [];
    const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
    if (!next.filmDisabled && next.recipeId) {
      const cat = state.catalogById[next.recipeId];
      const name = cat ? (cat.display_name_en || cat.recipe_id) : next.recipeId;
      if (next.recipeId !== base.recipeId || base.filmDisabled) parts.push(name);
    } else if (next.filmDisabled && !base.filmDisabled) {
      parts.push(isEn ? "Original (No Film)" : "关闭胶片");
    }
    if ((next.outputMode ?? 0) !== (base.outputMode ?? 0)) {
      const modes = isEn ? ["Scanner", "RA-4 Glossy", "RA-4 Pearl", "RA-4 Matte"] : ["扫描仪", "RA-4 光面", "RA-4 绒面", "RA-4 哑光"];
      parts.push(modes[next.outputMode] || modes[0]);
    }
    const dEv = (next.userExposureEv || 0) - (base.userExposureEv || 0);
    if (Math.abs(dEv) >= 0.03) parts.push(`${isEn ? "Exp" : "曝光"} ${dEv > 0 ? "+" : ""}${dEv.toFixed(2)} EV`);
    const gN = next.grading || {}, gB = base.grading || {};
    const dGev = (gN.exposureEv || 0) - (gB.exposureEv || 0);
    if (Math.abs(dGev) >= 0.03 && Math.abs(dEv) < 0.03) parts.push(`${isEn ? "Tone" : "影调"} ${dGev > 0 ? "+" : ""}${dGev.toFixed(2)} EV`);
    const mDelta = (gN.masks?.length || 0) - (gB.masks?.length || 0);
    if (mDelta > 0) parts.push(`${isEn ? "Masks" : "蒙版"} +${mDelta}`);
    return parts.slice(0, 4).join(" · ");
  }

  function renderProposalBar() {
    if (!proposalBar) return;
    const p = state.pendingProposal;
    if (!p || p.photoId !== state.photoId || !state.hasPhoto || lib.gridMode) {
      proposalBar.hidden = true;
      return;
    }
    const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
    if (proposalTitleEl) proposalTitleEl.textContent = p.title || (isEn ? "AI Grading Suggestion" : "AI 调色建议");
    if (proposalMetaEl) proposalMetaEl.textContent = p.meta || "";
    if (proposalSummaryEl) {
      proposalSummaryEl.textContent = p.summary || "";
      proposalSummaryEl.hidden = !p.summary;
    }
    if (btnProposalCompare) btnProposalCompare.classList.toggle("active", !!state.splitCompare);
    proposalBar.hidden = false;
  }

  function getProposalState() {
    const p = state.pendingProposal;
    return {
      pendingProposal: (p && p.photoId === state.photoId)
        ? { proposalId: p.id, title: p.title, summary: p.summary, meta: p.meta, status: "pending_review", splitCompare: !!state.splitCompare }
        : null,
      lastProposalDecision: state.lastProposalDecision
        ? { ...state.lastProposalDecision }
        : null,
    };
  }

  function clearProposalUIOnly(decision = null) {
    const p = state.pendingProposal;
    if (!p) return;
    if (decision) {
      state.lastProposalDecision = {
        proposalId: p.id, photoId: p.photoId, title: p.title, decision, decidedAt: Date.now(),
      };
    }
    state.pendingProposal = null;
    if (proposalBar) proposalBar.hidden = true;
  }

  function clearProposalForCommit() {
    const p = state.pendingProposal;
    if (!p) return;
    clearVariantCompareUI(true);
    state.splitCompare = !!p.prevSplitCompare;
    state.splitPos = p.prevSplitPos ?? 0.5;
    btnCompare?.classList.toggle("is-active", state.splitCompare);
    applySplitVisual();
    clearProposalUIOnly("superseded");
  }

  function stageProposal({ title, summary, nextEdit }) {
    const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
    const existing = (state.pendingProposal && state.pendingProposal.photoId === state.photoId) ? state.pendingProposal : null;
    const baselineEdit = existing
      ? existing.baselineEdit
      : JSON.parse(JSON.stringify(serializeEdit()));
    const prevSplitCompare = existing ? existing.prevSplitCompare : !!state.splitCompare;
    const prevSplitPos = existing ? existing.prevSplitPos : state.splitPos;
    if (existing) {
      state.lastProposalDecision = {
        proposalId: existing.id, photoId: existing.photoId, title: existing.title, decision: "superseded", decidedAt: Date.now(),
      };
    }
    const id = `prop-${++proposalSeq}`;
    const proposedEdit = JSON.parse(JSON.stringify(nextEdit));
    const cleanTitle = (title || "").trim() || (isEn ? "AI Grading Suggestion" : "AI 调色建议");
    const cleanSummary = (summary || "").trim();
    const meta = summarizeProposalDeltas(baselineEdit, proposedEdit);

    state.pendingProposal = {
      id, photoId: state.photoId, title: cleanTitle, summary: cleanSummary, meta,
      baselineEdit, proposedEdit, prevSplitCompare, prevSplitPos, createdAt: Date.now(),
    };

    gradeUI.leave(false);
    applySavedEditToUI(proposedEdit);
    requestDevelop(true, false);
    state.splitPos = 0.5;
    startVariantCompare({
      id: "__ai_proposal_base",
      name: isEn ? "Before AI" : "修改前",
      edit: baselineEdit,
    });
    renderProposalBar();
    return {
      proposalId: id, status: "pending_review", title: cleanTitle, summary: cleanSummary, meta, splitCompare: true,
    };
  }

  function toggleProposalCompare() {
    if (!state.pendingProposal) return;
    state.splitCompare = !state.splitCompare;
    btnCompare?.classList.toggle("is-active", state.splitCompare);
    applySplitVisual();
    renderProposalBar();
  }

  function acceptProposal() {
    const p = state.pendingProposal;
    if (!p || p.photoId !== state.photoId) return false;
    clearVariantCompareUI(true);
    state.splitCompare = !!p.prevSplitCompare;
    state.splitPos = p.prevSplitPos ?? 0.5;
    btnCompare?.classList.toggle("is-active", state.splitCompare);
    applySplitVisual();
    clearProposalUIOnly("accepted");
    scheduleSaveEdit();
    flushSaveEdit();
    showToast("已采纳 AI 调色方案 · ⌘Z 可撤销");
    return true;
  }

  function saveProposalAsVariant() {
    const p = state.pendingProposal;
    if (!p || p.photoId !== state.photoId) return false;
    const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
    clearVariantCompareUI(true);
    state.splitCompare = !!p.prevSplitCompare;
    state.splitPos = p.prevSplitPos ?? 0.5;
    btnCompare?.classList.toggle("is-active", state.splitCompare);
    applySplitVisual();
    const baseEdit = p.baselineEdit;
    const propEdit = p.proposedEdit;
    const varName = (p.title || (isEn ? "AI Proposal" : "AI 提案")).slice(0, 40);
    clearProposalUIOnly("saved_as_variant");
    rememberEdit(true);
    postNative("createVariant", {
      photoId: state.photoId,
      name: varName,
      primaryName: isEn ? "Primary" : "主方案",
      currentEdit: baseEdit,
      edit: propEdit,
    });
    return true;
  }

  function rejectProposal(reason = "rejected") {
    const p = state.pendingProposal;
    if (!p || p.photoId !== state.photoId) return false;
    const baseEdit = p.baselineEdit;
    clearVariantCompareUI(true);
    state.splitCompare = !!p.prevSplitCompare;
    state.splitPos = p.prevSplitPos ?? 0.5;
    btnCompare?.classList.toggle("is-active", state.splitCompare);
    clearProposalUIOnly(reason);
    gradeUI.leave(false);
    applySavedEditToUI(baseEdit);
    applySplitVisual();
    requestDevelop(true, false);
    if (reason === "rejected") showToast("已放弃 AI 提案，已恢复原编辑状态");
    return true;
  }

  btnProposalCompare?.addEventListener("click", () => toggleProposalCompare());
  btnProposalAccept?.addEventListener("click", () => acceptProposal());
  btnProposalVariant?.addEventListener("click", () => saveProposalAsVariant());
  btnProposalReject?.addEventListener("click", () => rejectProposal("rejected"));

  // ---------------------------------------------------------------------------
  // Public UI Automation Hooks & Native -> JS Callbacks
  // ---------------------------------------------------------------------------
  const editorAgent = window.KomaAgentBridge.create({
    state, lib, btnCompare, gradeUI, photoUI,
    getRevision: () => editRevision,
    getHistoryMeta: () => ({ canUndo: editIndex > 0, canRedo: editIndex + 1 < edits.length }),
    getActiveGesture: () => activeGesture,
    typingText, serializeEdit, defaultGrading, newMount,
    applyFilmSelection, supportsPortraScan, setGridMode, selectPhotoById,
    applySplitVisual, historyStep, flushSaveEdit, finishCurrentEdit, rememberEdit,
    applySavedEditToUI, requestDevelop, renderVariantBar,
    startVariantCompare, clearVariantCompareUI,
    stageProposal, getProposalState, clearProposalForCommit,
  });

  const btnLang = document.getElementById("btn-lang");
  if (btnLang && window.KomaI18n) {
    btnLang.addEventListener("click", () => {
      window.KomaI18n.toggle(true);
    });
    window.addEventListener("koma-lang-change", () => {
      syncUpgradeLabel();
      if (state.catalogOpen) renderCatalogGrid();
      renderVariantBar();
      renderProposalBar();
      updateAllLenses();
    });
  }

  window.ChromaUI = {
    saveBarrier() { flushSaveEdit(); return saves.barrier(); },
    hasPendingEdits: saves.pending,
    agent: editorAgent,
    getProposalState,
    acceptProposal,
    saveProposalAsVariant,
    rejectProposal,
    toggleProposalCompare,
    setLanguage(lang) { return window.KomaI18n ? window.KomaI18n.setLang(lang, true) : "zh"; },
    getLanguage() { return window.KomaI18n ? window.KomaI18n.lang : "zh"; },
    historyStep, flushSaveEdit,
    selectRecipe(id) { selectRecipeById(id, true); },
    openCatalog() { openCatalog(); },
    closeCatalog() { closeCatalog(); },
    selectPhoto(id) { selectPhotoById(id); },
    stepPhoto(delta) { stepPhoto(delta); },
    getLibraryPhotos() { return lib.photos.map((p) => ({ id: p.id, filename: p.filename, isRaw: p.isRaw })); },
    toggleLibrary() { setLibraryOpen(!lib.sidebarOpen); },
    openLibrary() { setLibraryOpen(true); },
    toggleGrid() { setGridMode(!lib.gridMode); },
    openGrid() { setGridMode(true); },
    openColorTab() {
      const btn = document.querySelector('#tabs-inspector-mode [data-val="color"]');
      if (btn) btn.click();
    },
    triggerExportLut() {
      if (!state.hasPhoto) return showToast("请先打开一张照片");
      postNative("exportCubeLut", { edit: serializeEdit() });
    },
    triggerWriteXmp() {
      const ids = lib.gridMode && lib.selectedIds.size > 0
        ? [...lib.selectedIds]
        : (state.photoId ? [state.photoId] : []);
      if (!ids.length) return showToast("请先选中或打开照片");
      postNative("writeXmpSidecars", { photoIds: ids });
    },
    demoGrading() {
      this.openColorTab();
      state.grading.temp = 0.22;
      state.grading.contrast = 0.24;
      state.grading.highlights = -0.30;
      state.grading.shadows = 0.35;
      state.grading.vibrance = 0.28;
      state.grading.vignetteAmount = -0.25;
      state.grading.curveLuma = [[0, 0.02], [0.25, 0.21], [0.75, 0.79], [1, 0.98]];
      state.grading.wheelShadows = [-0.22, 0.14, 0];
      syncAllGradingUI();
      requestGrading();
    },
  };

  window.ChromaNative = {
    onSaveStatus: saves.acknowledge,
    onGradeSample: gradeUI.sample,
    onSelection: gradeUI.selection,
    onGradePresets: gradeUI.presets,
    onReferenceAnalyzed: gradeUI.onReferenceAnalyzed,
    onDiptychPreview(info) {
      const loading = document.getElementById("diptych-loading");
      const img = document.getElementById("diptych-preview-img");
      if (!info || !info.ok || !info.dataUrl) {
        if (loading) { loading.hidden = false; loading.textContent = info?.message || "双联预览生成失败"; }
        if (img) img.hidden = true;
        return;
      }
      if (img) { img.src = info.dataUrl; img.hidden = false; }
      if (loading) loading.hidden = true;
    },
    onImportedPresets(info) {
      gradeUI.presets({list:info.gradePresets});
      presets=info.mountPresets;
      updatePresets();
      showToast("已导入旧版预设");
    },
    onLanguageChanged(info) {
      if (info && info.lang && window.KomaI18n) {
        window.KomaI18n.setLang(info.lang, false);
      }
    },
    onDeviceReady(info) {
      const device = `${info.gpu} · ${info.backend || "Metal 3"}`;
      document.getElementById("gpu-badge").title = device;
      document.getElementById("gpu-badge-text").textContent = deviceLabel(device, info.gpu);
    },
    onLibraryReset() {
      clearSwitchPreview();
      finishCurrentEdit();
      state.photoId = state.loadingPhotoId = state.fileName = "";
      state.hasPhoto = false;
      state.variants = [];
      state.activeVariantId = "";
      lib.selectedIds.clear();
      resetZoom();
      clearVariantCompareUI(false);
      renderVariantBar();
      document.getElementById("photo-title").textContent = "";
      document.getElementById("dropzone").style.display = "";
      document.getElementById("photo-stage").classList.remove("visible");
      document.getElementById("film-photo").removeAttribute("src");
      origImg.removeAttribute("src");
      drawHistogram(null);
    },
    onRestoreEdit(info) {
      if (!info?.edit || info.photoId !== state.photoId) return;
      finishCurrentEdit();
      applySavedEditToUI(info.edit);
      requestDevelop(true);
      flushSaveEdit();
    },
    onEngineReady(info) {
      if (info && info.lang && window.KomaI18n) {
        window.KomaI18n.setLang(info.lang, false);
      }
      state.metalCanvasEnabled = !!info.metalCanvas;
      if (info.burstMethod === "visual") {
        document.getElementById("btn-grid-cluster")?.setAttribute("title","按画面相似度分组，根据清晰度和曝光推荐照片");
      }
      const gamut = document.getElementById("soft-proof-select");
      if (gamut) {
        const nativeSRGB = info.displaySpace === "sRGB";
        gamut.querySelector('[value="none"]').textContent = nativeSRGB ? "sRGB" : "Display P3";
        gamut.querySelector('[value="sRGB"]').hidden = nativeSRGB;
      }
      gradeUI.presets({list:info.gradePresets===undefined?[]:info.gradePresets});
      if(info.openColor)window.ChromaUI.openColorTab();
      const title=document.getElementById("catalog-title");
      title.textContent=info.catalogTitle || "主图库";
      title.title=title.textContent;
      presets = info.mountPresets || [];
      updatePresets();
      window.ChromaNative.onDeviceReady(info);
      syncSoftProofUI();
      if (info.manifest) {
        hydrateCatalog(info.manifest);
      } else {
        fetch(window.KomaBridge.url("__manifest"))
          .then((r) => (r.ok ? r.json() : null))
          .then((m) => { if (m) hydrateCatalog(m); })
          .catch(() => {});
      }
      requestAnimationFrame(() => {
        updateAllLenses();
        drawHistogram(null);
        drawCurveCanvas();
        gradeUI.sync();
      });
    },
    onPreviewHDReady(info) {
      if (!info || info.photoId !== state.photoId || !state.hdPreviewPending ||
          info.requestId !== state.hdPreviewRequestId) return;
      state.hdPreviewPending = false;
      if (!info.ready) return;
      state.hdPreviewReady = true;
      if (info.originalVersion && !state.variantCompareId) {
        compareKey = info.originalVersion;
        if (state.splitCompare || state.spaceHeld) origImg.src = window.KomaBridge.url("__original", { v: info.originalVersion });
      }
      if (zoomHdBadge) zoomHdBadge.hidden = !(state.zoom > 1.001);
      // A higher-resolution preview must not mark an untouched photo as edited.
      if (info.originalVersion) requestDevelop(true, false);
    },
    onMetalCanvasState(info) {
      const active = !!(info && info.active);
      document.documentElement.classList.toggle("metal-canvas-active", active);
      document.body.classList.toggle("metal-canvas-active", active);
    },
    onVariantsUpdated(info) {
      if (!info || info.photoId !== state.photoId) return;
      state.variants = Array.isArray(info.variants) ? info.variants : [];
      if (info.activeVariantId) {
        state.activeVariantId = info.activeVariantId;
        const v = state.variants.find((x) => x.id === state.activeVariantId);
        if (v) showToast(`已创建虚拟副本「${v.name}」`);
      } else if (info.deletedId && state.activeVariantId === info.deletedId) {
        const fallback = state.variants[0];
        state.activeVariantId = fallback ? fallback.id : "";
        if (fallback) {
          applySavedEditToUI(fallback.edit || {});
          rememberEdit(true);
          requestDevelop(true);
          flushSaveEdit();
        }
      }
      renderVariantBar();
    },
    onVariantCompareReady(info) {
      if (!info || (info.photoId && info.photoId !== state.photoId)) return;
      if (info.active) {
        state.variantCompareId = info.variantId || state.variantCompareId;
        state.variantCompareLabel = info.label || state.variantCompareLabel;
        state.variantCompareVersion = info.version || Date.now();
        origImg.src = window.KomaBridge.url("__variant_compare", { v: state.variantCompareVersion });
        applySplitVisual();
        renderVariantBar();
      } else {
        clearVariantCompareUI(false);
        applySplitVisual();
        renderVariantBar();
      }
    },
    onImportProgress(info) {
      if (info.state === "scanning") {
        showToast("正在扫描并建立 App 内目录…");
      } else if (info.state === "done") {
        if (info.firstPhotoId) state.loadingPhotoId = info.firstPhotoId;
        const n = info.importedCount || 0;
        if (n > 1) {
          showToast(`已批量导入 ${n} 张照片到目录`);
          setLibraryOpen(true);
        } else if (n === 1) {
          showToast("已导入 1 张照片到目录");
        } else {
          showToast("未发现支持的照片格式");
        }
      }
    },
    onLibraryData(snap) {
      if (snap.openingPhotoId) state.loadingPhotoId=snap.openingPhotoId;
      lib.counts = snap.counts || lib.counts;
      lib.folders = snap.folders || [];
      lib.albums = snap.albums || [];
      const anchor = lib.photos[lib.lastClickedIdx]?.id;
      lib.photos = snap.photos || [];
      document.getElementById("cnt-offline").textContent=lib.filter.scope==="missing" ? String(lib.photos.length) : "查找";
      lib.lastClickedIdx = anchor ? lib.photos.findIndex(p => p.id === anchor) : -1;
      const visible = new Set(lib.photos.map(p => p.id));
      for (const id of lib.selectedIds) if (!visible.has(id)) lib.selectedIds.delete(id);
      renderSidebarLists();
      renderExifFacetSelects(snap.facets);
      renderFilmstrip();
      if (lib.gridMode) renderLibraryGrid();
      if (lib.lightTableMode) renderLightTable();
      if (lib.photos.length > 0 && !state.hasPhoto && !state.loadingPhotoId && !lib.gridMode) {
        const first = lib.photos.find(p=>p.exists!==false);
        if (first) selectPhotoById(first.id);
        else setGridMode(true);
      }
    },
    onThumbUpdated(info) {
      const pid = info && info.photoId;
      if (!pid) return;
      lib.thumbVersions[pid] = (lib.thumbVersions[pid] || 1) + 1;
      const nextUrl = thumbUrl(pid);
      document.querySelectorAll(`img[data-thumb-id="${CSS.escape(pid)}"]`).forEach((img) => {
        img.src = nextUrl;
      });
    },
    onSwitchPreview(info) {
      if (pendingPreview?.selection === info.selection && pendingPreview?.photoId === info.photoId &&
          state.loadingPhotoId === info.photoId)
        showSwitchPreview(pendingPreview, window.KomaBridge.url("__switch", { v: info.version }), true);
    },
    onPhotoLoaded(info) {
      // An A → B → A jump can have two callbacks with the same photo ID.
      if (info.selection && pendingPreview?.selection !== info.selection) return;
      if (pendingPreview && pendingPreview.photoId !== info.photoId) {
        if (state.loadingPhotoId === pendingPreview.photoId) return;
        clearSwitchPreview();
      }
      autoGradeBusy = false;
      if (btnAutoGrade) { btnAutoGrade.disabled = false; btnAutoGrade.classList.remove("is-busy"); }
      gradeUI.leave(false);
      gradeUI.resetPhoto();
      finishCurrentEdit();
      state.hasPhoto = true;
      state.loadingPhotoId = "";
      state.photoId = info.photoId || "";
      state.photoWidth=info.origWidth||1;state.photoHeight=info.origHeight||1;
      state.sourceWidth=info.sourceWidth||state.photoWidth;
      state.sourceHeight=info.sourceHeight||state.photoHeight;
      compareKey=info.version;
      state.fileName = info.fileName || "";
      state.isRaw = !!info.isRaw;
      state.isJpeg = info.isJpeg ?? /\.jpe?g$/i.test(state.fileName);
      state.autoEv = info.autoEv || 0;
      state.rating = info.rating || 0;
      state.favorite = !!info.favorite;
      state.metadata = info.metadata || {};
      mountNode("grid").style.setProperty("--mount-photo", `url("${window.KomaBridge.url("__original", { v: info.version })}")`);
      state.extractedDate = info.extractedDate || "";
      if (state.photoId && !lib.selectedIds.has(state.photoId) && lib.photos.some(p => p.id === state.photoId)) {
        lib.selectedIds = new Set([state.photoId]);
      }

      const pt = document.getElementById("photo-title");
      pt.textContent = `${info.fileName} · ${info.origWidth}×${info.origHeight}`;
      pt.title = pt.textContent;
      document.getElementById("dropzone").style.display = "none";
      document.getElementById("photo-stage").classList.add("visible");
      state.hdPreviewReady = false;
      state.hdPreviewPending = false;
      if (zoomHdBadge) zoomHdBadge.hidden = true;
      resetZoom();
      clearProposalUIOnly("cancelled");
      clearVariantCompareUI(false);
      state.variants = Array.isArray(info.variants) ? info.variants : [];
      state.activeVariantId = "";
      if (typeof info.activeVariantId === "string") {
        if (state.variants.some(v => v.id === info.activeVariantId)) state.activeVariantId = info.activeVariantId;
      } else if (state.variants.length) {
        // Legacy catalogs have no explicit variant pointer. Only infer a unique match.
        const canonical = obj => JSON.stringify(obj, (_, v) => v && typeof v === "object" && !Array.isArray(v)
          ? Object.fromEntries(Object.keys(v).sort().map(k => [k, v[k]])) : v);
        const saved = canonical(info.savedEdit || info.effectiveEdit || {});
        const matches = state.variants.filter(v => canonical(v.edit || {}) === saved);
        if (matches.length === 1) state.activeVariantId = matches[0].id;
      }
      renderVariantBar();
      if (window.KomaBridge.isNative()) origImg.removeAttribute("src");
      else origImg.src = window.KomaBridge.url("__original", { v: info.version });
      syncActiveMetaUI();
      applySavedEditToUI(info.effectiveEdit || info.savedEdit);
      savedCorrections=JSON.stringify(window.KomaGeometry.serialized(state.corrections));
      rememberEdit(true);
      if (pendingMountPhoto && pendingMountPhoto === state.photoId && state.inspectorTab === "mount")
        toggleMount();
      pendingMountPhoto = "";
      updateFilmstripActive(state.photoId);
      syncSoftProofUI();
      scheduleMetalCanvasSync();
      glass.wake();
      if (!info.skipAutoDevelop) {
        requestDevelop(true, false);
      }
      const request = pendingPreview;
      if (request && request.photoId === state.photoId) {
        for (const action of request.actions.splice(0)) action();
        if (request.exportRequested) {
          request.exportRequested = false;
          exportActivePhoto();
        }
      }
    },
    onFrameRendered(info) {
      if (info.photoId && info.photoId !== state.photoId) return;
      if (pendingPreview && state.loadingPhotoId) return;
      const expectedView=photoUI.view()||gradeUI.view();
      const mismatched=(info.gradeView||0)!==expectedView;
      if (mismatched) {
        requestGrading(false);
        if(info.stage==="grading")return;
      }
      if (Number.isFinite(info.autoEv)) state.autoEv = info.autoEv;
      const switchMs = state.lastSelectTs > 0 ? Math.max(0, performance.now() - state.lastSelectTs) : 0;
      if (info.stage === "cached" || info.stage === "develop") {
        window.__lastSwitchPerf = {
          photoId: info.photoId || state.photoId,
          fileName: state.fileName,
          stage: info.stage,
          switchMs: Number(switchMs.toFixed(1)),
          decodeMs: Number((info.decodeMs || 0).toFixed(1)),
          developMs: Number((info.developMs || 0).toFixed(1)),
          darkroomMs: Number((info.darkroomMs || 0).toFixed(1)),
          gradingMs: Number((info.gradingMs || 0).toFixed(1)),
          version: info.version,
        };
        state.lastSelectTs = 0;
      }
      if (mismatched&&expectedView===64)return;
      const pictureKey=info.originalVersion??info.version;
      if (pictureKey!==compareKey && !state.variantCompareId && (!window.KomaBridge.isNative() || state.splitCompare || state.spaceHeld)) origImg.src = window.KomaBridge.url("__original", { v: pictureKey });
      compareKey=pictureKey;

      if (info.frameInset && typeof info.frameInset === "object") {
        state.frameInset = info.frameInset;
      } else {
        state.frameInset = { top: 0, right: 0, bottom: 0, left: 0 };
      }
      const filmImg = document.getElementById("film-photo");
      const request = pendingPreview;
      const finishSwitch = () => {
        if (request && pendingPreview === request && info.photoId === request.photoId) {
          clearSwitchPreview();
          scheduleMetalCanvasSync();
        }
      };
      filmImg.onerror = finishSwitch;
      filmImg.onload = () => {
        finishSwitch();
        glass.updateBackdropImage(filmImg);
        photoUI.rendered();
        applySplitVisual();
      };
      filmImg.src = window.KomaBridge.url("__frame", { v: info.version });
      if (info.histogram && info.gradeView!==4) drawHistogram(info.histogram);

      const badge = document.getElementById("gpu-badge-text");
      const lat = document.getElementById("latency-readout");
      const en = !!(window.KomaI18n && window.KomaI18n.lang === "en");
      if (state.inspectorTab==="photo") {
        badge.textContent = en ? `${info.gpu} · Geometry` : `${info.gpu} · 修整预览`;
        lat.textContent = expectedView===64 ? (en ? "Framing" : "取景中") : (en ? "Preview" : "成片预览");
      } else if (info.stage === "cached") {
        const ms = Math.max(switchMs, info.darkroomMs || 0.5);
        badge.textContent = en ? `${info.gpu} · Cached · ${ms.toFixed(1)} ms` : `${info.gpu} · 秒切缓存 · ${ms.toFixed(1)} ms`;
        lat.textContent = en ? `Cached · ${ms.toFixed(1)} ms` : `帧缓存 · ${ms.toFixed(1)} ms`;
      } else if (info.stage === "grading") {
        const ms = Math.max(info.gradingMs || 0.5, 0.2);
        const fps = Math.round(1000 / ms);
        badge.textContent = en ? `${info.gpu} · Grade ${ms.toFixed(1)} ms (${fps} fps)` : `${info.gpu} · 微调 ${ms.toFixed(1)} ms (${fps} fps)`;
        lat.textContent = en ? `Grade · ${ms.toFixed(1)} ms` : `微调缓存 · ${ms.toFixed(1)} ms`;
      } else if (info.stage === "darkroom") {
        const ms = (info.darkroomMs || 0) + (info.gradingMs || 0);
        const fps = Math.round(1000 / Math.max(ms, 0.5));
        badge.textContent = en ? `${info.gpu} · Print ${ms.toFixed(1)} ms (${fps} fps)` : `${info.gpu} · 暗房 ${ms.toFixed(1)} ms (${fps} fps)`;
        lat.textContent = en ? `Negative · ${ms.toFixed(1)} ms` : `底片缓存 · ${ms.toFixed(1)} ms`;
      } else {
        const dec = info.decodeMs || 0;
        const decTag = dec > 1
          ? (en ? ` · Decode ${dec.toFixed(0)} ms` : ` · 解码 ${dec.toFixed(0)} ms`)
          : (en ? " · Prefetched" : " · 预载命中");
        const source = state.filmDisabled ? (en ? "Original" : "原片") : (en ? "Dev" : "显影");
        badge.textContent = `${info.gpu}${decTag} · ${source} ${(info.developMs || 0).toFixed(0)} ms`;
        lat.textContent = state.filmDisabled
          ? (en ? `Grade ${(info.gradingMs || 0).toFixed(1)} ms` : `微调 ${(info.gradingMs || 0).toFixed(1)} ms`)
          : (en ? `Print ${(info.darkroomMs || 0).toFixed(1)} ms` : `暗房 ${(info.darkroomMs || 0).toFixed(1)} ms`);
      }
      const badgeHost = document.getElementById("gpu-badge");
      if (badgeHost && badge) {
        badgeHost.title = badge.textContent;
        badge.textContent = deviceLabel(badgeHost.title, info.gpu);
      }
    },
    onExportState(info) {
      btnExport.dataset.state = info.state;
      if (info.state === "working") {
        exportIcon.innerHTML = ICON_SPIN;
        swapGlassText(exportLabel, "显影导出中…");
      } else if (info.state === "done") {
        exportIcon.innerHTML = ICON_OK;
        swapGlassText(exportLabel, "已导出 ✓");
        showToast(`导出完成：${info.fileName}`);
        setTimeout(() => {
          btnExport.dataset.state = "idle";
          exportIcon.innerHTML = ICON_DL;
          swapGlassText(exportLabel, "导出成片");
        }, 2000);
      } else {
        exportIcon.innerHTML = ICON_DL;
        swapGlassText(exportLabel, "导出成片");
        if (info.error) showToast(`导出失败：${info.error}`);
      }
    },
    onBatchExportProgress(info) {
      const pill = document.getElementById("batch-progress-pill");
      const txt = document.getElementById("batch-progress-text");
      const bar = document.getElementById("batch-bar-fill");
      if (info.state === "working") {
        pill.classList.add("visible");
        const pct = info.total > 0 ? Math.round((info.done / info.total) * 100) : 0;
        bar.style.width = `${pct}%`;
        txt.textContent = `批量导出 ${info.done}/${info.total} · ${info.fileName || ""}`;
      } else {
        pill.classList.remove("visible");
        const summary = [info.state === "paused" ? "批量导出已暂停" : info.state === "cancelled" ? "已取消" : "批量导出结束", `已保存 ${info.done}/${info.total} 张`];
        if (info.numbered) summary.push(`${info.numbered} 张已自动改名`);
        if (info.failed) summary.push(`${info.failed} 张失败`);
        if (info.remaining) summary.push(`${info.remaining} 张未处理`);
        showToast(summary.join(" · "));
      }
    },
    onDragHover(active) {
      document.getElementById("drag-veil").classList.toggle("visible", !!active);
    },
    onAutoGradeResult(res) {
      autoGradeBusy = false;
      if (btnAutoGrade) {
        btnAutoGrade.disabled = false;
        btnAutoGrade.classList.remove("is-busy");
      }
      if (!res?.ok || !res.edit) {
        showToast(res?.message || "闭环自动定调未能完成");
        return;
      }
      if (res.photoId && res.photoId !== state.photoId) return;
      finishCurrentEdit();
      applyUnifiedLook(res.edit, null);
      flushSaveEdit();
      const lbl = res.intentLabel || res.intent || "自动定调";
      showToast(`AI 闭环定调「${lbl}」：${res.initialScore} → ${res.finalScore}（${res.iterations} 轮收敛）· ⌘Z 撤销`);
    },
    onBurstClusterResult(res) {
      compareGrid?.onClusterResult(res);
    },
    onToast(info) {
      showToast(typeof info === "string" ? info : (info?.message || ""));
    },
    onLoadFailed(info) {
      if (info.selection && pendingPreview?.selection !== info.selection) return;
      if (pendingPreview && pendingPreview.photoId !== info.id) return;
      if (pendingPreview?.photoId === info.id) {
        clearSwitchPreview();
        lib.selectedIds = new Set(state.photoId ? [state.photoId] : []);
        updateFilmstripActive(state.photoId);
        scheduleMetalCanvasSync();
      }
      if (pendingMountPhoto===info.id) pendingMountPhoto="";
      if (state.loadingPhotoId===info.id) state.loadingPhotoId="";
      document.getElementById("latency-readout").textContent="载入失败";
      showToast(info.message);
    },
    onError(msg) {
      if (msg?.photoId && msg.photoId !== state.photoId) return;
      if (pendingPreview && !state.loadingPhotoId) clearSwitchPreview();
      showToast(typeof msg === "string" ? msg : (msg?.message || "发生错误"));
    },
  };

  // ---------------------------------------------------------------------------
  // RAW Linear WB / Highlight Controls, External Catalog, Light Table & Diptych
  // ---------------------------------------------------------------------------
  var studioTools = window.KomaStudioTools.init({
    state, lib, glass,
    postNative, showToast, textHTML, thumbUrl, positionLens,
    requestDevelop, flushSaveEdit, gradeUI, resetZoom, setGridMode,
    syncSoftProofUI, renderVariantBar, scheduleMetalCanvasSync, selectPhotoById,
  });
  var compareGrid = window.KomaCompareGrid.init({
    state, lib, postNative, showToast, textHTML,
    setGridMode, selectPhotoById, syncSoftProofUI, scheduleMetalCanvasSync, syncActiveMetaUI,
    onLibraryMutated: () => { renderLibraryGrid(); renderFilmstrip(); },
  });
  for (const swId of ["sw-grain", "sw-date-back"]) {
    document.getElementById(swId)?.addEventListener("keydown", (e) => {
      if (e.key === " " || e.key === "Enter") { e.preventDefault(); e.currentTarget.click(); }
    });
  }
  window.ChromaUI.compareGrid = compareGrid;
  window.ChromaUI.clearAllFilters = clearAllFilters;
  window.ChromaUI.setInspectorSize = setInspectorSize;
  window.ChromaUI.resetInspectorSize = resetInspectorSize;
  function syncRawEntryUI() { studioTools?.syncRawEntryUI(); }
  function renderLightTable(resetPositions = false) { studioTools?.renderLightTable(resetPositions); }
  function setLightTableMode(on) { studioTools?.setLightTableMode(on); }
  function openDiptychModal(explicitIds = null) { studioTools?.openDiptychModal(explicitIds); }
  function closeDiptychModal() { studioTools?.closeDiptychModal(); }

  window.addEventListener("resize", () => requestAnimationFrame(() => {
    updateAllLenses();
    scheduleMetalCanvasSync();
  }));
  window.addEventListener("DOMContentLoaded", () => {
    setTimeout(updateAllLenses, 60);
    postNative("ready");
  });
})();
