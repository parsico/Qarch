'use strict';
const tabs = [...document.querySelectorAll('[data-screen]')];
const panel = document.querySelector('#screen-panel');
const shot = document.querySelector('#screen-image');
function selectScreen(tab) {
  for (const item of tabs) {
    const active = item === tab;
    item.setAttribute('aria-selected', String(active));
    item.tabIndex = active ? 0 : -1;
  }
  panel.setAttribute('aria-labelledby', tab.id);
  shot.src = 'assets/' + tab.dataset.screen + '.png';
  shot.alt = 'Qarch ' + tab.dataset.screen + ' screen with demo data';
}
for (const tab of tabs) {
  tab.addEventListener('click', () => selectScreen(tab));
  tab.addEventListener('keydown', event => {
    let index = tabs.indexOf(tab);
    if (event.key === 'ArrowRight') index = (index + 1) % tabs.length;
    else if (event.key === 'ArrowLeft') index = (index + tabs.length - 1) % tabs.length;
    else if (event.key === 'Home') index = 0;
    else if (event.key === 'End') index = tabs.length - 1;
    else return;
    event.preventDefault();
    selectScreen(tabs[index]);
    tabs[index].focus();
  });
}
// Keep working GitHub links even when the API is unavailable or rate-limited.
async function loadRelease() {
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), 6000);
  try {
    const response = await fetch('https://api.github.com/repos/parsico/Qarch/releases?per_page=30', {
      signal: controller.signal, headers: { Accept: 'application/vnd.github+json' }
    });
    if (!response.ok) return;
    const release = (await response.json()).find(r => !r.draft && !r.prerelease && r.assets?.some(a => /setup.*\.exe$/i.test(a.name)));
    if (!release) return;
    const version = typeof release.tag_name === 'string' ? release.tag_name.slice(0, 30) : '';
    if (version) document.querySelector('#release-version').textContent = version + ' · Windows x64';
    const installer = (release.assets || []).find(asset => /setup.*\.exe$/i.test(asset.name));
    if (installer) {
      const url = new URL(installer.browser_download_url);
      if (url.origin === 'https://github.com' && url.pathname.startsWith('/parsico/Qarch/releases/download/')) {
        document.querySelectorAll('.windows-download').forEach(link => { link.href = url.href; });
        document.querySelector('#release-detail').textContent = version + ' · ' + (installer.size / 1048576).toFixed(1) + ' MB · GitHub Releases';
      }
    }
  } catch { /* The static release links remain usable. */ }
  finally { clearTimeout(timeout); }
}
loadRelease();
