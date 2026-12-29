// A transport acknowledgement is not a SQLite commit. Keep the exact edit
// snapshot until the writer takes responsibility, including across photo changes.
(() => {
  function create({ post, status, language, timeout = 6000 }) {
    const outstanding = new Map();
    let failure = false;
    let protectedByLog = false;
    let delayed = false;
    let dirty = false;
    let dismiss;
    const english = () => language() === "en";
    function paint(state = "") {
      clearTimeout(dismiss);
      const retry = delayed || failure;
      const pending = dirty || outstanding.size;
      status.hidden = false;
      status.dataset.state = retry ? "failed" : pending ? "saving" : "saved";
      status.disabled = !retry;
      if (retry) {
        status.textContent = protectedByLog && !delayed
          ? (english() ? "Recovery copy saved · Retry" : "已写入恢复记录 · 重试保存")
          : (english() ? "Save unconfirmed · Retry" : "保存未确认 · 点击重试");
      } else if (pending) {
        status.textContent = english() ? "Saving…" : "保存中…";
      } else {
        status.textContent = state === "recovered"
          ? (english() ? "Edits recovered" : "已恢复上次编辑")
          : (english() ? "Saved" : "已保存");
        dismiss = setTimeout(() => { status.hidden = true; }, state === "recovered" ? 4000 : 1400);
      }
    }
    function send(entry) {
      clearTimeout(entry.timer);
      entry.timer = setTimeout(() => {
        entry.late = true;
        delayed = true;
        paint();
      }, timeout);
      try { post("saveEdit", entry.payload); }
      catch (_) { entry.late = delayed = true; paint(); }
    }
    function submit(payload) {
      dirty = false;
      const entry = { payload: JSON.parse(JSON.stringify(payload)), late: false };
      outstanding.set(payload.request, entry);
      paint();
      send(entry);
    }
    function acknowledge(result) {
      if (!result || !["saved", "failed", "recovered"].includes(result.state)) return;
      if (result.request) {
        const entry = outstanding.get(result.request);
        if (!entry || entry.payload.photoId !== result.photoId) return;
        clearTimeout(entry.timer);
        outstanding.delete(result.request);
      }
      delayed = Array.from(outstanding.values()).some(e => e.late);
      failure = result.state === "failed";
      protectedByLog = result.durable === true;
      paint(result.state);
    }
    function retry() {
      for (const entry of outstanding.values()) send(entry);
      post("retrySaves", {});
    }
    status.addEventListener("click", retry);
    return Object.freeze({
      submit, acknowledge, retry,
      markDirty() { if (!dirty) { dirty = true; paint(); } },
      barrier() { return Array.from(outstanding.values(), e => e.payload); },
      pending() { return dirty || failure || outstanding.size > 0; }
    });
  }
  window.KomaSaves = Object.freeze({ create });
})();
