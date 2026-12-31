// 淺白: every colour rule is repeated under html.t-light with the greys flipped (white text to dark, dark glass to
// white). Saturated colours and images stay as they are. The island stays black, so it never calls this.
function lightLook(on) {
  document.documentElement.classList.toggle('t-light', on);
  if (!on || document.getElementById('lightCss')) return;
  const COLOR = /#[0-9a-fA-F]{3,8}\b|rgba?\([^()]*\)|\bwhite\b|\bblack\b/g;
  const parse = (t) => {
    if (t === 'white') return [255, 255, 255, 1];
    if (t === 'black') return [0, 0, 0, 1];
    if (t[0] === '#') { let h = t.slice(1); if (h.length < 6) h = h.replace(/./g, '$&$&'); const n = (i) => parseInt(h.slice(i, i + 2), 16); return [n(0), n(2), n(4), h.length === 8 ? n(6) / 255 : 1]; }
    const p = t.slice(t.indexOf('(') + 1, -1).split(/[,\/ ]+/).filter(Boolean).map(parseFloat);
    return p.length < 3 || p.some(isNaN) ? null : [p[0], p[1], p[2], p.length > 3 ? p[3] : 1];
  };
  const vivid = (c) => Math.max(c[0], c[1], c[2]) - Math.min(c[0], c[1], c[2]) > 48;
  const flip = (value, prop) => value.replace(COLOR, (t) => {
    const c = parse(t); if (!c || vivid(c) || c[3] === 0) return t;
    const lum = (c[0] + c[1] + c[2]) / 3;
    if (!/settings/.test(location.pathname) && /^(background|--tile$)/.test(prop) && lum > 90 && c[3] < .6) return 'rgba(118,118,128,' + (c[3] < .2 ? .13 : .2) + ')';   // faint fills become the pale iOS grey on a white card
    const isFill = /^(background|--card|--tile|--bg)/.test(prop);
    if (prop === 'background-image' && lum > 128) return t;          // white sheen stays a sheen
    let v = Math.round(255 - lum), a = c[3];
    if (isFill && lum < 90 && a >= .7) v = Math.round(255 - lum * .5);   // a solid dark button becomes a pale one, not a mid grey
    if (isFill && lum < 90 && a > .12 && a < .7) a = Math.min(.66, a + .16);   // dark glass becomes frosted white
    return 'rgba(' + v + ',' + v + ',' + Math.min(255, v + 3) + ',' + +a.toFixed(3) + ')';
  });
  const split = (s, sep) => { const out = []; let d = 0, cur = ''; for (const ch of s) { if (ch === '(') d++; else if (ch === ')') d--; if (ch === sep && !d) { out.push(cur); cur = ''; } else cur += ch; } out.push(cur); return out; };
  const scope = (sel) => split(sel, ',').map((x) => x.trim()).map((x) => /^(html|:root)\b/.test(x) ? x.replace(/^(html|:root)/, 'html.t-light') : 'html.t-light ' + x).join(', ');
  const walk = (rules) => {
    let out = '';
    for (const r of rules) {
      if (r.media && r.cssRules) { out += '@media ' + r.media.mediaText + ' {' + walk(r.cssRules) + '}\n'; continue; }
      if (!r.selectorText || r.selectorText.includes('t-light') || r.selectorText.includes('lg-set')) continue;   // light values written by hand are already right (liquid glass settings rules bring their own)
      if (/::after|slider-thumb/.test(r.selectorText)) continue;   // switch and slider knobs stay white
      const body = r.cssText.slice(r.cssText.indexOf('{') + 1, r.cssText.lastIndexOf('}'));
      const decls = split(body, ';').map((d) => { const i = d.indexOf(':'); return i < 0 ? null : [d.slice(0, i).trim(), d.slice(i + 1).trim()]; }).filter(Boolean);
      // text on a coloured button stays as it is, and so do switch and slider knobs
      const keep = /::after|slider-thumb/.test(r.selectorText) || decls.some(([p, v]) => /^background/.test(p) && ((v.match(COLOR) || []).some((t) => { const c = parse(t); return c && vivid(c) && c[3] > .5; }) || /var\(--acc/.test(v)));
      let css = '';
      for (const [p, v] of decls) {
        if (p === 'text-shadow') css += 'text-shadow: none; ';
        else if (p === 'filter' && /drop-shadow/.test(v)) css += 'filter: none; ';   // a dark halo around the glyph on a light bar
        else if (/^(color$|background|border(?!-radius)|outline|fill$|stroke$|caret-color$|--)/.test(p)) css += p + ': ' + (keep && !/^background/.test(p) ? v : flip(v, p)) + '; ';
      }
      if (css) out += scope(r.selectorText) + ' { ' + css + '}\n';
    }
    return out;
  };
  let css = '';
  for (const sh of document.styleSheets) { try { css += walk(sh.cssRules); } catch {} }
  const el = document.createElement('style'); el.id = 'lightCss'; el.textContent = css + LIGHT_EXTRA;
  document.head.appendChild(el);
  // iOS sliders: the part left of the knob is filled (values are also set from script, so look again now and then)
  const fill = (i) => { const min = +i.min || 0, max = i.max === '' ? 100 : +i.max, p = max > min ? (i.value - min) / (max - min) * 100 : 0; i.style.setProperty('--fill', p + '%'); };
  const all = () => { if (document.documentElement.classList.contains('t-light')) document.querySelectorAll('input[type=range]').forEach(fill); };
  addEventListener('input', (e) => { if (e.target.type === 'range') fill(e.target); }, true);
  all(); setInterval(all, 400);
}
const LIGHT_EXTRA = `
html.t-light body { color: #1d1d1f; }
html.t-light input[type=range] { background: linear-gradient(to right, #007aff var(--fill, 0%), #e4e4ea var(--fill, 0%)) !important; }
html.t-light input[type=range]::-webkit-slider-thumb { background: #fff !important; box-shadow: 0 1px 5px rgba(0,0,0,.28), 0 0 0 .5px rgba(0,0,0,.08) !important; }
html.t-light .wsize-bar { background: #f0f0f3 !important; border-color: transparent !important; }
html.t-light .wsize-bar button { color: #8e8e93 !important; background: transparent !important; box-shadow: none !important; }
html.t-light .wsize-bar button.on { color: #007aff !important; background: #fff !important; box-shadow: 0 1px 4px rgba(0,0,0,.14) !important; }
html.t-light .wd-info { background: #f0f0f3 !important; border-color: transparent !important; color: #007aff !important; }
html.t-light .wx-sun { color: #ffa800; fill: #ffb300; }
html.t-light .wx-cloud { color: #8fa6c2; fill: #8fa6c2; }
html.t-light .wx-drop { color: #2f8cff; fill: #2f8cff; }
html.t-light .wx-bolt { color: #ffa800; fill: #ffb300; }
html.t-light .snap-grp { background: rgba(120,120,132,.20) !important; border-color: rgba(255,255,255,.35) !important; }
/* solid white cards and panels, like an iOS widget: no see-through grey, dark heavy text */
html.t-light .card.glass, html.t-light .card[data-wid], html.t-light .panel { background: #fff !important; border-color: transparent !important; backdrop-filter: none !important; -webkit-backdrop-filter: none !important; box-shadow: none !important; color: #111 !important; }
html.t-light .card[data-wid] { border-radius: 28px !important; }
html.t-light .card.glass::before, html.t-light .card.glass::after, html.t-light .panel::before { display: none !important; }
html.t-light .fd-name, html.t-light .card h3 { font-weight: 700 !important; color: #111 !important; }
html.t-light .wt-tabs, html.t-light .fd-items { background: #f0f0f3 !important; }
html.t-light .wt-tabs button { color: #6d6d72 !important; background: transparent !important; }
html.t-light .wt-tabs button.on { background: #fff !important; color: #111 !important; box-shadow: 0 1px 4px rgba(0,0,0,.14) !important; }
html.t-light .wt-btns button:not(.pri):not(.stop):not(#wtTmrStop) { background: #f0f0f3 !important; color: #111 !important; }

/* menu bar popups sit on top of the white widget cards: stay white, a wide soft shadow all round lifts them off */
html.t-light .panel, html.t-light #lmenu { background: #fff !important; border: 1px solid rgba(0,0,0,.12) !important; box-shadow: 0 0 0 1px rgba(0,0,0,.04), 0 6px 34px rgba(0,0,0,.42), 0 2px 10px rgba(0,0,0,.2) !important; }
/* the bar and the Dock are white like the widget cards */
html.t-light #bar { background: rgba(255,255,255,.96) !important; border-bottom-color: rgba(0,0,0,.08) !important; }
html.t-light #dockBg { background: rgba(255,255,255,.96) !important; border-color: rgba(0,0,0,.08) !important; backdrop-filter: none !important; }
/* inside an open folder: white tiles with a firm edge on the grey tray, or the empty "+" slot cannot be seen */
html.t-light .fd .fd-items { box-shadow: inset 0 0 0 1px rgba(0,0,0,.14) !important; }
html.t-light .fd .fd-items .fd-ph { background: #fff !important; box-shadow: 0 0 0 1px rgba(0,0,0,.18), 0 2px 6px rgba(0,0,0,.14) !important; }
html.t-light .fd .fd-items .fd-ph.fd-plus { border: 1.5px dashed rgba(0,0,0,.42) !important; box-shadow: 0 2px 6px rgba(0,0,0,.10) !important; color: #111 !important; }
`;
