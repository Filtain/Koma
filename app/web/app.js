/**
 * ChromaFilm Liquid Glass Darkroom, Library & Color Grading Controller
 * Bridges macOS AppKit + SQLite Library + Apple Silicon Metal 3 (Stage A/B/C/D).
 */

(() => {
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

  const CURRENT_RENDER_VERSION = 8;
  const CURATED_FILM_IDS = new Set([
    "gold200_vintage",
    "portra400_documentary",
    "pro400h_airy",
    "cinestill800t_cinema",
    "velvia50_slide",
    "trix400_bw",
  ]);
  // The catalog chooses one look per film. Only replay saved variants on existing edits.
  const stockVariant = id => state.catalogById[id]?.stockCalibration || "original";
  const savedVariants = new Map([
    ["portra400_documentary", ["statusM1"]],
    ["gold200_vintage", ["statusM1"]],
    ["ektar100_vivid", ["statusM1"]],
    ["pro400h_airy", ["statusM1", "rms2"]],
    ["acros100ii_bw", ["monoM1", "rms2"]],
    ["cinestill800t_cinema", ["night1"]],
  ]);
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
    recipeId: "portra400_documentary",
    stockCalibration: "statusM1",
    scannerHead: "stock",
    filmCode: "KODAK PORTRA 400",
    filmMood: "人文纪实感",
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
    return `chromafilm://app/__thumb?id=${encodeURIComponent(photoId)}&v=${v}`;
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

  const FEATURED_FALLBACK = [
    {
      id: "gold200_vintage",
      name_zh: "柯达 Gold 200",
      name_en: "Kodak Gold 200",
      code: "KODAK GOLD 200",
      brand: "Kodak",
      iso: 200,
      process: "C-41",
      category: "color_neg",
      mood: "复古生活感",
      tagline: "经典温润金琥珀调，日常抓拍与复古生活氛围",
      featured: true,
      is_positive: false,
      is_bw: false,
      accent: "#f0b24a",
      swatch: ["#f3bd53", "#c9682f"],
    },
    {
      id: "pro400h_airy",
      name_zh: "富士 PRO 400H",
      name_en: "Fujifilm PRO 400H",
      code: "FUJI PRO 400H",
      brand: "Fujifilm",
      iso: 400,
      process: "C-41",
      category: "color_neg",
      mood: "日系清新感",
      tagline: "清透粉青高光与通透肤色，日系空气感人像",
      featured: true,
      is_positive: false,
      is_bw: false,
      accent: "#63d2c6",
      swatch: ["#86e6da", "#3fa29c"],
    },
    {
      id: "portra400_documentary",
      default_calibration: "statusM1",
      name_zh: "柯达 Portra 400",
      name_en: "Kodak Portra 400",
      code: "KODAK PORTRA 400",
      brand: "Kodak",
      iso: 400,
      process: "C-41",
      category: "color_neg",
      mood: "人文纪实感",
      tagline: "极宽容度与自然柔和肤色，中画幅纪实标杆",
      featured: true,
      is_positive: false,
      is_bw: false,
      accent: "#e28670",
      swatch: ["#e7a089", "#b5685a"],
    },
    {
      id: "cinestill800t_cinema",
      name_zh: "CineStill 800T",
      name_en: "CineStill 800T",
      code: "CINESTILL 800T",
      brand: "CineStill",
      iso: 800,
      process: "ECN-2/C-41",
      category: "cinema",
      mood: "电影夜景",
      tagline: "钨丝灯蓝青暗部与去防晕层炽红霓虹光晕",
      featured: true,
      is_positive: false,
      is_bw: false,
      accent: "#679bf5",
      swatch: ["#3c6dd8", "#e84e3c"],
    },
    {
      id: "velvia50_slide",
      name_zh: "富士 Velvia 50",
      name_en: "Fujichrome Velvia 50",
      code: "FUJI VELVIA 50",
      brand: "Fujifilm",
      iso: 50,
      process: "E-6",
      category: "slide",
      mood: "浓郁反转",
      tagline: "极高饱和度与立体微反差，风光与浓郁色彩典范",
      featured: true,
      is_positive: true,
      is_bw: false,
      accent: "#d95d8f",
      swatch: ["#ec5f92", "#2f9e66"],
    },
    {
      id: "trix400_bw",
      name_zh: "柯达 Tri-X 400",
      name_en: "Kodak Tri-X 400",
      code: "KODAK TRI-X 400",
      brand: "Kodak",
      iso: 400,
      process: "B&W",
      category: "bw",
      mood: "经典黑白",
      tagline: "经典纪实银盐质感，硬朗反差与富有层次的颗粒",
      featured: true,
      is_positive: false,
      is_bw: true,
      accent: "#c8ccd4",
      swatch: ["#eceef2", "#191b20"],
    },
  ];

  const glass = new window.LiquidGlassRenderer(document.getElementById("liquid-glass-gl"));

  function postNative(action, payload = {}) {
    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.chromafilm) {
      window.webkit.messageHandlers.chromafilm.postMessage({ action, ...payload });
    }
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

  let toastTimer = null;
  function showToast(msg) {
    const el = document.getElementById("glass-toast");
    el.textContent = msg;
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
    lens.style.transform = `translateX(${aRect.left - cRect.left - pad}px)`;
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
    if (!state.hasPhoto || state.loadingPhotoId || state.catalogOpen || lib.gridMode) return;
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

  let saveEditTimer = null;
  let savedCorrections="";
  function scheduleSaveEdit(record = true) {
    if (!state.hasPhoto || !state.photoId) return;
    if (record) rememberEdit();
    clearTimeout(saveEditTimer);
    saveEditTimer = setTimeout(flushSaveEdit, 550);
  }

  // Save before switching photos or letting a batch operation read the library.
  function flushSaveEdit() {
    if (saveEditTimer === null) return;
    clearTimeout(saveEditTimer);
    saveEditTimer = null;
    const edit=serializeEdit(), key=JSON.stringify(edit.corrections||{});
    if (state.activeVariantId) {
      const av = state.variants.find((x) => x.id === state.activeVariantId);
      if (av) av.edit = edit;
    }
    postNative("saveEdit", { photoId: state.photoId, variantId: state.activeVariantId || "", edit, refreshThumbnail:key!==savedCorrections });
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
    if (!state.hasPhoto) return;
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
    if (!state.hasPhoto || state.filmDisabled) return;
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
    if (!state.hasPhoto) return;
    scheduleSaveEdit();
    if (frameRaf) return;
    frameRaf = requestAnimationFrame(() => {
      frameRaf = null;
      postNative("framing", { renderVersion: state.renderVersion, edit: serializeEdit() });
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
  // Real-Time GPU 4-Channel Color Histogram Renderer
  // ---------------------------------------------------------------------------

  const histCanvas = document.getElementById("hist-canvas");
  const histCtx = histCanvas.getContext("2d");

  function drawHistogram(hist) {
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

    // 5-zone vertical grid lines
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

    // Additive screen blending for authentic R/G/B overlapping histogram colors
    ctx.globalCompositeOperation = "screen";
    drawFill(hist.r, "rgba(239, 78, 78, 0.72)");
    drawFill(hist.g, "rgba(68, 214, 118, 0.68)");
    drawFill(hist.b, "rgba(76, 146, 255, 0.75)");

    // Crisp Luma outline on top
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

  // ---------------------------------------------------------------------------
  // Interactive Monotonic Tone Curve Editor (Fritsch-Carlson Spline)
  // ---------------------------------------------------------------------------

  function applyUnifiedLook(lookEdit, label) {
    if (!state.hasPhoto || state.loadingPhotoId || !lookEdit) return;
    if (lookEdit.recipeId) {
      state.filmDisabled = !!lookEdit.filmDisabled;
      applyFilmSelection(state, lookEdit.recipeId, stockVariant(lookEdit.recipeId));
      selectRecipeById(lookEdit.recipeId, false);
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
    if (lookEdit.grading) {
      state.grading = { ...defaultGrading(), ...JSON.parse(JSON.stringify(lookEdit.grading)), enabled: true };
    }
    if (lookEdit.mount) {
      restoreMount({ mount: lookEdit.mount });
    }
    if (lookEdit.dateBack !== undefined) {
      state.dateBack = !!lookEdit.dateBack;
      if (lookEdit.dateStyle !== undefined) state.dateStyle = Number(lookEdit.dateStyle) || 0;
      const swd = document.getElementById("sw-date-back");
      if (swd) { swd.classList.toggle("on", state.dateBack); swd.setAttribute("aria-checked", String(state.dateBack)); }
      document.getElementById("date-back-options")?.classList.toggle("visible", state.dateBack);
    }
    syncFilmSource();
    syncOutputUI();
    syncMountUI();
    gradeUI.sync();
    updateMatTypography();
    requestDevelop(true);
    if (label) showToast(`已应用「${label}」 · ⌘Z 撤销`);
  }

  const gradeUI = window.KomaGrade({state,develop:()=>requestDevelop(true),defaults:defaultGrading,render:requestGrading,
    post:postNative,toast:showToast,draw:drawCurveCanvas,spline:evalMonotonicSpline,lenses:updateAllLenses,applyLook:applyUnifiedLook});
  const photoUI=window.KomaPhotoUI({state,toast:showToast,render:requestGrading,develop:requestDevelop,
    selectTab:tab=>document.querySelector('#tabs-inspector-mode [data-val="'+tab+'"]').click()});
  const curveCanvas = document.getElementById("curve-canvas");
  const curveCtx = curveCanvas.getContext("2d");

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
      if (Math.abs(d[i]) < 1e-6) { m[i] = 0; m[i + 1] = 0; }
      else {
        const a = m[i] / d[i], b = m[i + 1] / d[i];
        const h = Math.hypot(a, b);
        if (h > 3) { const t = 3 / h; m[i] = t * a * d[i]; m[i + 1] = t * b * d[i]; }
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

    // Subtle histogram backdrop inside curve box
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

    // 4x4 grid + diagonal reference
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
      curveR: "#f87171",
      curveG: "#4ade80",
      curveB: "#60a5fa",
    };
    const pts = state.grading[state.activeCurveCh];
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

    // Control handles
    pts.forEach(([x, y], index) => {
      const px = x * cw, py = (1 - y) * ch;
      ctx.beginPath();
      ctx.arc(px, py, 5, 0, Math.PI * 2);
      ctx.fillStyle = index===gradeUI.selected() ? "#f5b579" : "#0e1015";
      ctx.fill();
      ctx.lineWidth = 2;
      ctx.strokeStyle = chColors[state.activeCurveCh] || "#fff";
      ctx.stroke();
    });
    ctx.restore();
  }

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

  const dock = document.getElementById("film-dock");
  const btnMoreFilms = document.getElementById("btn-more-films");
  const moreSwatch = document.getElementById("more-films-swatch");
  const moreName = document.getElementById("more-films-name");
  const moreMood = document.getElementById("more-films-mood");
  const catalogBackdrop = document.getElementById("catalog-backdrop");
  const catalogGrid = document.getElementById("catalog-grid");
  const catalogSearch = document.getElementById("catalog-search");
  const catalogSearchClear = document.getElementById("catalog-search-clear");
  const catalogCountPill = document.getElementById("catalog-count-pill");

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

  const supportsPortraScan = edit => edit?.recipeId === "portra400_documentary" &&
    edit.renderVersion >= 6 && edit.stockCalibration === "statusM1";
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
    legacyRender.textContent = previousJpeg ? "JPG 优化 · 升级" : "升级至 v8";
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
    syncSoftProofUI();
    requestAnimationFrame(updateAllLenses);
  }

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
    const entry = state.catalogById[recipeId];
    const dockBtn = dock.querySelector(`.film-card-btn[data-recipe="${recipeId}"]`);
    const isDockFeatured = !!dockBtn;
    const targetBtn = dockBtn || (entry ? btnMoreFilms : dock.querySelector(".film-card-btn"));
    if (!targetBtn) return;

    dock.querySelectorAll(".film-card-btn").forEach((b) => b.classList.remove("active"));
    targetBtn.classList.add("active");

    const targetId = entry?.id || targetBtn.dataset.recipe || "portra400_documentary";
    // Reopening, undoing and pasting must replay the saved renderer.
    if (triggerDevelop) applyFilmSelection(state, targetId, stockVariant(targetId));
    else state.recipeId = targetId;
    if (entry) {
      state.filmCode = entry.code || entry.name_en || entry.id;
      state.filmMood = entry.mood || "";
      document.documentElement.style.setProperty("--accent-active", entry.accent || "#e28670");
    } else {
      state.filmCode = targetBtn.dataset.code || "KODAK PORTRA 400";
      state.filmMood = targetBtn.dataset.mood || "人文纪实感";
      document.documentElement.style.setProperty("--accent-active", targetBtn.dataset.accent || "#e28670");
    }

    updateMoreButtonVisual(entry, isDockFeatured);
    positionLens(dock, targetBtn, ".dock-lens");
    syncOutputUI();
    updateMatTypography();

    if (state.catalogOpen) {
      catalogGrid.querySelectorAll(".vault-card").forEach((c) => {
        c.classList.toggle("active", c.dataset.recipe === state.recipeId);
      });
    }
    if (triggerDevelop) { syncMountUI(); requestDevelop(true); }
  }

  dock.querySelectorAll(".film-card-btn[data-recipe]").forEach((btn) => {
    btn.addEventListener("click", () => selectRecipeById(btn.dataset.recipe, true));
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
      cinema_print: r.cinema_print ?? id.startsWith("vision3_"), // legacy manifests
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
    // Expose all 35 physical film stocks in the desktop Film Vault while keeping
    // the 6 flagship stocks pinned in the bottom dock and flagged as curated.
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

  hydrateCatalog(null);

  const btnCatalogCurated = document.getElementById("btn-catalog-curated");
  if (btnCatalogCurated) {
    btnCatalogCurated.addEventListener("click", () => {
      state.catalogCuratedOnly = !state.catalogCuratedOnly;
      btnCatalogCurated.classList.toggle("active", state.catalogCuratedOnly);
      btnCatalogCurated.setAttribute("aria-pressed", String(state.catalogCuratedOnly));
      updateCatalogCounts();
      renderCatalogGrid();
    });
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
      empty.textContent = "未找到匹配的胶片型号，请尝试其他品牌、ISO 或清空关键词";
      catalogGrid.appendChild(empty);
      return;
    }

    const frag = document.createDocumentFragment();
    filtered.forEach((r) => {
      const card = document.createElement("button");
      card.type = "button";
      card.className = "vault-card" + (r.id === state.recipeId ? " active" : "");
      card.dataset.recipe = r.id;
      const accent = r.accent || "#e28670";
      const swBg = r.swatch_gradient || `linear-gradient(135deg, ${accent}, #23262f)`;
      card.style.setProperty("--card-accent", accent);
      const isoLabel = r.iso ? `ISO ${r.iso}` : "";
      const procLabel = r.process || "C-41";
      const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
      const displayName = isEn ? (r.name_en || r.code || r.name_zh) : (r.name_zh || r.name_en);
      const flagshipTag = CURATED_FILM_IDS.has(r.id) ? `<span class="vault-flagship-badge">${isEn ? "Flagship" : "招牌"}</span>` : "";
      card.innerHTML = `
        <div class="vault-card-top">
          <span class="vault-swatch" style="background:${swBg}"></span>
          <div class="vault-titles">
            <div class="vault-name-row">
              <span class="vault-name">${displayName}</span>
              ${flagshipTag}
            </div>
            <span class="vault-sub">${r.code || r.name_en}${!isEn && r.mood ? ` · ${r.mood}` : ""}</span>
          </div>
        </div>
        <div class="vault-tagline">${isEn ? (r.tagline_en || r.tagline || "") : (r.tagline || "")}</div>
        <div class="vault-meta-row">
          <div class="vault-tags">
            ${isoLabel ? `<span class="vault-pill">${isoLabel}</span>` : ""}
            <span class="vault-pill">${procLabel}</span>
            ${r.brand ? `<span class="vault-pill">${r.brand}</span>` : ""}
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
    if (lib.gridMode) setGridMode(false);
    state.catalogOpen = true;
    document.body.classList.add("catalog-open");
    catalogBackdrop.classList.add("open");
    catalogBackdrop.setAttribute("aria-hidden", "false");
    syncSoftProofUI();
    scheduleMetalCanvasSync();
    renderCatalogGrid();
    requestAnimationFrame(() => {
      const catTabs = document.getElementById("tabs-catalog-cat");
      positionLens(catTabs, catTabs.querySelector(".glass-tab-item.active"), ".travel-lens");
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
    syncSoftProofUI();
    scheduleMetalCanvasSync();
    requestAnimationFrame(updateAllLenses);
    glass.wake();
  }

  btnMoreFilms.addEventListener("click", () => {
    if (state.catalogOpen) closeCatalog();
    else openCatalog();
  });
  document.getElementById("btn-close-catalog").addEventListener("click", closeCatalog);
  catalogBackdrop.addEventListener("click", (e) => {
    if (e.target === catalogBackdrop) closeCatalog();
  });

  wireTabs("tabs-catalog-cat", (val) => {
    state.catalogCategory = val;
    renderCatalogGrid();
  });

  catalogSearch.addEventListener("input", () => {
    state.catalogQuery = catalogSearch.value;
    catalogSearchClear.classList.toggle("visible", state.catalogQuery.length > 0);
    renderCatalogGrid();
  });
  catalogSearchClear.addEventListener("click", () => {
    catalogSearch.value = "";
    state.catalogQuery = "";
    catalogSearchClear.classList.remove("visible");
    renderCatalogGrid();
    catalogSearch.focus();
  });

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

  wireSwitch("sw-grain", true, (on) => { state.enableGrain = on; syncOutputUI(); requestDevelop(true); });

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

      state.dateBack = !!saved.dateBack;
      state.dateStyle = Number(saved.dateStyle || 0);
      state.dateText = typeof saved.dateText === "string" ? saved.dateText : "";
      const base=defaultGrading();
      const savedGrade=JSON.parse(JSON.stringify(saved.grading || {}));
      // Older catalogs can omit channels or store only their edited bands.
      for(const [key,v] of Object.entries(base)) {
        if(!(key in savedGrade))continue;
        const val=savedGrade[key];
        if(key==="masks")base.masks=Array.isArray(val)?val:[];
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

  document.getElementById("active-stars").addEventListener("click", (e) => {
    const btn = e.target.closest(".star-btn");
    if (!btn || !state.photoId) return;
    const star = parseInt(btn.dataset.star, 10);
    state.rating = (state.rating === star) ? 0 : star;
    syncActiveMetaUI();
    postNative("updateMeta", { photoIds: [state.photoId], rating: state.rating });
  });

  document.getElementById("btn-active-fav").addEventListener("click", () => {
    if (!state.photoId) return;
    state.favorite = !state.favorite;
    syncActiveMetaUI();
    postNative("updateMeta", { photoIds: [state.photoId], favorite: state.favorite });
  });

  // ---------------------------------------------------------------------------
  // In-App Library Sidebar, Grid View & Bottom Filmstrip
  // ---------------------------------------------------------------------------

  const btnLibrary = document.getElementById("btn-library");
  const btnGrid = document.getElementById("btn-grid");

  let metalCanvasTransitionTimer = null;
  function pauseMetalCanvasForTransition(ms = 390) {
    if (!state.metalCanvasEnabled) return;
    state.metalCanvasPaused = true;
    sendMetalCanvasSync(true);
    clearTimeout(metalCanvasTransitionTimer);
    metalCanvasTransitionTimer = setTimeout(() => {
      state.metalCanvasPaused = false;
      scheduleMetalCanvasSync();
    }, ms);
  }

  function setLibraryOpen(open) {
    lib.sidebarOpen = !!open;
    document.body.classList.toggle("lib-open", lib.sidebarOpen);
    btnLibrary.classList.toggle("is-active", lib.sidebarOpen);
    pauseMetalCanvasForTransition(390);
    glass.wake();
    setTimeout(updateAllLenses, 360);
  }

  function setGridMode(on) {
    if(on) { gradeUI.leave(false); resetZoom(); if (lib.lightTableMode) setLightTableMode(false); }
    lib.gridMode = !!on;
    document.body.classList.toggle("grid-mode", lib.gridMode);
    btnGrid.classList.toggle("is-active", lib.gridMode);
    syncSoftProofUI();
    renderVariantBar();
    if (lib.gridMode) {
      if (!lib.sidebarOpen) setLibraryOpen(true);
      renderLibraryGrid();
      scheduleMetalCanvasSync();
    } else {
      pauseMetalCanvasForTransition(390);
    }
    glass.wake();
    setTimeout(updateAllLenses, 360);
  }

  for (const [id,action] of [["catalog-migrate","migrateCatalog"],["catalog-switch","switchCatalog"]]) {
    document.getElementById(id).addEventListener("click",()=>{ flushSaveEdit(); postNative(action); });
  }
  btnLibrary.addEventListener("click", () => setLibraryOpen(!lib.sidebarOpen));
  btnGrid.addEventListener("click", () => setGridMode(!lib.gridMode));

  function queryLibNow() {
    postNative("queryLibrary", { filter: lib.filter });
  }

  function setScope(scope, extra = {}) {
    lib.filter.scope = scope;
    lib.filter.folderPath = extra.folderPath || "";
    lib.filter.albumId = extra.albumId || "";
    document.querySelectorAll(".lib-nav-item").forEach((b) => b.classList.remove("active"));
    const titleMap = { all: "全部照片", recent: "最近导入", favorites: "已收藏", edited: "已调色", missing:"离线原片" };
    document.getElementById("grid-scope-title").textContent = extra.title || titleMap[scope] || "图库目录";
    queryLibNow();
  }

  document.querySelectorAll(".lib-nav-item[data-scope]").forEach((btn) => {
    btn.addEventListener("click", () => {
      setScope(btn.dataset.scope);
      if (btn.dataset.scope==="missing") setGridMode(true);
      btn.classList.add("active");
    });
  });

  let searchTimer = null;
  document.getElementById("lib-search").addEventListener("input", (e) => {
    clearTimeout(searchTimer);
    searchTimer = setTimeout(() => {
      lib.filter.search = e.target.value.trim();
      queryLibNow();
    }, 180);
  });

  document.getElementById("lib-filter-format").addEventListener("click", (e) => {
    const button = e.target.closest("[data-format]");
    if (!button) return;
    lib.filter.format = button.dataset.format;
    for (const b of e.currentTarget.querySelectorAll("[data-format]")) {
      b.classList.toggle("active", b === button);
      b.setAttribute("aria-pressed", String(b === button));
    }
    queryLibNow();
  });

  document.getElementById("lib-filter-stars").addEventListener("click", (e) => {
    const btn = e.target.closest("[data-rating]");
    if (!btn) return;
    document.querySelectorAll("#lib-filter-stars .mini-pill").forEach((b) => b.classList.remove("active"));
    btn.classList.add("active");
    lib.filter.minRating = parseInt(btn.dataset.rating, 10);
    queryLibNow();
  });

  document.getElementById("lib-filter-colors").addEventListener("click", (e) => {
    const btn = e.target.closest("[data-color]");
    if (!btn) return;
    document.querySelectorAll("#lib-filter-colors .color-dot-btn").forEach((b) => b.classList.remove("active"));
    btn.classList.add("active");
    lib.filter.colorTag = parseInt(btn.dataset.color, 10);
    queryLibNow();
  });

  document.getElementById("lib-sort-select").addEventListener("change", (e) => {
    lib.filter.sortBy = e.target.value;
    queryLibNow();
  });

  // Albums
  const albumCreator = document.getElementById("album-creator");
  const albumInput = document.getElementById("input-album-name");
  document.getElementById("btn-new-album").addEventListener("click", () => {
    const vis = albumCreator.style.display !== "none";
    albumCreator.style.display = vis ? "none" : "block";
    if (!vis) { albumInput.value = ""; albumInput.focus(); }
  });
  albumInput.addEventListener("keydown", (e) => {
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
    if (lib.photos.find(p=>p.id===photoId)?.exists===false) {
      flushSaveEdit();
      postNative("relinkPhoto",{photoId});
      return;
    }
    finishCurrentEdit();
    state.loadingPhotoId = photoId;
    state.lastSelectTs = performance.now();
    lib.selectedIds = new Set([photoId]);
    updateFilmstripActive(photoId);
    const lat = document.getElementById("latency-readout");
    if (lat) lat.textContent = "切换中…";
    postNative("selectPhoto", {
      photoId,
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
      item.className = "filmstrip-item" + (p.id === state.photoId ? " active" : "");
      item.dataset.photoId = p.id;
      item.title = p.exists===false ? "重新定位 · "+p.filename : p.filename;
      item.classList.toggle("offline",p.exists===false);
      item.innerHTML = `<img loading="lazy" data-thumb-id="${p.id}" src="${thumbUrl(p.id)}" alt="" />` +
                       (p.edited ? `<span class="filmstrip-dot"></span>` : "");
      item.addEventListener("click", () => {
        if (p.exists!==false && p.id === state.photoId && !state.loadingPhotoId) return;
        selectPhotoById(p.id);
      });
      frag.appendChild(item);
    });
    wrap.appendChild(frag);
  }

  function renderLibraryGrid() {
    const container = document.getElementById("lib-grid-container");
    container.innerHTML = "";
    const selN = lib.selectedIds.size;
    document.getElementById("grid-sel-info").textContent =
      selN > 0 ? `${lib.photos.length} 张照片 · 已选 ${selN} 张` : `${lib.photos.length} 张照片`;

    if (lib.photos.length === 0) {
      container.innerHTML = lib.counts.all
        ? '<div class="lib-card-empty">没有符合当前条件的照片，请切换目录或调整筛选条件。</div>'
        : '<div class="lib-card-empty">点击「批量导入」或将照片、文件夹拖入这里。</div>';
      return;
    }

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
          <img class="lib-thumb-img" loading="lazy" data-thumb-id="${p.id}" src="${thumbUrl(p.id)}" alt="" />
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
      if (p.exists===false) {
        const button=document.createElement("button");
        button.className="relink-original";
        button.textContent="重新定位原片";
        button.addEventListener("click",e=>{ e.stopPropagation(); selectPhotoById(p.id); });
        button.addEventListener("dblclick",e=>e.stopPropagation());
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
        renderLibraryGrid();
      });
      card.addEventListener("dblclick", () => {
        setGridMode(false);
        selectPhotoById(p.id);
      });
      container.appendChild(card);
    });
  }

  function getTargetPhotoIds() {
    if (lib.selectedIds.size > 0) return Array.from(lib.selectedIds);
    if (lib.gridMode) return [];
    return state.photoId ? [state.photoId] : [];
  }

  // Batch Catalog Actions (Copy / Paste / Album / Remove / Batch Export)
  function portableRecipe() {
    const edit={...serializeEdit(),mount:portableMount(state.mount)};
    // Sensor samples, geometry and inferred silhouettes belong to one exposure.
    delete edit.corrections;
    delete edit.rawGray;
    edit.grading.masks=edit.grading.masks.filter(m=>m.kind<5);
    return edit;
  }

  document.getElementById("btn-copy-edit").addEventListener("click", () => {
    if (!state.hasPhoto) return showToast("请先打开一张已调色照片");
    lib.clipboardEdit = portableRecipe();
    if(state.grading.masks.some(m=>m.kind>=5)){
      showToast("批量配方不含 AI 选区，跨照片重新识别请用调色预设");
    }else if(state.rawGray) showToast("已复制配方，灰卡取样保留在各自照片中");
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
      applySavedEditToUI({...lib.clipboardEdit,corrections:state.corrections,rawGray:state.rawGray});
      rememberEdit();
      requestDevelop(true, false);
    }
  }
  document.getElementById("btn-paste-edit").addEventListener("click", doPasteEdit);
  document.getElementById("btn-grid-paste").addEventListener("click", doPasteEdit);

  function doBatchExport() {
    const ids = lib.selectedIds.size > 0 ? Array.from(lib.selectedIds) : lib.photos.map((p) => p.id);
    if (ids.length === 0) return showToast("当前目录中没有可导出的照片");
    flushSaveEdit();
    postNative("batchExport", {photoIds:ids,fallbackParams:portableRecipe()});
  }
  document.getElementById("btn-batch-export").addEventListener("click", doBatchExport);
  document.getElementById("btn-grid-export").addEventListener("click", doBatchExport);

  document.getElementById("btn-grid-select-all").addEventListener("click", () => {
    if (lib.selectedIds.size === lib.photos.length) lib.selectedIds.clear();
    else lib.photos.forEach((p) => lib.selectedIds.add(p.id));
    renderLibraryGrid();
  });

  document.getElementById("btn-grid-add-album").addEventListener("click", () => {
    const ids = getTargetPhotoIds();
    if (ids.length === 0) return showToast("请先选择照片");
    if (lib.albums.length === 0) {
      setLibraryOpen(true);
      albumCreator.style.display = "block";
      albumInput.focus();
      return showToast("请先在左侧创建一个相册");
    }
    // Add to currently selected album or latest created album
    const targetAlb = lib.albums.find((a) => a.id === lib.filter.albumId) || lib.albums[lib.albums.length - 1];
    postNative("addToAlbum", { albumId: targetAlb.id, photoIds: ids });
  });

  document.getElementById("btn-remove-lib").addEventListener("click", () => {
    const ids = getTargetPhotoIds();
    if (ids.length === 0) return showToast("请先选择要移出目录的照片");
    postNative("removeFromLibrary", { photoIds: ids });
    lib.selectedIds.clear();
  });

  document.getElementById("btn-cancel-batch").addEventListener("click", () => {
    postNative("cancelBatchExport");
  });

  // ---------------------------------------------------------------------------
  // Toolbar, Split Compare, Shortcuts & Single Export
  // ---------------------------------------------------------------------------

  document.getElementById("btn-open").addEventListener("click", () => postNative("importFiles"));
  document.getElementById("dropzone").addEventListener("click", () => postNative("importFiles"));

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
  const softProofWrap = document.getElementById("soft-proof-wrap");
  const softProofSelect = document.getElementById("soft-proof-select");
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
      const show = state.hasPhoto && !lib.gridMode && !state.catalogOpen && state.inspectorTab !== "photo";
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
        postNative("upgradePreviewHD", { photoId: targetPid, maxEdge: 3200 });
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
    const zp = document.getElementById("zoom-pill");
    if (zp) {
      zp.hidden = !(state.hasPhoto && !lib.gridMode && !lib.lightTableMode && !state.catalogOpen && !state.diptychOpen && state.inspectorTab !== "photo");
    }
    if (!wrap || !sel) return;
    const inDarkroomOrGrade = state.inspectorTab === "film" || state.inspectorTab === "color";
    const visible = state.hasPhoto && !lib.gridMode && !lib.lightTableMode && !state.catalogOpen && !state.diptychOpen && inDarkroomOrGrade && state.renderVersion >= 8;
    wrap.hidden = !visible;
    wrap.dataset.proofing = String(state.softProof !== "none");
    if (sel.value !== state.softProof) sel.value = state.softProof;
  }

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
    const activeView = photoUI.view() || gradeUI.view();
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

  function applySplitVisual() {
    gradeUI.position();
    photoUI.position();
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
    if (state.spaceHeld) {
      if (state.variantCompareId) origImg.src = `chromafilm://app/__original?v=${compareKey}`;
      syncSplitLeftTag();
      if (origClipWrap) origClipWrap.style.clipPath = "inset(0 0% 0 0)";
      splitHandle.classList.remove("active");
      compareBox.classList.add("comparing");
    } else if (state.splitCompare) {
      if (state.variantCompareId && state.variantCompareVersion) {
        origImg.src = `chromafilm://app/__variant_compare?v=${state.variantCompareVersion}`;
      }
      syncSplitLeftTag();
      // Map global splitPos [0..1] into origClipWrap viewport coordinate space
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

  // ---------------------------------------------------------------------------
  // Virtual Copies (Variants) & Live A/B Split Compare
  // ---------------------------------------------------------------------------
  const variantBar = document.getElementById("variant-bar");
  const variantPills = document.getElementById("variant-pills");
  const btnVariantAdd = document.getElementById("btn-variant-add");
  const btnVariantAB = document.getElementById("btn-variant-ab");
  const splitLeftTag = document.getElementById("split-left-tag");

  function syncSplitLeftTag() {
    if (!splitLeftTag) return;
    if (state.spaceHeld || !state.variantCompareId) {
      splitLeftTag.textContent = "数码原图";
    } else {
      splitLeftTag.textContent = state.variantCompareLabel || "对照方案";
    }
  }

  function clearVariantCompareUI(notifyNative = true) {
    const wasComparing = !!state.variantCompareId;
    state.variantCompareId = "";
    state.variantCompareLabel = "";
    state.variantCompareVersion = 0;
    if (btnVariantAB) btnVariantAB.classList.remove("active");
    syncSplitLeftTag();
    if (wasComparing) {
      origImg.src = `chromafilm://app/__original?v=${compareKey}`;
      if (notifyNative) postNative("clearVariantCompare", {});
    }
  }

  function startVariantCompare(target) {
    if (!target || !state.photoId) return;
    state.variantCompareId = target.id;
    state.variantCompareLabel = target.name || "对照方案";
    if (!state.splitCompare) {
      state.splitCompare = true;
      btnCompare.classList.add("is-active");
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

  const btnVariantExportAll = document.getElementById("btn-variant-export-all");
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
        // Cache latest active edit in-memory before switching
        const prev = state.variants.find((x) => x.id === state.activeVariantId);
        if (prev) prev.edit = serializeEdit();
        if (state.variantCompareId === v.id) {
          // Swap A/B if user clicks the compared variant
          const other = prev || state.variants.find((x) => x.id !== v.id);
          state.activeVariantId = v.id;
          applySavedEditToUI(v.edit || {});
          requestDevelop(true);
          flushSaveEdit();
          if (other) startVariantCompare(other);
          else clearVariantCompareUI(true);
          return;
        }
        state.activeVariantId = v.id;
        applySavedEditToUI(v.edit || {});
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
      btnCompare.classList.remove("is-active");
      applySplitVisual();
      renderVariantBar();
      return;
    }
    // Compare current active variant against the next available variant
    const idx = state.variants.findIndex((v) => v.id === state.activeVariantId);
    const other = state.variants[(idx + 1) % state.variants.length] || state.variants.find((v) => v.id !== state.activeVariantId);
    if (other) startVariantCompare(other);
  });

  btnCompare.addEventListener("click", () => {
    state.splitCompare = !state.splitCompare;
    if (!state.splitCompare && state.variantCompareId) {
      clearVariantCompareUI(true);
      renderVariantBar();
    }
    btnCompare.classList.toggle("is-active", state.splitCompare);
    applySplitVisual();
    gradeUI.sync();
    requestGrading(false);
  });

  let draggingSplit = false;
  splitHandle.addEventListener("pointerdown", (e) => {
    draggingSplit = true;
    splitHandle.setPointerCapture(e.pointerId);
  });
  window.addEventListener("pointermove", (e) => {
    if (!draggingSplit) return;
    const rect = compareBox.getBoundingClientRect();
    state.splitPos = Math.max(0.02, Math.min(0.98, (e.clientX - rect.left) / Math.max(rect.width, 1)));
    applySplitVisual();
  });
  window.addEventListener("pointerup", () => { draggingSplit = false; });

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
    if (document.activeElement && (document.activeElement.tagName === "INPUT" || document.activeElement.tagName === "SELECT")) return;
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
    if ((e.key === "z" || e.key === "Z") && !e.metaKey && !e.ctrlKey && !e.altKey && state.hasPhoto && !lib.gridMode && state.inspectorTab !== "photo") {
      e.preventDefault();
      toggleFitOrActual(0.5, 0.5);
      return;
    }
    if (e.code === "Space" && e.target===filmSwitch)return;
    if (e.code === "Space" && state.hasPhoto && !state.spaceHeld && !lib.gridMode) {
      e.preventDefault();
      state.spaceHeld = true;
      applySplitVisual();
    } else if (e.key === "ArrowRight" && !e.metaKey) {
      e.preventDefault();
      stepPhoto(1);
    } else if (e.key === "ArrowLeft" && !e.metaKey) {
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

  document.getElementById("btn-reset").addEventListener("click", () => {
    state.renderVersion = CURRENT_RENDER_VERSION;
    state.rawGray = null;
    state.rawTemp = 0;
    state.rawTint = 0;
    state.rawHighlightMode = 0;
    syncRawEntryUI();
    gradeUI.sync();
    syncOutputUI();
    state.userExposureEv = 0;
    state.userWarmth = 0;
    state.printExposureEv = 0;
    state.pushStops = 0;
    slExp.value = "0";
    slWarm.value = "0";
    slPrint.value = "0";
    document.getElementById("val-exposure").textContent = "+0.00 EV";
    document.getElementById("val-warmth").textContent = "0.00";
    document.getElementById("val-print-ev").textContent = "+0.00 EV";
    const pushTabs = document.getElementById("tabs-push");
    pushTabs.querySelectorAll(".glass-tab-item").forEach((b) => b.classList.toggle("active", b.dataset.val === "0"));
    document.getElementById("val-push").textContent = "标准 0";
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
    if (!state.hasPhoto) {
      showToast("请先拖入或批量导入照片");
      return;
    }
    flushSaveEdit();
    postNative("exportFile", serializeEdit());
  });

  // ---------------------------------------------------------------------------
  // Public UI Automation Hooks & Native -> JS Callbacks
  // ---------------------------------------------------------------------------

  // A revision identifies the exact open edit, not just a photo or undo index.
  // Keep large segmentation planes private to native rendering and the catalog.
  function editorAgent({name, arguments: args, profile, photoId}) {
    const fail = (code,message) => ({ok:false,error:{code,message}});
    const conflict = () => fail("stale_revision","The photo or edit changed. Read koma_editor_state again.");
    if (name==="koma_editor_photos") {
      const start=args.offset||0;
      const photos=lib.photos.slice(start,start+100).map(p=>({photoId:p.id,filename:p.filename,online:p.exists!==false}));
      return {ok:true,photos,...(start+100<lib.photos.length?{nextOffset:start+100}:{})};
    }
    if (state.loadingPhotoId) return fail("editor_busy","Wait for the photo to load.");
    if (name==="koma_editor_state" && !state.hasPhoto) return {ok:true,photoId:null,revision:editRevision};
    if (name!=="koma_editor_state" && args.revision!==editRevision) return conflict();
    if (state.hasPhoto && photoId!==state.photoId) return conflict();
    const result=()=>({ok:true,photoId:state.photoId,filename:state.fileName,revision:editRevision,
      canUndo:editIndex>0,canRedo:editIndex+1<edits.length});
    if (name==="koma_editor_state") {
      const edit=serializeEdit();
      for(const mask of edit.grading.masks) delete mask.raster;
      return {...result(),edit};
    }
    if (activeGesture || typingText() || state.catalogOpen || state.spaceHeld)
      return fail("editor_busy","Finish the active gesture, text edit or film picker first.");
    if (name==="koma_editor_select") {
      if (!lib.photos.some(p=>p.id===args.photoId && p.exists!==false))
        return fail("photo_unavailable","Choose an online photo from koma_editor_photos.");
      if (lib.gridMode) setGridMode(false);
      if (state.photoId===args.photoId) return result();
      selectPhotoById(args.photoId);
      return {ok:true,loadingPhotoId:args.photoId};
    }
    if (name==="koma_editor_meta") {
      if (args.photoIds) {
        for (const pid of args.photoIds) {
          if (!lib.photos.some(p => p.id === pid))
            return fail("photo_unavailable", "All photoIds must be known library photos from koma_editor_photos.");
        }
      }
      return {...result(), metaPayload: args};
    }
    if (name==="koma_editor_exif") {
      const targetId = args.photoId || state.photoId;
      if (!targetId || (args.photoId && !lib.photos.some(p => p.id === targetId)))
        return fail("photo_unavailable", "Unknown photoId.");
      return {...result(), exifPayload: {photoId: targetId}};
    }
    if (name==="koma_editor_batch_export") {
      const seen = new Set();
      const targetIds = [];
      for (const pid of (args.photoIds || [])) {
        if (seen.has(pid)) continue;
        seen.add(pid);
        if (!lib.photos.some(p => p.id === pid && p.exists !== false))
          return fail("photo_unavailable", "All photoIds must be online photos from koma_editor_photos.");
        targetIds.push(pid);
      }
      if (state.hasPhoto) flushSaveEdit();
      return {
        ...result(),
        batchExportPayload: {
          photoIds: targetIds,
          format: args.format || "jpg",
          prefix: args.prefix || "",
          suffix: args.suffix || "",
          includeAllVariants: !!args.includeAllVariants,
          variantIds: Array.isArray(args.variantIds) ? args.variantIds : null,
          exportOptions: args.exportOptions || {}
        }
      };
    }
    if (name==="koma_editor_cull") {
      const seen = new Set();
      const targetIds = [];
      for (const pid of (args.photoIds || [])) {
        if (seen.has(pid)) continue;
        seen.add(pid);
        if (!lib.photos.some(p => p.id === pid && p.exists !== false))
          return fail("photo_unavailable", "All photoIds must be online photos from koma_editor_photos.");
        targetIds.push(pid);
      }
      return {
        ...result(),
        cullPayload: {
          photoIds: targetIds,
          applyRatings: !!args.applyRatings,
          minStarToFavorite: args.minStarToFavorite || 0
        }
      };
    }
    if (!state.hasPhoto) return fail("no_photo","Open a photo first.");
    const trial=name==="koma_editor_preview" && (args.edit!==undefined || !!args.resetGrading);
    if ((name==="koma_editor_preview" && !trial) || name==="koma_editor_export")
      return {...result(),snapshot:serializeEdit()};
    if (lib.gridMode) return fail("editor_busy","Select a photo to leave grid view.");
    if (name==="koma_editor_view") {
      const {panel,index,overlay,compare,split}=args;
      if ((index!==undefined || overlay!==undefined) && panel!=="local")
        return fail("invalid_arguments","Choose the local panel to inspect a mask.");
      const layer=state.grading.masks[index??0];
      if (index!==undefined && !layer) return fail("invalid_mask","Unknown layer index.");
      if (overlay && (!layer?.enabled || !state.grading.enabled || compare))
        return fail("invalid_mask","Overlay requires an active mask and grading, with compare off.");
      if (split!==undefined) state.splitPos=split;
      const showCompare=compare??(overlay?false:state.splitCompare);
      if (showCompare!==state.splitCompare) btnCompare.click();
      if (["crop","optics","repair"].includes(panel)) {
        photoUI.open(panel);
        if(compare && !state.splitCompare)btnCompare.click();
      } else if (panel) {
        const tab=panel==="film"||panel==="mount"?panel:"color";
        document.querySelector('#tabs-inspector-mode [data-val="'+tab+'"]').click();
        if (tab==="color") document.getElementById("tab-"+panel).click();
        if (panel==="local" && layer) {
          const list=document.getElementById("mask-list");
          list.value=String(index??0);
          list.dispatchEvent(new Event("change"));
          if (overlay) document.getElementById("mask-overlay").click();
        }
      }
      applySplitVisual();
      return {...result(),panel:state.inspectorTab,...(state.inspectorTab==="photo"?{photoTool:photoUI.tool()}:{}),
        compare:state.splitCompare,split:state.splitPos,overlay:gradeUI.view()>=32&&gradeUI.view()<44};
    }
    if (name==="koma_editor_history") {
      const step=args.action==="undo"?-1:1;
      if (!edits[editIndex+step]) return fail("history_end","No further history in this direction.");
      gradeUI.leave(false);
      historyStep(step);
      flushSaveEdit();
      return result();
    }
    if (name==="koma_editor_presets") {
      const pr = gradeUI.agentPresets(args);
      if (!pr.ok) return pr;
      if (args.action==="list" || args.action==="save" || args.action==="delete") {
        return {...result(), ...pr};
      }
      // action === "apply"
      const next = serializeEdit();
      if (pr.lookEdit) {
        const {name:_n, archived:_a, grading, mount, recipeId, ...rest} = pr.lookEdit;
        if (recipeId) {
          const entry = state.catalogById[recipeId];
          applyFilmSelection(next, recipeId, entry?.default_calibration || "original");
          next.filmDisabled = false;
        }
        Object.assign(next, rest);
        next.enableGrain = Number(next.enableGrain ?? 1);
        if (grading) next.grading = {...defaultGrading(), masks: next.grading.masks, ...grading, enabled: true};
        if (mount) {
          const base = mount.style && mount.style !== next.mount.style ? newMount(mount.style) : next.mount;
          next.mount = {...base, ...mount, values: {...base.values, ...mount.values}};
          next.withMat = 0;
        }
      } else if (pr.gradingOnly) {
        next.grading = pr.gradingOnly;
      }
      if (Array.isArray(next.grading.masks)) {
        next.grading.masks = next.grading.masks.filter(m => m.kind < 5 || m.raster);
      }
      finishCurrentEdit();
      gradeUI.leave(false);
      applySavedEditToUI(next);
      requestDevelop(true);
      flushSaveEdit();
      return {...result(), applied: pr.applied, source: pr.source};
    }
    if (name==="koma_editor_sync") {
      const seen = new Set();
      const targetIds = [];
      for (const pid of (args.photoIds || [])) {
        if (seen.has(pid)) continue;
        seen.add(pid);
        if (!lib.photos.some(p => p.id === pid && p.exists !== false))
          return fail("photo_unavailable", "All photoIds must be online photos from koma_editor_photos.");
        if (pid !== state.photoId) targetIds.push(pid);
      }
      if (!targetIds.length)
        return {...result(), syncedCount: 0, photoIds: []};
      const portableEdit = serializeEdit();
      delete portableEdit.corrections;
      delete portableEdit.rawGray;
      return {
        ...result(),
        syncPayload: {
          photoIds: targetIds,
          edit: portableEdit,
          includeFilm: args.includeFilm !== false,
          includeGrading: args.includeGrading !== false,
          includeMasks: !!args.includeMasks,
          includeMount: args.includeMount !== false
        }
      };
    }
    if (name==="koma_editor_variant") {
      const act = args.action;
      if (act === "list") {
        return {
          ...result(),
          variants: (state.variants || []).map(v => ({variantId: v.id, name: v.name, active: v.id === state.activeVariantId})),
          activeVariantId: state.activeVariantId || null,
          compareVariantId: state.variantCompareId || null
        };
      }
      if (act === "create") {
        flushSaveEdit();
        const currentEdit = serializeEdit();
        const nextEdit = serializeEdit();
        if (args.edit) {
          const {grading, mount, recipeId, corrections, ...patch} = args.edit;
          if (corrections) nextEdit.corrections = {...nextEdit.corrections, ...corrections};
          if (grading) Object.assign(nextEdit.grading, grading);
          if (mount) {
            const base = mount.style && mount.style !== nextEdit.mount.style ? newMount(mount.style) : nextEdit.mount;
            nextEdit.mount = {...base, ...mount, values: {...base.values, ...mount.values}};
            nextEdit.withMat = 0;
          }
          if (profile) {
            applyFilmSelection(nextEdit, profile.baseRecipeId, profile.stockCalibration);
            nextEdit.filmDisabled = false;
          }
          Object.assign(nextEdit, patch);
          nextEdit.enableGrain = Number(nextEdit.enableGrain);
        }
        const isEn = window.KomaI18n && window.KomaI18n.lang === "en";
        return {
          ...result(),
          variantPayload: {
            action: "create",
            photoId: state.photoId,
            name: args.name || "",
            primaryName: isEn ? "Primary" : "主方案",
            currentEdit,
            edit: nextEdit
          }
        };
      }
      if (act === "select") {
        const v = (state.variants || []).find(x => x.id === args.variantId);
        if (!v) return fail("invalid_variant", "Unknown variantId. Call koma_editor_variant(action='list') first.");
        flushSaveEdit();
        state.activeVariantId = v.id;
        finishCurrentEdit();
        gradeUI.leave(false);
        applySavedEditToUI(v.edit || {});
        requestDevelop(true);
        flushSaveEdit();
        renderVariantBar();
        return {...result(), activeVariantId: v.id, name: v.name};
      }
      if (act === "rename") {
        const v = (state.variants || []).find(x => x.id === args.variantId);
        if (!v || !args.name?.trim()) return fail("invalid_arguments", "Valid variantId and non-empty name required.");
        return {...result(), variantPayload: {action: "rename", photoId: state.photoId, variantId: v.id, name: args.name.trim()}};
      }
      if (act === "delete") {
        if ((state.variants || []).length <= 1) return fail("invalid_variant", "Cannot delete the only remaining variant.");
        const v = (state.variants || []).find(x => x.id === args.variantId);
        if (!v) return fail("invalid_variant", "Unknown variantId.");
        return {...result(), variantPayload: {action: "delete", photoId: state.photoId, variantId: v.id}};
      }
      if (act === "compare") {
        const v = args.variantId
          ? (state.variants || []).find(x => x.id === args.variantId)
          : (state.variants || []).find(x => x.id !== state.activeVariantId);
        if (!v) return fail("invalid_variant", "Need another variant to compare. Create a variant first.");
        startVariantCompare(v);
        return {...result(), compareVariantId: v.id, label: v.name, splitCompare: true};
      }
      if (act === "clearCompare") {
        clearVariantCompareUI(true);
        return {...result(), compareVariantId: null};
      }
      return fail("invalid_arguments", "Unknown variant action.");
    }

    const next=serializeEdit();
    if (name==="koma_editor_mask") {
      const layers=next.grading.masks;
      const {action,index,mask,changes,to}=args;
      if (action!=="add" && !layers[index]) return fail("invalid_mask","Unknown layer index.");
      if (action==="add") layers.push(mask);
      else if (action==="update") Object.assign(layers[index],changes);
      else if (action==="remove") layers.splice(index,1);
      else if (!layers[to]) return fail("invalid_mask","Invalid destination index.");
      else layers.splice(to,0,layers.splice(index,1)[0]);
    } else if (name==="koma_editor_apply" || trial) {
      const {grading,mount,recipeId,corrections,...patch}=args.edit||{};
      if(corrections){
        next.corrections={...next.corrections,...corrections};
      }
      if (args.resetGrading) next.grading=defaultGrading();
      if (grading) Object.assign(next.grading,grading);
      if (mount) {
        const base=mount.style && mount.style!==next.mount.style ? newMount(mount.style) : next.mount;
        next.mount={...base,...mount,values:{...base.values,...mount.values}};
        next.withMat=0;
      }
      if (profile) {
        applyFilmSelection(next,profile.baseRecipeId,profile.stockCalibration);
        next.filmDisabled=false;
      }
      Object.assign(next,patch);
      if (patch.rawGray?.length && (!state.isRaw || next.filmDisabled || next.renderVersion<7))
        return fail("invalid_edit","Gray card requires a RAW photo with v7 film enabled.");
      next.enableGrain=Number(next.enableGrain);
      if (patch.scannerHead && patch.scannerHead!=="stock") {
        const film=state.catalogById[next.recipeId];
        if (next.renderVersion<6 || next.outputMode || !film || film.is_bw || film.is_positive || film.cinema_print ||
            (patch.scannerHead==="portraScan1" && !supportsPortraScan(next)))
          return fail("invalid_edit","Scanner unavailable for this film, version or output.");
      }
    } else return fail("invalid_call","Unknown editor command.");

    const layers=next.grading.masks;
    let points=0;
    for (const m of layers) {
      if ((m.kind===1 && m.x===m.u && m.y===m.v) || (m.kind===2 && (!m.u || !m.v)) ||
          (m.kind===3 && m.low>m.high) || (m.kind>=5 && !m.raster))
        return fail("invalid_mask","Invalid mask geometry or missing segmentation.");
      for (const stroke of m.strokes) points+=stroke.points.length;
    }
    if (layers.length>12 || points>16000) return fail("invalid_mask","Limit: 12 masks and 16000 points.");
    // Render a detached snapshot. Never touch the controls, history or autosave
    // for a trial, including when the caller later fails to encode the preview.
    if (trial) return {...result(),snapshot:next};
    finishCurrentEdit();
    gradeUI.leave(false);
    applySavedEditToUI(next);
    requestDevelop(true);
    flushSaveEdit();
    return result();
  }

  const btnLang = document.getElementById("btn-lang");
  if (btnLang && window.KomaI18n) {
    btnLang.addEventListener("click", () => {
      window.KomaI18n.toggle(true);
    });
    window.addEventListener("koma-lang-change", () => {
      if (state.catalogOpen) renderCatalogGrid();
      renderVariantBar();
      updateAllLenses();
    });
  }

  window.ChromaUI = {
    agent: editorAgent,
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

  let compareKey="";
  window.ChromaNative = {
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
    onEngineReady(info) {
      if (info && info.lang && window.KomaI18n) {
        window.KomaI18n.setLang(info.lang, false);
      }
      state.metalCanvasEnabled = !!info.metalCanvas;
      gradeUI.presets({list:info.gradePresets===undefined?[]:info.gradePresets});
      if(info.openColor)window.ChromaUI.openColorTab();
      const title=document.getElementById("catalog-title");
      title.textContent=info.catalogTitle || "主图库";
      title.title=title.textContent;
      presets = info.mountPresets || [];
      updatePresets();
      document.getElementById("gpu-badge-text").textContent = `${info.gpu} · Metal 3`;
      syncSoftProofUI();
      if (info.manifest) {
        hydrateCatalog(info.manifest);
      } else {
        fetch("chromafilm://app/__manifest")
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
      if (!info || info.photoId !== state.photoId) return;
      state.hdPreviewPending = false;
      state.hdPreviewReady = true;
      if (zoomHdBadge) zoomHdBadge.hidden = !(state.zoom > 1.001);
      requestDevelop(true);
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
        origImg.src = `chromafilm://app/__variant_compare?v=${state.variantCompareVersion}`;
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
    onPhotoLoaded(info) {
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
      mountNode("grid").style.setProperty("--mount-photo", `url("chromafilm://app/__original?v=${info.version}")`);
      state.extractedDate = info.extractedDate || "";
      if (state.photoId && !lib.selectedIds.has(state.photoId) && lib.photos.some(p => p.id === state.photoId)) {
        lib.selectedIds = new Set([state.photoId]);
      }

      document.getElementById("photo-title").textContent = `${info.fileName} · ${info.origWidth}×${info.origHeight}`;
      document.getElementById("dropzone").style.display = "none";
      document.getElementById("photo-stage").classList.add("visible");
      state.hdPreviewReady = false;
      state.hdPreviewPending = false;
      if (zoomHdBadge) zoomHdBadge.hidden = true;
      resetZoom();
      clearVariantCompareUI(false);
      state.variants = Array.isArray(info.variants) ? info.variants : [];
      state.activeVariantId = "";
      if (state.variants.length > 0) {
        const curJson = JSON.stringify(info.effectiveEdit || info.savedEdit || {});
        const matched = state.variants.find((v) => JSON.stringify(v.edit || {}) === curJson) || state.variants[state.variants.length - 1];
        state.activeVariantId = matched ? matched.id : "";
      }
      renderVariantBar();
      origImg.src = `chromafilm://app/__original?v=${info.version}`;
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
    },
    onFrameRendered(info) {
      if (info.photoId && info.photoId !== state.photoId) return;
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
      if (pictureKey!==compareKey && !state.variantCompareId) origImg.src = `chromafilm://app/__original?v=${pictureKey}`;
      compareKey=pictureKey;

      if (info.frameInset && typeof info.frameInset === "object") {
        state.frameInset = info.frameInset;
      } else {
        state.frameInset = { top: 0, right: 0, bottom: 0, left: 0 };
      }
      const filmImg = document.getElementById("film-photo");
      filmImg.onload = () => {
        glass.updateBackdropImage(filmImg);
        photoUI.rendered();
        applySplitVisual();
      };
      filmImg.src = `chromafilm://app/__frame?v=${info.version}`;
      if (info.histogram && info.gradeView!==4) drawHistogram(info.histogram);

      const badge = document.getElementById("gpu-badge-text");
      const lat = document.getElementById("latency-readout");
      if (state.inspectorTab==="photo") {
        badge.textContent = `${info.gpu} · 修整预览`;
        lat.textContent = expectedView===64?"取景中":"成片预览";
      } else if (info.stage === "cached") {
        const ms = Math.max(switchMs, info.darkroomMs || 0.5);
        badge.textContent = `${info.gpu} · 秒切缓存 · ${ms.toFixed(1)} ms`;
        lat.textContent = `帧缓存 · ${ms.toFixed(1)} ms`;
      } else if (info.stage === "grading") {
        const ms = Math.max(info.gradingMs || 0.5, 0.2);
        const fps = Math.round(1000 / ms);
        badge.textContent = `${info.gpu} · 微调 ${ms.toFixed(1)} ms (${fps} fps)`;
        lat.textContent = `微调缓存 · ${ms.toFixed(1)} ms`;
      } else if (info.stage === "darkroom") {
        const ms = (info.darkroomMs || 0) + (info.gradingMs || 0);
        const fps = Math.round(1000 / Math.max(ms, 0.5));
        badge.textContent = `${info.gpu} · 暗房 ${ms.toFixed(1)} ms (${fps} fps)`;
        lat.textContent = `底片缓存 · ${ms.toFixed(1)} ms`;
      } else {
        const dec = info.decodeMs || 0;
        const decTag = dec > 1 ? ` · 解码 ${dec.toFixed(0)} ms` : " · 预载命中";
        const source=state.filmDisabled?"原片":"显影";
        badge.textContent = `${info.gpu}${decTag} · ${source} ${(info.developMs || 0).toFixed(0)} ms`;
        lat.textContent = state.filmDisabled ? `微调 ${(info.gradingMs || 0).toFixed(1)} ms` : `暗房 ${(info.darkroomMs || 0).toFixed(1)} ms`;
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
    onToast(info) {
      showToast(typeof info === "string" ? info : (info?.message || ""));
    },
    onLoadFailed(info) {
      if (pendingMountPhoto===info.id) pendingMountPhoto="";
      if (state.loadingPhotoId===info.id) state.loadingPhotoId="";
      document.getElementById("latency-readout").textContent="载入失败";
      showToast(info.message);
    },
    onError(msg) {
      showToast(typeof msg === "string" ? msg : (msg?.message || "发生错误"));
    },
  };

  // ---------------------------------------------------------------------------
  // RAW Linear WB / Highlight Controls, External Catalog, Light Table & Diptych
  // ---------------------------------------------------------------------------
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
    requestDevelop(true);
  });
  slRawTemp?.addEventListener("dblclick", () => {
    state.rawTemp = 0;
    syncRawEntryUI();
    requestDevelop(true);
  });
  slRawTint?.addEventListener("input", () => {
    state.rawTint = Math.round(Number(slRawTint.value));
    if (valRawTint) valRawTint.textContent = state.rawTint > 0 ? `+${state.rawTint}` : String(state.rawTint);
    requestDevelop(true);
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
    return 36;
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
    lib.ltScale = Number(ltScaleInput.value) || 1.0;
    renderLightTable(true);
  });
  document.getElementById("btn-lt-auto")?.addEventListener("click", () => renderLightTable(true));
  document.getElementById("btn-lt-export")?.addEventListener("click", () => {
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

  window.addEventListener("resize", () => requestAnimationFrame(() => {
    updateAllLenses();
    scheduleMetalCanvasSync();
  }));
  window.addEventListener("DOMContentLoaded", () => {
    setTimeout(updateAllLenses, 60);
    postNative("ready");
  });
})();
