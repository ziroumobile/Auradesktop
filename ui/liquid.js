// Liquid Glass (液態玻璃): each surface draws its own copy of what is behind it, bent at the rim as measured on iOS.
window.Liquid = (() => {
  const cv = document.createElement('canvas'), gl = cv.getContext('webgl2', { premultipliedAlpha: true, preserveDrawingBuffer: true });
  if (!gl) return null;
  const prog = gl.createProgram();
  const part = (type, src) => { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); gl.attachShader(prog, s); };
  part(gl.VERTEX_SHADER, '#version 300 es\nvoid main(){vec2 v=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(v*2.-1.,0,1);}');
  part(gl.FRAGMENT_SHADER, `#version 300 es
precision highp float;
uniform sampler2D tex; uniform vec2 size, at; uniform vec4 img, veil; uniform float dpr, rad, turn, B, A, light, blur, lod;
out vec4 o;
float box(vec2 p,float r){vec2 h=size*.5,d=abs(p-h)-h+r;return length(max(d,0.))+min(max(d.x,d.y),0.)-r;}
float sdf(vec2 p){return box(p,rad);}
vec3 tap(vec2 p){return textureLod(tex,(at+p-img.xy)/img.zw,lod).rgb;}
vec3 bg(vec2 p){if(blur<=0.)return tap(p);vec2 d=vec2(blur,-blur);return (tap(p)*2.+tap(p+d.xx)+tap(p-d.xx)+tap(p+d)+tap(p-d))/6.;}
vec4 look(vec2 p){
  float d=sdf(p); if(d>0.)return vec4(0);
  vec2 e=vec2(.5,0);
  // the bend turns around a rounder corner than the outline, or a tight corner would crease
  vec2 nr=normalize(vec2(box(p+e.xy,turn)-box(p-e.xy,turn),box(p+e.yx,turn)-box(p-e.yx,turn))+1e-6);
  float depth=-d,t=clamp(depth/B,0.,1.);
  // the sample comes from further inside, A*(1-d/B)^4: steep enough to fold the picture back at the rim
  vec2 sp=p-nr*A*pow(1.-t,4.);
  vec3 c=bg(sp);
  if(light<.5){float b=.8;c=(c*2.+bg(sp+vec2(b,b))+bg(sp-vec2(b,b))+bg(sp+vec2(b,-b))+bg(sp-vec2(b,-b)))/6.;}
  c=clamp(mix(vec3(dot(c,vec3(.2126,.7152,.0722))),c,light>.5?1.75:1.45),0.,1.);
  c=light>.5?c*.62+.37:c*.76+.09;
  c=mix(c,veil.rgb,veil.a);
  float side=abs(dot(nr,normalize(vec2(-.35,-.94)))),px=depth*1.5;
  c+=(1.-smoothstep(.6,2.4,px))*(.08+.34*side*side);
  if(px<1.2)c*=.72+.28*side;
  c+=.07*pow(1.-t,3.)*side;
  c*=1.-.12*(1.-smoothstep(.5,2.,px))*(1.-side);
  return vec4(clamp(c,0.,1.),1);
}
void main(){
  vec2 p=vec2(gl_FragCoord.x,size.y*dpr-gl_FragCoord.y)/dpr, q=vec2(.25)/dpr;
  o=(look(p-q)+look(p+q)+look(p+vec2(q.x,-q.y))+look(p+vec2(-q.x,q.y)))*.25;
}`);
  gl.linkProgram(prog); if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return null;
  gl.useProgram(prog);
  const U = (n) => gl.getUniformLocation(prog, n);
  gl.bindTexture(gl.TEXTURE_2D, gl.createTexture());
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.MIRRORED_REPEAT);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.MIRRORED_REPEAT);
  const max = gl.getParameter(gl.MAX_TEXTURE_SIZE);
  let width = 0;
  return {
    // the picture every surface of this page looks through; false when the GPU cannot take it
    source(im) {
      const w = im.naturalWidth || im.width, h = im.naturalHeight || im.height; if (!w || w > max || h > max) return false;
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, im); gl.generateMipmap(gl.TEXTURE_2D); width = w; return true;
    },
    // draws a w x h pane whose top left corner sits at `at`, the picture lying at img = [x,y,w,h]; returns the shared canvas
    render({ w, h, at, img, light, rad, veil = [0, 0, 0, 0], blur = 0 }) {
      const dpr = window.devicePixelRatio || 1, r = Math.min(rad, w / 2, h / 2), base = Math.min(46, w / 2, h / 2);
      cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); gl.viewport(0, 0, cv.width, cv.height);
      gl.uniform2f(U('size'), w, h); gl.uniform2f(U('at'), at[0], at[1]); gl.uniform4f(U('img'), ...img); gl.uniform4f(U('veil'), ...veil);
      gl.uniform1f(U('dpr'), dpr); gl.uniform1f(U('rad'), r); gl.uniform1f(U('turn'), Math.max(r, Math.min(base * .7, w / 2, h / 2)));
      gl.uniform1f(U('B'), base * .7); gl.uniform1f(U('A'), base * .8); gl.uniform1f(U('light'), light ? 1 : 0);
      gl.uniform1f(U('blur'), blur); gl.uniform1f(U('lod'), blur > 0 ? Math.max(0, Math.log2(4 * width / (img[2] * dpr))) : 0);   // the same softness as the native pane
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      return cv;
    },
    // keeps `el.lgCv`, a canvas under the element's content, up to date (the element needs its own stacking context)
    under(el, key, opt) {
      if (!el.lgCv || el.lgCv.parentNode !== el) { el.lgCv = document.createElement('canvas'); el.lgCv.className = 'lg-cv'; el.prepend(el.lgCv); el.lgKey = ''; }
      if (key === el.lgKey) return; el.lgKey = key;
      this.render(opt);
      const c = el.lgCv; if (c.width !== cv.width || c.height !== cv.height) { c.width = cv.width; c.height = cv.height; }   // video redraws every frame: keep the buffer
      c.style.width = opt.w + 'px'; c.style.height = opt.h + 'px';
      const g = c.getContext('2d'); g.clearRect(0, 0, c.width, c.height); g.drawImage(cv, 0, 0);
    },
    drop(el) { if (el.lgCv) { el.lgCv.remove(); el.lgCv = null; } },
  };
})();

// ---- the settings window and the menu bar's popups (the widget page drives the cards itself)
(() => {
  const page = /settings/.test(location.pathname) ? 'settings' : /menubar/.test(location.pathname) ? 'menubar' : /dock/.test(location.pathname) ? 'dock' : '';
  if (!page || !window.dg) return;
  const style = document.createElement('style');
  style.textContent = `
    .lg-cv { position: absolute !important; left: -1px !important; top: -1px !important; z-index: -1 !important; pointer-events: none; max-width: none; margin: 0 !important; }
    html.lg-light body.lg-mode, html.lg-light body.lg-mode * { text-shadow: none !important; }
    /* settings: see-through like the clear glass it grew from; the live panes are a native window underneath */
    html.lg-on-set, html body.lg-set.lg-mode { background: transparent !important; }
    body.lg-set.lg-mode nav { background: transparent !important; backdrop-filter: none !important; }   /* one sheet with the rest of the window */
    html body.lg-set.lg-mode .card, html body.lg-set.lg-mode .card:hover { background: transparent !important; border-color: transparent !important; box-shadow: none !important; backdrop-filter: none !important; }
    body.lg-set.lg-mode .card::before { display: none; }
    /* the light theme paints these solid: keep them see-through there too */
    html.t-light.t-light body.lg-set.lg-mode, html.t-light.t-light body.lg-set.lg-mode nav, html.t-light.t-light body.lg-set.lg-mode .card, html.t-light.t-light body.lg-set.lg-mode .card:hover { background: transparent !important; border-color: transparent !important; box-shadow: none !important; backdrop-filter: none !important; }
    /* settings controls: tinted glass instead of flat grey (dark) */
    html body.lg-set.lg-mode .btn-reset, html body.lg-set.lg-mode .dd-btn { background: linear-gradient(180deg, rgba(255,255,255,.24), rgba(255,255,255,.13)) !important; border-color: transparent !important; color: #fff !important; box-shadow: inset 0 1px 0 rgba(255,255,255,.45), inset 0 -1px 0 rgba(255,255,255,.12), 0 2px 8px rgba(0,0,0,.22) !important; }
    html body.lg-set.lg-mode .btn-reset:hover, html body.lg-set.lg-mode .dd-btn:hover { background: linear-gradient(180deg, rgba(255,255,255,.34), rgba(255,255,255,.2)) !important; }
    html body.lg-set.lg-mode .btn-reset.pri { background: #0a84ff !important; }
    html body.lg-set.lg-mode .seg, html body.lg-set.lg-mode .subtabs, html body.lg-set.lg-mode .wsize-bar { background: rgba(0,0,0,.22) !important; border-color: transparent !important; box-shadow: inset 0 1px 3px rgba(0,0,0,.25) !important; }
    html body.lg-set.lg-mode .pill-thumb, html body.lg-set.lg-mode .seg:not(.has-thumb) button.on, html body.lg-set.lg-mode .subtabs:not(.has-thumb) button.on, html body.lg-set.lg-mode .wsize-bar button.on { background: #0a84ff !important; color: #fff !important; box-shadow: inset 0 1px 0 rgba(255,255,255,.35), 0 2px 10px rgba(10,132,255,.45) !important; }
    html body.lg-set.lg-mode input[type=checkbox]:not(:checked) { background: rgba(255,255,255,.22) !important; box-shadow: inset 0 0 0 1px rgba(255,255,255,.18) !important; }
    html body.lg-set.lg-mode input[type=checkbox]:checked { background: #30d158 !important; }
    html body.lg-set.lg-mode nav button.on { background: rgba(255,255,255,.2) !important; color: #fff !important; box-shadow: inset 0 1px 0 rgba(255,255,255,.4), 0 2px 10px rgba(0,0,0,.18) !important; }
    /* the same controls on the white glass: white pills, blue text */
    html.t-light body.lg-set.lg-mode .btn-reset, html.t-light body.lg-set.lg-mode .dd-btn { background: rgba(255,255,255,.88) !important; color: #0066d6 !important; box-shadow: inset 0 1px 0 #fff, 0 1px 2px rgba(0,0,0,.08), 0 3px 10px rgba(0,0,0,.08) !important; }
    html.t-light body.lg-set.lg-mode .btn-reset:hover, html.t-light body.lg-set.lg-mode .dd-btn:hover { background: #fff !important; }
    html.t-light body.lg-set.lg-mode .btn-reset.pri { background: #007aff !important; color: #fff !important; }
    html.t-light body.lg-set.lg-mode .seg, html.t-light body.lg-set.lg-mode .subtabs, html.t-light body.lg-set.lg-mode .wsize-bar { background: rgba(118,118,128,.16) !important; box-shadow: none !important; }
    html.t-light body.lg-set.lg-mode .seg button:not(.on), html.t-light body.lg-set.lg-mode .subtabs button:not(.on) { color: #3a3a3c !important; }
    html.t-light body.lg-set.lg-mode .pill-thumb, html.t-light body.lg-set.lg-mode .seg:not(.has-thumb) button.on, html.t-light body.lg-set.lg-mode .subtabs:not(.has-thumb) button.on, html.t-light body.lg-set.lg-mode .wsize-bar button.on { background: #fff !important; color: #007aff !important; box-shadow: 0 2px 8px rgba(0,0,0,.14) !important; }
    html.t-light body.lg-set.lg-mode .seg button.on, html.t-light body.lg-set.lg-mode .subtabs button.on { color: #007aff !important; }
    html.t-light body.lg-set.lg-mode .ic { background: rgba(255,255,255,.92) !important; color: #007aff !important; box-shadow: inset 0 1px 0 #fff, 0 2px 8px rgba(0,0,0,.08) !important; }
    html.t-light body.lg-set.lg-mode input[type=checkbox]:not(:checked) { background: rgba(120,120,128,.18) !important; box-shadow: none !important; }
    html.t-light body.lg-set.lg-mode input[type=checkbox]:checked { background: #34c759 !important; }
    html.t-light body.lg-set.lg-mode nav button.on { background: rgba(255,255,255,.85) !important; color: #007aff !important; box-shadow: 0 2px 10px rgba(0,0,0,.1) !important; }
    html body.lg-bar.lg-mode #bar.lg-pane, html body.lg-bar.lg-mode #lmenu.lg-pane, html body.lg-bar.lg-mode #tmenu.lg-pane, html body.lg-bar.lg-mode #nban.lg-pane, html body.lg-bar.lg-mode #cm.lg-pane, html body.lg-bar.lg-mode #dockBg.lg-pane, html body.lg-bar.lg-mode #pv.lg-pane { background: transparent !important; border-color: transparent !important; box-shadow: none !important; backdrop-filter: none !important; }
    html.t-light body.lg-bar.lg-mode #notifp .nc-card { background: rgba(255,255,255,.45) !important; border-color: transparent !important; box-shadow: inset 0 1px 0 rgba(255,255,255,.9) !important; }
    html.t-light body.lg-bar.lg-mode #notifp .nc-card:hover { background: rgba(255,255,255,.65) !important; }
    html body.lg-bar.lg-mode #dockBg.lg-pane::before, html body.lg-bar.lg-mode #dockBg.lg-pane::after { display: none !important; }
    /* dock cards on the white glass: dark lettering */
    html.lg-light body.lg-bar.lg-mode #cm, html.lg-light body.lg-bar.lg-mode #cm .t, html.lg-light body.lg-bar.lg-mode #cm .m:not(.danger), html.lg-light body.lg-bar.lg-mode #pv, html.lg-light body.lg-bar.lg-mode #pv .hd, html.lg-light body.lg-bar.lg-mode #pv .tt { color: #1d1d1f !important; }
    html.lg-light body.lg-bar.lg-mode #cm .m:not(.danger):hover { background: rgba(0,0,0,.08) !important; }
    html.lg-light body.lg-bar.lg-mode #cm .m.danger { color: #e0342a !important; }
    html.lg-light body.lg-bar.lg-mode #cm .sp { background: rgba(0,0,0,.14) !important; }
    /* the opened list and the segmented switch: a solid frosted sheet (the text behind it showed through), capsules, one blue accent */
    html body.lg-set.lg-mode .dd-pop { background: rgba(38,40,50,.96) !important; border: 1px solid rgba(255,255,255,.14) !important; border-radius: 18px !important; padding: 6px !important; backdrop-filter: blur(30px) saturate(1.8) !important; box-shadow: inset 0 1px 0 rgba(255,255,255,.16), 0 18px 46px rgba(0,0,0,.45) !important; text-shadow: none !important; }
    html body.lg-set.lg-mode .dd-pop .dd-it { border-radius: 12px !important; color: #fff !important; background: transparent !important; }
    html body.lg-set.lg-mode .dd-pop .dd-it:hover { background: rgba(255,255,255,.1) !important; }
    html body.lg-set.lg-mode .dd-pop .dd-it.sel, html.t-light body.lg-set.lg-mode .dd-pop .dd-it.sel { background: linear-gradient(180deg, #2f95ff, #0a6cf0) !important; color: #fff !important; font-weight: 600; box-shadow: inset 0 1px 0 rgba(255,255,255,.3), 0 3px 10px rgba(10,108,240,.35) !important; }
    html.t-light body.lg-set.lg-mode .dd-pop { background: rgba(252,252,255,.97) !important; border-color: rgba(0,0,0,.06) !important; box-shadow: inset 0 1px 0 #fff, 0 18px 46px rgba(40,40,80,.22), 0 2px 8px rgba(40,40,80,.1) !important; }
    html.t-light body.lg-set.lg-mode .dd-pop .dd-it { color: #1d1d1f !important; }
    html.t-light body.lg-set.lg-mode .dd-pop .dd-it:hover { background: rgba(0,122,255,.09) !important; }
    html.t-light body.lg-set.lg-mode .dd-pop .dd-it.sel { color: #fff !important; }
    html body.lg-set.lg-mode .dd-pop .dd-it.sel .ck { stroke: #fff !important; }
    html body.lg-set.lg-mode .seg, html body.lg-set.lg-mode .subtabs, html body.lg-set.lg-mode .seg button, html body.lg-set.lg-mode .subtabs button, html body.lg-set.lg-mode .pill-thumb { border-radius: 999px !important; }
    html.t-light.t-light body.lg-set.lg-mode .seg, html.t-light.t-light body.lg-set.lg-mode .subtabs { background: rgba(255,255,255,.55) !important; box-shadow: inset 0 1px 0 #fff, inset 0 0 0 1px rgba(255,255,255,.6), 0 2px 10px rgba(40,40,80,.08) !important; }
    html.t-light.t-light body.lg-set.lg-mode .pill-thumb, html.t-light.t-light body.lg-set.lg-mode .seg:not(.has-thumb) button.on, html.t-light.t-light body.lg-set.lg-mode .subtabs:not(.has-thumb) button.on { background: linear-gradient(180deg, #2f95ff, #0a6cf0) !important; box-shadow: inset 0 1px 0 rgba(255,255,255,.35), 0 3px 10px rgba(10,108,240,.35) !important; }
    html.t-light.t-light body.lg-set.lg-mode .seg button.on, html.t-light.t-light body.lg-set.lg-mode .subtabs button.on { color: #fff !important; }
    /* menu bar popups: the glass itself is a native window right underneath, live; the page only lets it show */
    html body.lg-bar.lg-mode .lg-pane { background: transparent !important; border-color: transparent !important; box-shadow: none !important; backdrop-filter: none !important; }
  `;
  document.head.append(style);
  document.body.classList.add(page === 'settings' ? 'lg-set' : 'lg-bar');

  let wanted = false, theme = '';
  const active = () => wanted && (theme === 'glass' || theme === 'glass-white');
  const isLight = () => theme === 'glass-white';
  let litByUs = false;
  const tone = (on) => {
    const light = on && isLight();
    document.documentElement.classList.toggle('lg-light', light);
    if (page === 'dock') return;   // the dock bar keeps its own glass: only its cards turn light (rules above)
    if (light) { if (!document.documentElement.classList.contains('t-light')) window.lightLook && lightLook(true); litByUs = true; }
    else if (litByUs) { litByUs = false; if (theme !== 'light' && window.lightLook) lightLook(false); }
  };
  const load = (url) => new Promise((ok) => { const im = new Image(); im.onload = () => ok(im); im.onerror = () => ok(null); im.src = url; });
  const radius = (el) => parseFloat(getComputedStyle(el).borderTopLeftRadius) || 18;
  let start = () => {}, stop = () => {};

  if (page === 'settings') {
    let timer = 0, queued = 0, watch = null;
    const send = () => {
      queued = 0; if (!active() || !dg.lgPanes) return;
      const light = isLight(), rects = [];
      for (const el of document.querySelectorAll('.card')) {
        const r = el.getBoundingClientRect(); if (!r.width || !r.height || r.bottom < 0 || r.top > innerHeight) continue;
        rects.push({ l: r.left, t: r.top, w: r.width, h: r.height, r: radius(el), v: light ? .58 : .34, b: 4 });
        if (rects.length >= 47) break;   // the shader takes 48
      }
      // last, so that the cards win where they overlap it: the window itself
      rects.push({ l: 0, t: 0, w: innerWidth, h: innerHeight, r: 8, v: light ? .48 : .46, b: 4 });
      const k = JSON.stringify([rects, light]); if (k !== sent) { sent = k; dg.lgPanes(rects, light); }
    };
    let sent = '';
    const later = () => { if (!queued) queued = setTimeout(send, 15); };
    start = () => {
      document.documentElement.classList.add('lg-on-set'); document.body.classList.add('lg-mode'); tone(true); sent = '';
      if (!timer) timer = setInterval(later, 120); later();
    };
    stop = () => {
      clearInterval(timer); timer = 0; document.documentElement.classList.remove('lg-on-set'); document.body.classList.remove('lg-mode'); tone(false);
      if (sent && dg.lgPanes) dg.lgPanes([], false); sent = '';
    };
    addEventListener('scroll', later, true); addEventListener('resize', later);
  } else {
    // where the popups are (their final place, not a frame of the opening animation)
    const panes = () => {
      const list = [], bar = document.getElementById('bar');
      if (bar && !bar.classList.contains('tucked')) list.push(bar);   // the bar is the same glass
      const dock = page === 'dock' && document.getElementById('dock'), bg = dock && document.getElementById('dockBg');
      if (bg && !dock.classList.contains('out') && !dock.classList.contains('tucked') && !document.body.matches('.train-anim, .cross-anim')) list.push(bg);
      for (const p of document.querySelectorAll(page === 'dock' ? '#pv.show, #cm.show' : '.panel.show, #lmenu.show, #tmenu.show')) {
        list.push(p);
      }
      return list;
    };
    const marked = new Set();
    let last = '';
    const send = (rects) => { const k = JSON.stringify([rects, isLight(), innerWidth, innerHeight]); if (k !== last && dg.lgPanes) { last = k; dg.lgPanes(rects, isLight()); } };
    const sync = () => {
      if (!active()) return;
      const now = panes(), rects = [];
      for (const el of marked) if (!now.includes(el)) { marked.delete(el); el.classList.remove('lg-pane'); }
      for (const el of now) {
        marked.add(el); if (!el.classList.contains('lg-pane')) el.classList.add('lg-pane');   // add() on a present class still counts as a change: the observer would loop
        if (el.id === 'dockBg') {   // it grows under the pointer and slides: take what is on screen now
          const b = el.getBoundingClientRect();
          if (b.width > 4 && b.height > 4 && Math.min(b.width, b.height) < 220 && b.bottom > 2 && b.top < innerHeight - 2 && b.right > 2 && b.left < innerWidth - 2) rects.push({ l: b.left, t: b.top, w: b.width, h: b.height, r: Math.min(radius(el), Math.min(b.width, b.height) / 2), v: isLight() ? .16 : .2, b: 2 });
          continue;
        }
        if (el.id === 'nban') {   // it slides in and out: the glass goes where the card is this frame
          const b = el.getBoundingClientRect();
          if (b.width > 4 && b.left < innerWidth - 40) rects.push({ l: b.left, t: b.top, w: b.width, h: b.height, r: Math.min(radius(el), b.height / 2), v: isLight() ? .16 : .2, b: 2 });
          if (!sliding) { sliding = true; const each = () => { sync(); if (el.classList.contains('show')) requestAnimationFrame(each); else sliding = false; }; requestAnimationFrame(each); }
          continue;
        }
        let x = 0, y = 0; for (let n = el; n; n = n.offsetParent) { x += n.offsetLeft - (n === el ? 0 : n.scrollLeft); y += n.offsetTop - (n === el ? 0 : n.scrollTop); if (getComputedStyle(n).position === 'fixed') break; }
        const w = el.offsetWidth, h = el.offsetHeight; const k = el.id === 'bar' ? 1 : Math.max(0, Math.min(1, (Math.min(w, h) - 60) / 140));   // the widget cards' recipe; the thin bar wears the full body and frost to match them
        if (w && h) rects.push({ l: x, t: y, w, h, r: el.id === 'bar' ? 0 : radius(el), v: (isLight() ? .16 : .2) * k, b: 2 * k });
      }
      send(rects);
    };
    let timer = 0, watch = null, sliding = false;
    start = () => {
      document.body.classList.add('lg-mode'); tone(true);
      if (!watch) { watch = new MutationObserver(sync); watch.observe(document.body, { subtree: true, childList: true, attributes: true, attributeFilter: ['class'] });
        if (page === 'dock') { const each = () => { sync(); if (watch) requestAnimationFrame(each); }; requestAnimationFrame(each); }   // the magnifying bar moves every frame
        timer = setInterval(sync, 100); addEventListener('scroll', sync, true); }
      sync();
    };
    stop = () => {
      if (watch) watch.disconnect(); watch = null; clearInterval(timer); removeEventListener('scroll', sync, true);
      for (const el of marked) el.classList.remove('lg-pane'); marked.clear();
      send([]); document.body.classList.remove('lg-mode'); tone(false);
    };
  }
  const update = () => setTimeout(() => { if (active()) start(); else stop(); }, 80);
  dg.cfg.all().then((c) => { wanted = !!(c && c.liquidGlass); theme = (c && c.uiTheme) || ''; update(); });
  dg.cfg.onChange((k, v) => { if (k === 'liquidGlass') wanted = !!v; if (k === 'uiTheme') theme = v; if (k === 'liquidGlass' || k === 'uiTheme') update(); });
})();

// ---- the switch, as on iOS 26: a wide white pill that swells into a clear lens while pressed or travelling, then settles
(() => {
  if (!/settings/.test(location.pathname)) return;
  const style = document.createElement('style');
  style.textContent = `
    html body.lg-set.lg-mode input[type=checkbox] { width: 52px; height: 24px; }
    html body.lg-set.lg-mode input[type=checkbox]::after { width: 32px; height: 20px; top: 2px; left: 2px; border-radius: 10px; }
    html body.lg-set.lg-mode input[type=checkbox]:checked::after { transform: translateX(16px); }
    html body.lg-set.lg-mode input[type=checkbox].lg-live { opacity: 0; transition: none; }
    .lg-sw { position: fixed; width: 72px; height: 44px; pointer-events: none; z-index: 30; }
  `;
  document.head.append(style);
  const W = 72, H = 44;
  const cv = document.createElement('canvas'); cv.className = 'lg-sw';
  const gl = cv.getContext('webgl2', { premultipliedAlpha: true, preserveDrawingBuffer: true });
  if (!gl) return;
  const prog = gl.createProgram();
  for (const [type, src] of [[gl.VERTEX_SHADER, '#version 300 es\nvoid main(){vec2 v=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(v*2.-1.,0,1);}'], [gl.FRAGMENT_SHADER, `#version 300 es
precision highp float;
uniform float g, pos, dpr, light; uniform vec3 onC; uniform vec4 offC;
out vec4 o;
float cap(vec2 p, vec2 s){ float r=s.y*.5; vec2 d=vec2(max(abs(p.x)-(s.x*.5-r),0.),p.y); return length(d)-r; }
vec4 pre(vec3 c, float a){ return vec4(c*a,a); }
vec4 over(vec4 top, vec4 bottom){ return top+bottom*(1.-top.a); }
void main(){
  vec2 p=vec2(gl_FragCoord.x, 44.*dpr-gl_FragCoord.y)/dpr - vec2(36,22);
  float aa=.7/dpr;
  vec4 tc=mix(offC, vec4(onC,1), clamp(pos,0.,1.));
  vec4 track=pre(tc.rgb, tc.a*smoothstep(aa,-aa,cap(p,vec2(52,24))));
  vec2 size=mix(vec2(32,20), vec2(48,34), g), q=p-vec2(-8.+16.*pos, 0.);
  float d=cap(q,size);
  // outside the lens: the track and the lens's soft shadow
  vec4 out_=over(pre(vec3(0), (.22+.08*g)*smoothstep(5.,0.,d)*step(0.,d)), track);
  // inside: what lies behind, taken from further out towards the rim, so the surroundings bend in
  vec2 n=normalize(vec2(cap(q+vec2(.4,0),size)-cap(q-vec2(.4,0),size), cap(q+vec2(0,.4),size)-cap(q-vec2(0,.4),size))+1e-6);
  float t=clamp(-d/9.,0.,1.);
  vec2 sp=p+n*7.*g*(1.-t)*(1.-t);
  float soft=mix(aa,2.6,g);
  float in_=smoothstep(soft,-soft,cap(sp,vec2(52,24)));
  vec4 around=light>.5? pre(vec3(1),.5) : pre(vec3(.11,.11,.12),.86);
  vec3 flat_=mix(light>.5?vec3(.95):vec3(.11), tc.rgb, tc.a);   // the track as it looks on the card
  vec4 seen=mix(around, pre(min(flat_*.9+.07,1.), .94), in_);
  float rim=1.-smoothstep(.3,1.6,-d), side=abs(dot(n, normalize(vec2(-.35,-.94))));
  seen=over(pre(mix(tc.rgb,vec3(1),.45), rim*(.18+.5*side)), seen);
  vec4 white=vec4(1);
  vec4 lens=mix(white, seen, smoothstep(0.,.85,g));
  o=mix(out_, lens, smoothstep(aa,-aa,d));
}`]]) { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); gl.attachShader(prog, s); }
  gl.linkProgram(prog); if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return;
  gl.useProgram(prog);
  const U = (n) => gl.getUniformLocation(prog, n);
  const draw = (g, pos, light) => {
    const dpr = window.devicePixelRatio || 1;
    if (cv.width !== Math.round(W * dpr)) { cv.width = Math.round(W * dpr); cv.height = Math.round(H * dpr); }
    gl.viewport(0, 0, cv.width, cv.height);
    gl.uniform1f(U('g'), g); gl.uniform1f(U('pos'), pos); gl.uniform1f(U('dpr'), dpr); gl.uniform1f(U('light'), light ? 1 : 0);
    if (light) { gl.uniform3f(U('onC'), .204, .78, .349); gl.uniform4f(U('offC'), .47, .47, .5, .26); }
    else { gl.uniform3f(U('onC'), .188, .82, .345); gl.uniform4f(U('offC'), 1, 1, 1, .24); }
    gl.drawArrays(gl.TRIANGLES, 0, 3);
  };
  window.__lgSwitch = { cv, draw };

  let el = null, g = 0, pos = 0, v = 0, held = false, since = 0, last = 0, raf = 0;
  const finish = () => { cancelAnimationFrame(raf); raf = 0; if (el) el.classList.remove('lg-live'); el = null; cv.remove(); };
  const step = (now) => {
    if (!el || !el.isConnected || !el.getClientRects().length) return finish();
    const dt = Math.min(.032, (now - last) / 1000 || .016); last = now;
    const to = el.checked ? 1 : 0;
    for (let i = 0; i < 4; i++) { v += ((to - pos) * 420 - v * 34) * dt / 4; pos += v * dt / 4; }   // a spring with a hint of overshoot
    const travelling = Math.abs(to - pos) > .18, want = held || travelling || now - since < 110 ? 1 : 0;
    g += (want - g) * (1 - Math.exp(-dt * (want ? 24 : 15)));
    const r = el.getBoundingClientRect();
    cv.style.left = r.left - 10 + 'px'; cv.style.top = r.top - 10 + 'px';
    draw(g, pos, document.documentElement.classList.contains('t-light'));
    if (!want && g < .015 && Math.abs(to - pos) < .005) return finish();
    raf = requestAnimationFrame(step);
  };
  const begin = (input, from) => {
    if (el !== input) { finish(); el = input; pos = from; v = 0; g = 0; document.body.append(cv); el.classList.add('lg-live'); }
    since = last = performance.now();
    if (!raf) raf = requestAnimationFrame(step);
  };
  const target = (e) => {
    if (!document.body.classList.contains('lg-mode') || !(e.target instanceof Element)) return null;
    const t = e.target.closest('input[type=checkbox], label'); if (!t) return null;
    const input = t.tagName === 'LABEL' ? t.control : t;
    return input && input.type === 'checkbox' && !input.disabled ? input : null;
  };
  addEventListener('pointerdown', (e) => { const i = e.button === 0 && target(e); if (i) { held = true; begin(i, i.checked ? 1 : 0); } }, true);
  for (const t of ['pointerup', 'pointercancel']) addEventListener(t, () => { held = false; }, true);
  // a click anywhere that flips it (a whole card does) animates too
  addEventListener('change', (e) => { const i = e.target; if (i.type === 'checkbox' && document.body.classList.contains('lg-mode') && i.getClientRects().length) begin(i, i.checked ? 0 : 1); }, true);
})();

// ---- pressing a button, as on iOS 26: it swells and lights up under the finger, then springs back past its size and settles
(() => {
  const style = document.createElement('style');
  style.textContent = 'html body.lg-mode button:active, html body.lg-mode .btn-reset:active { transform: none; }'
    + 'html body.lg-mode .card.pwr.lg-on.lg-press[data-wid], html.t-light body.lg-mode .card.pwr.lg-on.lg-press[data-wid] { background: rgba(255,255,255,.18) !important; }';
  // the native glass under a card has to be told the card is changing size, every frame of it
  const follow = () => { if (!window.lgSync) return; const end = performance.now() + 700; const f = () => { window.lgSync(); if (performance.now() < end) requestAnimationFrame(f); }; f(); };
  document.head.append(style);
  let held = null;
  addEventListener('pointerdown', (e) => {
    if (e.button !== 0 || !document.body.classList.contains('lg-mode') || !(e.target instanceof Element)) return;
    const card = e.target.closest('.card.pwr');   // the power capsule swells as one piece of glass
    const el = card || e.target.closest('button, [role=button], a.btn-reset');
    if (!el || el.disabled) return;
    const size = Math.max(el.offsetWidth, el.offsetHeight); if (!size || size > 320) return;
    const s = card ? 1.14 : 1 + Math.min(.28, 13 / size);   // a small round button swells a lot, a wide one only a little
    const down = el.animate([{ scale: '1', filter: 'brightness(1)' }, { scale: String(s), filter: 'brightness(1.18)' }], { duration: 160, easing: 'cubic-bezier(.2,.9,.3,1.2)', fill: 'forwards' });
    held = { el, s, down, x: e.clientX, y: e.clientY };
    if (card) { el.classList.add('lg-press'); follow(); }
  }, true);
  const release = () => {
    if (!held) return;
    const { el, s, down } = held; held = null;
    const back = (k) => String(1 + (s - 1) * k);
    if (el.classList.contains('lg-press')) { el.classList.remove('lg-press'); follow(); }
    // a quick tap still shows the swell before it lets go
    down.finished.then(() => {
      down.cancel();
      el.animate([{ scale: String(s), filter: 'brightness(1.18)' }, { scale: back(-.45), filter: 'brightness(1)', offset: .4 }, { scale: back(.14), offset: .7 }, { scale: '1', filter: 'brightness(1)' }], { duration: 420, easing: 'ease-in-out' });
    }).catch(() => {});
  };
  for (const t of ['pointerup', 'pointercancel', 'dragstart']) addEventListener(t, release, true);
  addEventListener('blur', release);
  addEventListener('pointermove', (e) => { if (held && Math.hypot(e.clientX - held.x, e.clientY - held.y) > 6) release(); }, true);   // a drag is not a press
})();

// ---- sliders, as on iOS 26: a wide white pill that swells into a clear lens while it is held
(() => {
  const TW = 34, TH = 22, style = document.createElement('style');
  style.textContent = `
    html body.lg-mode input[type=range] { -webkit-appearance: none; appearance: none; height: 6px !important; border-radius: 3px !important; border: 0 !important; box-shadow: none !important;
      background: linear-gradient(to right, #0a84ff var(--fill, 0%), rgba(255,255,255,.2) var(--fill, 0%)) !important; }
    html.t-light body.lg-mode input[type=range], html.lg-light body.lg-mode input[type=range] { background: linear-gradient(to right, #007aff var(--fill, 0%), rgba(120,120,128,.24) var(--fill, 0%)) !important; }
    html body.lg-mode input[type=range]::-webkit-slider-thumb { -webkit-appearance: none; appearance: none; width: ${TW}px !important; height: ${TH}px !important; border-radius: ${TH / 2}px !important; border: 0 !important; background: #fff !important; box-shadow: 0 1px 5px rgba(0,0,0,.32), 0 0 0 .5px rgba(0,0,0,.08) !important; }
    html body.lg-mode input[type=range].lg-live::-webkit-slider-thumb { opacity: 0; }
    html body.lg-mode input[type=range].lg-live { -webkit-mask-image: linear-gradient(to right, #000 var(--cut-a), transparent var(--cut-a), transparent var(--cut-b), #000 var(--cut-b)); }
    .lg-sl { position: fixed; width: 76px; height: 52px; pointer-events: none; z-index: 100; }
  `;
  document.head.append(style);
  const ratio = (i) => { const min = +i.min || 0, max = i.max === '' ? 100 : +i.max; return max > min ? (i.value - min) / (max - min) : 0; };
  const fill = (i) => i.style.setProperty('--fill', ratio(i) * 100 + '%');
  addEventListener('input', (e) => { if (e.target.type === 'range') fill(e.target); }, true);
  // values are set from script too, so look again now and then
  setInterval(() => { if (document.body.classList.contains('lg-mode')) document.querySelectorAll('input[type=range]').forEach(fill); }, 250);

  let cv = null, gl = null, U = null, el = null, g = 0, held = false, last = 0, raf = 0;
  const make = () => {
    cv = document.createElement('canvas'); cv.className = 'lg-sl';
    gl = cv.getContext('webgl2', { premultipliedAlpha: true, preserveDrawingBuffer: true }); if (!gl) return false;
    const prog = gl.createProgram();
    for (const [type, src] of [[gl.VERTEX_SHADER, '#version 300 es\nvoid main(){vec2 v=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(v*2.-1.,0,1);}'], [gl.FRAGMENT_SHADER, `#version 300 es
precision highp float;
uniform float g, dpr, light; uniform vec2 ends;
out vec4 o;
float cap(vec2 p, vec2 s){ float r=s.y*.5; vec2 d=vec2(max(abs(p.x)-(s.x*.5-r),0.),p.y); return length(d)-r; }
vec4 pre(vec3 c, float a){ return vec4(c*a,a); }
vec4 over(vec4 top, vec4 bottom){ return top+bottom*(1.-top.a); }
void main(){
  vec2 p=vec2(gl_FragCoord.x, 52.*dpr-gl_FragCoord.y)/dpr - vec2(38,26);
  float aa=.7/dpr;
  vec2 size=mix(vec2(34,22), vec2(54,35), g);
  float d=cap(p,size);
  vec2 n=normalize(vec2(cap(p+vec2(.4,0),size)-cap(p-vec2(.4,0),size), cap(p+vec2(0,.4),size)-cap(p-vec2(0,.4),size))+1e-6);
  float t=clamp(-d/10.,0.,1.);
  vec2 sp=p+n*6.*g*(1.-t)*(1.-t);   // the rim looks further out, so the line thickens towards the edge
  float soft=mix(aa,.9,g), w=ends.y-ends.x;
  float line=smoothstep(soft,-soft,cap(sp-vec2((ends.x+ends.y)*.5,0.), vec2(w,6)));
  vec3 blue=light>.5?vec3(0,.478,1):vec3(.04,.518,1);
  vec4 rest=light>.5?vec4(.47,.47,.5,.24):vec4(1,1,1,.2);
    // clear: the card behind shows through; only the line, a faint body and the light on the rim are painted
  vec4 back=light>.5? pre(vec3(1),.22) : pre(vec3(0),.12);
  float done=smoothstep(soft,-soft,cap(sp-vec2((ends.x+3.)*.5,0.), vec2(3.-ends.x,6)));   // the filled part, round-ended at the middle
  vec4 seen=over(pre(blue, done), over(pre(rest.rgb, rest.a*line), back));
  // soft shading hugging the top and bottom, as the curved glass gathers the dark
  float band=smoothstep(.45,.95,abs(p.y)/(size.y*.5))*(1.-smoothstep(size.x*.3,size.x*.5,abs(p.x)));
  seen=over(pre(vec3(0), band*(light>.5?.05:.16)), seen);
  float rim=1.-smoothstep(.3,1.8,-d), up=abs(n.y);
  seen=over(pre(vec3(0), (light>.5?.13:.35)*(1.-smoothstep(.1,.9,-d))), seen);
  seen=over(pre(vec3(1), rim*(light>.5?.35+.6*up*up:.08+.3*up*up)), seen);
  vec4 lens=mix(vec4(1), seen, smoothstep(0.,.8,g));
  vec4 shade=pre(vec3(0), (light>.5?.11:.24)*smoothstep(7.,0.,cap(p-vec2(0,2),size))*step(0.,d));
  o=mix(shade, lens, smoothstep(aa,-aa,d));
}`]]) { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); gl.attachShader(prog, s); }
    gl.linkProgram(prog); if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return false;
    gl.useProgram(prog); U = (n) => gl.getUniformLocation(prog, n);
    return true;
  };
  const draw = (lift, ends, light) => {
    const dpr = window.devicePixelRatio || 1;
    if (cv.width !== Math.round(76 * dpr)) { cv.width = Math.round(76 * dpr); cv.height = Math.round(52 * dpr); }
    gl.viewport(0, 0, cv.width, cv.height);
    gl.uniform1f(U('g'), lift); gl.uniform1f(U('dpr'), dpr); gl.uniform1f(U('light'), light ? 1 : 0); gl.uniform2f(U('ends'), ends[0], ends[1]);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
  };
  const finish = () => { cancelAnimationFrame(raf); raf = 0; if (el) el.classList.remove('lg-live'); el = null; if (cv) cv.remove(); };
  const step = (now) => {
    if (!el || !el.isConnected || !el.getClientRects().length) return finish();
    const dt = Math.min(.032, (now - last) / 1000 || .016); last = now;
    g += ((held ? 1 : 0) - g) * (1 - Math.exp(-dt * (held ? 22 : 14)));
    const r = el.getBoundingClientRect(), x = r.left + TW / 2 + (r.width - TW) * ratio(el), y = r.top + r.height / 2;
    const half = (34 + 20 * g) / 2 - 1;
    el.style.setProperty('--cut-a', x - r.left - half + 'px'); el.style.setProperty('--cut-b', x - r.left + half + 'px');
    cv.style.left = x - 38 + 'px'; cv.style.top = y - 26 + 'px';
    draw(g, [r.left - x, r.right - x], document.documentElement.matches('.t-light, .lg-light'));
    if (!held && g < .015) return finish();
    raf = requestAnimationFrame(step);
  };
  addEventListener('pointerdown', (e) => {
    const i = e.target;
    if (e.button !== 0 || !document.body.classList.contains('lg-mode') || i.type !== 'range' || i.disabled) return;
    if (!gl && !(cv === null && make())) return;
    finish(); el = i; held = true; g = 0; i.style.setProperty('--cut-a', '0px'); i.style.setProperty('--cut-b', '0px'); last = performance.now(); fill(i); document.body.append(cv); i.classList.add('lg-live'); raf = requestAnimationFrame(step);
  }, true);
  for (const t of ['pointerup', 'pointercancel']) addEventListener(t, () => { held = false; }, true);
  addEventListener('blur', () => { held = false; });
  window.__lgSlider = { make, draw, get cv() { return cv; } };
})();

// ---- while a window is previewed it covers the glass: the dock and its card get a solid body so they stay readable
(() => {
  const s = document.createElement('style');
  s.textContent = `
    html body.lg-mode.peeking #pv#pv#pv, html body.lg-mode.peeking #dockBg#dockBg { background: rgba(38,38,44,.93) !important; }
    html.t-light body.lg-mode.peeking #pv#pv#pv, html.t-light body.lg-mode.peeking #dockBg#dockBg, html.lg-light body.lg-mode.peeking #pv#pv#pv, html.lg-light body.lg-mode.peeking #dockBg#dockBg { background: rgba(244,244,248,.95) !important; }
  `;
  document.head.append(s);
})();

// ---- Dock count badges wear the liquid theme (the red "unread" dot stays red). ":not(.lg-set)" keeps light.js from recolouring these
(() => {
  const s = document.createElement('style');
  s.textContent = `
    html body.lg-mode .badge:not(.dot):not(.lg-set) { background: rgba(34,34,40,.82); color: #fff; border: 1px solid rgba(255,255,255,.34); box-shadow: 0 2px 7px rgba(0,0,0,.35), inset 0 1px 0 rgba(255,255,255,.3); text-shadow: none; }
    html.t-light body.lg-mode .badge:not(.dot):not(.lg-set), html.lg-light body.lg-mode .badge:not(.dot):not(.lg-set) { background: rgba(255,255,255,.94); color: #1d1d1f; border: 1px solid rgba(255,255,255,.95); box-shadow: 0 2px 7px rgba(30,30,60,.28), 0 0 0 .5px rgba(0,0,0,.08); text-shadow: none; }
  `;
  document.head.append(s);
})();
