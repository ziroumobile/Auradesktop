// Click-through helper: window ignores the mouse except over elements marked [data-hit].
// Click-through helper: the page tells the main process which rectangles ([data-hit] elements) should catch the mouse.
function enableHitTest() {
  let last = '';
  const send = () => {
    if (window.__dgDragFull) {
      const fr = [[0, 0, innerWidth, innerHeight]];
      const k = JSON.stringify(fr); if (k !== last) { last = k; window.dg.hitRects(fr); }
      return;
    }
    const rs = [];
    document.querySelectorAll('[data-hit]').forEach((el) => {
      const cs = getComputedStyle(el); if (cs.display === 'none' || cs.visibility === 'hidden' || cs.pointerEvents === 'none') return;
      const r = el.getBoundingClientRect(), hx = +el.dataset.hitX || 0; if (r.width > 0 && r.height > 0) rs.push([Math.round(r.left - hx), Math.round(r.top - (+el.dataset.hitUp || 0)), Math.round(r.right + hx), Math.round(r.bottom)]);
    });
    const k = JSON.stringify(rs); if (k !== last) { last = k; window.dg.hitRects(rs); }
  };
  window.dgSendHits = send;
  new MutationObserver(send).observe(document.documentElement, { subtree: true, attributes: true, childList: true, attributeFilter: ['class', 'style'] });
  for (const ev of ['transitionend', 'animationend', 'resize']) addEventListener(ev, send, true);
  setInterval(send, 500); send();
}
const pad = (n) => String(n).padStart(2, '0');
const fmtTime = (s) => `${Math.floor(s / 60)}:${pad(Math.floor(s % 60))}`;

// ---- Liquid Glass body: the shared (tiny) wallpaper, positioned so each surface shows the part of the desktop behind it.
let WALL = null, GLASS_ON = true, LIVEGLASS = false; // GLASS_ON false: the page is out of sight, no glass work at all
function setGlassActive(on) { if (GLASS_ON === on) return; GLASS_ON = on; document.body.classList.toggle('paused', !on); if (on) { loadWall(); repaintGlass(); } }
function glassPos(el) {
  if (!WALL || !(document.body.classList.contains('t-glass') || document.body.classList.contains('t-gaussian'))) { el.style.removeProperty('--wpos'); el.style.removeProperty('--wsize'); return; }
  let x = 0, y = 0, n = el;
  if (el.id === 'pv' || getComputedStyle(el).position === 'fixed') { x = el.offsetLeft; y = el.offsetTop; } // its final place, not the rectangle in the middle of its open/move animation
  else if (el.offsetParent) { while (n) { x += n.offsetLeft; y += n.offsetTop; n = n.offsetParent; } } else { const r = el.getBoundingClientRect(); x = r.left; y = r.top; }
  el.style.setProperty('--wsize', WALL.dw + 'px ' + WALL.dh + 'px');
  el.style.setProperty('--wpos', (WALL.wx - WALL.dx + 0 - x - 0 >= -1e9 ? -(x + WALL.wx - WALL.dx) : 0) + 'px ' + -(y + WALL.wy - WALL.dy) + 'px');
}
function repaintGlass() { if (!GLASS_ON) return; document.querySelectorAll('.glass, .panel, #bar').forEach(glassPos); }
// widgets over a live wallpaper: the cards get native blur backers, so the page lets go of the wallpaper picture and paints only tint, ink and rim
function setLiveGlass(on) {
  on = !!on; if (LIVEGLASS === on) return; LIVEGLASS = on; document.body.classList.toggle('live-glass', on);
  if (on) { document.documentElement.style.removeProperty('--wall'); if (wallBlob) { URL.revokeObjectURL(wallBlob); wallBlob = null; } WALL = null; wallUrl = ''; wallPre = null; repaintGlass(); }
  else if (GLASS_ON && (document.body.classList.contains('t-glass') || document.body.classList.contains('t-gaussian'))) loadWall();
}
// frames can arrive several times a second: one load at a time, the newest wins; blob URLs instead of huge data: strings
let wallBusy = false, wallAgain = false, wallBlob = null, wallUrl = '', wallPre = null;
async function loadWall() {
  if (window.NOWALL || LIVEGLASS || !GLASS_ON) return; // menu bar / Dock / widgets over a live wallpaper: the live blur is native, no wallpaper layer
  if (wallBusy) { wallAgain = true; return; } wallBusy = true;
  const done = () => { wallBusy = false; if (wallAgain) { wallAgain = false; loadWall(); } };
  const r = await window.dg.wall.get().catch(() => null); if (!r || !r.url) { wallBusy = false; WALL = null; document.documentElement.style.removeProperty('--wall'); return repaintGlass(); } if (!r || !r.url) { WALL = null; document.documentElement.style.removeProperty('--wall'); return repaintGlass(); }
  if (WALL && wallUrl === r.url) { WALL = r; repaintGlass(); return done(); } // same picture: only the position can have changed
  const img = new Image();
  img.onload = () => (window.requestIdleCallback || ((f) => setTimeout(f, 0)))(() => { // the pages share one renderer thread: the canvas work waits for an idle moment
    // Apple's glass is clear: the wallpaper only lightly blurred (the page scales it back up, so it stays aligned)
    const W0 = 1920, H0 = Math.round(W0 * r.dh / r.dw), m = 6, cv = document.createElement('canvas'); cv.width = W0; cv.height = H0; const cx = cv.getContext('2d');
    { const ia = img.width / img.height, da = r.dw / r.dh; let sx = 0, sy = 0, sw = img.width, sh = img.height; if (ia > da) { sw = img.height * da; sx = (img.width - sw) / 2; } else { sh = img.width / da; sy = (img.height - sh) / 2; } cx.filter = 'saturate(1.2) brightness(1.04)'; cx.drawImage(img, sx, sy, sw, sh, 0, 0, W0, H0); cx.filter = 'blur(1px) saturate(1.2) brightness(1.04)'; cx.drawImage(img, sx, sy, sw, sh, 0, 0, W0, H0); } // cover-crop to the display's shape
    cv.toBlob((b) => {
      if (!b) return done();
      // switch only once the new picture is decoded (no blank frame), and let go of the old one well after that
      const u = URL.createObjectURL(b), pre = new Image(); pre.src = u;
      (pre.decode ? pre.decode() : Promise.resolve()).catch(() => {}).then(() => {
        document.documentElement.style.setProperty('--wall', 'url(' + u + ')');
        const old = wallBlob; wallBlob = u; wallPre = pre; WALL = r; wallUrl = r.url; repaintGlass();
        if (old) setTimeout(() => URL.revokeObjectURL(old), 3000);
        done();
      });
    }, 'image/jpeg', .9);
  }, { timeout: 500 });
  img.onerror = done;
  img.src = r.url;
}
// Follow the chosen look (淺黑 / 高斯模糊 / 液態玻璃-黑 / 液態玻璃-白) on every overlay page.
(function () {
  const isG = (t) => t === 'glass' || t === 'glass-white' || t === 'gaussian';
  const apply = (t) => { if (t === 'light' && !/island/.test(location.pathname)) lightLook(true); else lightLook(false); document.body.classList.remove('t-dark', 't-glass', 't-glass-white', 't-gaussian'); document.body.classList.add(t === 'glass-white' ? 't-glass-white' : t === 'glass' ? 't-glass' : t === 'gaussian' ? 't-gaussian' : 't-dark'); if (isG(t) && !WALL) loadWall(); else repaintGlass(); };
  const go = () => {
    apply('dark'); if (!window.dg) return;
    dg.cfg.all().then((c) => apply(c.uiTheme)); dg.cfg.onChange((k, v) => { if (k === 'uiTheme') apply(v); });
    dg.wall.onChange(() => { if (GLASS_ON && (document.body.classList.contains('t-glass') || document.body.classList.contains('t-glass-white') || document.body.classList.contains('t-gaussian'))) loadWall(); }); // keep the old picture until the new one is ready (no flash)
    addEventListener('resize', repaintGlass);
  };
  document.body ? go() : document.addEventListener('DOMContentLoaded', go);
})();

