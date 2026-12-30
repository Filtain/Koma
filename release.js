// Static links remain usable offline, without JS, and when GitHub is unavailable.
(() => {
  if (location.protocol !== 'https:') return;
  const repo = 'https://github.com/Filtain/Koma/releases';
  const fallback = document.querySelector('[data-version]').textContent;
  const key = 'koma:release:v2';
  const older = (version, floor) => {
    const a = version.split('.').map(Number);
    const b = floor.split('.').map(Number);
    const i = a.findIndex((part, j) => part !== b[j]);
    return i !== -1 && a[i] < b[i];
  };

  function parse(data) {
    if (data?.draft !== false || data.prerelease !== false || !Array.isArray(data.assets)) return;
    const tag = data.tag_name;
    if (typeof tag !== 'string' || !/^v\d{1,6}\.\d{1,6}\.\d{1,6}$/.test(tag)) return;
    const version = tag.slice(1);
    if (older(version, fallback)) return;
    const asset = name => data.assets.find(a =>
      a?.name === name && a.state === 'uploaded' && Number.isSafeInteger(a.size) &&
      a.size > 0 && a.browser_download_url === repo + '/download/' + tag + '/' + name);
    const macos = asset('Koma-' + version + '-macOS-arm64.zip');
    const windows = asset('Koma-' + version + '-Windows-x64.zip');
    const checksums = asset('SHA256SUMS');
    if (!(macos && windows && checksums)) return;
    return {version, macos, windows, checksums};
  }

  function show(release) {
    const each = (selector, fn) => document.querySelectorAll(selector).forEach(fn);
    each('[data-version]', el => el.textContent = release.version);
    each('[data-size]', el => el.textContent = Math.round(release[el.dataset.size].size / 1048576) + ' MiB');
    each('[data-download]', el => el.href = release[el.dataset.download].browser_download_url);
    each('[data-checksums]', el => el.href = release.checksums.browser_download_url);
    each('[data-notes]', el => el.href = repo + '/tag/v' + release.version);
    each('[data-signing]', el => el.hidden = release.version !== fallback);
  }

  async function update() {
    try {
      const entry = JSON.parse(localStorage.getItem(key));
      const age = Date.now() - entry?.time;
      if (age >= 0 && age < 15 * 60 * 1000) {
        const cached = parse(entry.data);
        if (cached) return show(cached);
      }
    } catch { /* Browsers can disable storage. */ }

    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 4000);
    try {
      const res = await fetch('https://api.github.com/repos/Filtain/Koma/releases/latest', {
        signal: controller.signal, cache: 'no-store', credentials: 'omit', referrerPolicy: 'no-referrer', redirect: 'error'
      });
      if (!res.ok) return;
      const release = parse(await res.json());
      if (!release) return;
      show(release);
      const data = {
        tag_name: 'v' + release.version, draft: false, prerelease: false,
        assets: [release.macos, release.windows, release.checksums].map(
          ({name, state, size, browser_download_url}) => ({name, state, size, browser_download_url}))
      };
      localStorage.setItem(key, JSON.stringify({time: Date.now(), data}));
    } catch { /* Use the embedded release if the request fails. */ }
    finally { clearTimeout(timer); }
  }
  update();
})();
