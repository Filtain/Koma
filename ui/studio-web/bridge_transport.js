// Koma Desktop Studio — Cross-Platform WebView Bridge Transport
// Abstracts macOS WKWebView (`webkit.messageHandlers.chromafilm` + `chromafilm://app`)
// and Windows WebView2 (`chrome.webview.postMessage` + `https://koma.local`).
(() => {
  function detectPlatform() {
    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.chromafilm) {
      return "macos";
    }
    if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === "function") {
      return "windows";
    }
    return "browser";
  }

  function resolveAssetOrigin(platform) {
    if (typeof window.__KOMA_ASSET_ORIGIN__ === "string" && window.__KOMA_ASSET_ORIGIN__.length > 0) {
      return window.__KOMA_ASSET_ORIGIN__.replace(/\/+$/, "");
    }
    if (platform === "windows") return "https://koma.local";
    return "chromafilm://app";
  }

  function post(action, payload = {}) {
    const msg = { action, ...(payload && typeof payload === "object" ? payload : {}) };
    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.chromafilm) {
      window.webkit.messageHandlers.chromafilm.postMessage(msg);
      return true;
    }
    if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === "function") {
      window.chrome.webview.postMessage(msg);
      return true;
    }
    if (typeof window.__komaBridgeFallback === "function") {
      window.__komaBridgeFallback(msg);
      return true;
    }
    return false;
  }

  function url(route, params) {
    const platform = detectPlatform();
    const origin = resolveAssetOrigin(platform);
    const cleanRoute = String(route || "").replace(/^\/+/, "");
    const base = `${origin}/${cleanRoute}`;
    if (!params) return base;
    if (typeof params === "string") {
      const q = params.replace(/^\?/, "");
      return q ? `${base}?${q}` : base;
    }
    const qs = [];
    for (const [k, v] of Object.entries(params)) {
      if (v === undefined || v === null || v === "") continue;
      qs.push(`${encodeURIComponent(k)}=${encodeURIComponent(String(v))}`);
    }
    return qs.length ? `${base}?${qs.join("&")}` : base;
  }

  function isNative() {
    const p = detectPlatform();
    return p === "macos" || p === "windows";
  }

  // Forward Windows WebView2 host-to-web JSON events into window.ChromaUI callbacks.
  if (window.chrome && window.chrome.webview && typeof window.chrome.webview.addEventListener === "function") {
    window.chrome.webview.addEventListener("message", (event) => {
      const data = event && event.data;
      if (!data || typeof data !== "object") return;
      const fn = data.method && window.ChromaUI && window.ChromaUI[data.method];
      if (typeof fn === "function") {
        fn(data.payload);
      }
    });
  }

  window.KomaBridge = Object.freeze({
    get platform() { return detectPlatform(); },
    get assetOrigin() { return resolveAssetOrigin(detectPlatform()); },
    isNative,
    post,
    url,
  });
})();
