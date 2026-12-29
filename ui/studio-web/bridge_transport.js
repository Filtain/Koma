// Koma Desktop Studio — Cross-Platform WebView Bridge Transport
// Abstracts macOS WKWebView (`webkit.messageHandlers.chromafilm` + `chromafilm://app`)
// and Windows WebView2 (`chrome.webview.postMessage` + `https://koma.local`).
(() => {
  const version = 1;
  let catalogSerial;
  function detectPlatform() {
    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.chromafilm) {
      return "macos";
    }
    if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === "function") {
      return "windows";
    }
    return "browser";
  }

  if (typeof document !== "undefined" && document.documentElement?.dataset) {
    document.documentElement.dataset.platform = detectPlatform();
  }

  function resolveAssetOrigin(platform) {
    if (typeof window.__KOMA_ASSET_ORIGIN__ === "string" && window.__KOMA_ASSET_ORIGIN__.length > 0) {
      return window.__KOMA_ASSET_ORIGIN__.replace(/\/+$/, "");
    }
    if (platform === "windows") return "https://koma.local";
    return "chromafilm://app";
  }

  function post(action, payload = {}) {
    const msg = { ...(payload && typeof payload === "object" ? payload : {}), action, protocol: version };
    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.chromafilm) {
      window.webkit.messageHandlers.chromafilm.postMessage(msg);
      return true;
    }
    if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === "function") {
      if (catalogSerial !== undefined) msg.catalogSerial = catalogSerial;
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

  // Events and editor commands are distinct surfaces. Both native hosts use
  // this receiver, so platform-specific transport cannot change the dispatch.
  function receive(data) {
    if (!data || typeof data !== "object" || (data.protocol != null && data.protocol !== version)) return false;
    const api = window.ChromaNative;
    const {method, payload} = data;
    if (!api || typeof method !== "string" || !/^on[A-Z]/.test(method) ||
        !Object.prototype.hasOwnProperty.call(api, method) || typeof api[method] !== "function") return false;
    if (method === "onEngineReady" && Number.isSafeInteger(payload?.catalogSerial)) catalogSerial = payload.catalogSerial;
    api[method](payload);
    return true;
  }

  if (window.chrome?.webview?.addEventListener) {
    window.chrome.webview.addEventListener("message", event => receive(event?.data));
  }

  window.KomaBridge = Object.freeze({
    get platform() { return detectPlatform(); },
    get assetOrigin() { return resolveAssetOrigin(detectPlatform()); },
    version,
    isNative,
    receive,
    post,
    url,
  });
})();
