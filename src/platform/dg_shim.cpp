// window.dg for the WebView2 pages: same namespaces, names and promise / callback shapes as src/preload.js of the Electron app.
// Every call crosses as one string "channel \n id \n json-args" (id 0: fire and forget; id > 0: request, answered with {t:'r',id,v}).
#include "../core/internal.h"
namespace dgn {
static const char* kShim = R"JS((()=>{
if(window.dg)return;
const wv=window.chrome.webview;let seq=0;const pend=new Map(),subs={};
const raw=(ch,id,a)=>wv.postMessage(ch+'\n'+id+'\n'+JSON.stringify(a));
const send=(ch,...a)=>raw(ch,0,a);
const inv=(ch,...a)=>new Promise(r=>{const id=++seq;pend.set(id,r);raw(ch,id,a);});
const on=(ch,cb)=>{(subs[ch]||(subs[ch]=[])).push(cb);};
wv.addEventListener('message',e=>{const m=e.data;if(!m)return;
 if(m.t==='r'){const f=pend.get(m.id);pend.delete(m.id);if(f)f(m.v);}
 else if(m.t==='drop'&&window.__dgLastDrop){const fs=window.__dgLastDrop;window.__dgLastDrop=null;window.__dgPaths=window.__dgPaths||new WeakMap();for(let i=0;i<Math.min(fs.length,(m.paths||[]).length);i++)window.__dgPaths.set(fs[i],m.paths[i]);}
 else if(m.t==='e'){(subs[m.ch]||[]).forEach(cb=>{try{cb(...m.a);}catch(x){}});}});
addEventListener('drop',e=>{try{if(e.dataTransfer&&e.dataTransfer.files&&e.dataTransfer.files.length&&wv.postMessageWithAdditionalObjects){const fs=[...e.dataTransfer.files];window.__dgLastDrop=fs;wv.postMessageWithAdditionalObjects('dg:drop',fs);}}catch(x){}},true);
const ev=(ch,cb)=>on(ch,()=>cb({}));            // ipcRenderer.on(ch, cb) hands the raw event to cb
window.dg={
 cfg:{get:k=>inv('cfg:get',k),all:()=>inv('cfg:all'),set:(k,v)=>inv('cfg:set',k,v),onChange:cb=>on('cfg:changed',(k,v)=>cb(k,v))},
 media:{cmd:c=>send('media:cmd',c),last:()=>inv('media:last'),open:i=>send('media:open',i),on:cb=>on('media',m=>cb(m))},
 ignoreMouse:b=>send('ignore-mouse',b),hitRects:r=>send('hit-rects',r),glassRects:r=>send('glass-rects',r),
 launch:t=>send('launch',t),folderApps:()=>inv('start:apps'),folderPick:()=>inv('wd:pick'),folderDir:()=>inv('wd:dirPick'),folderList:p=>inv('wd:dirList',p),photoPick:()=>inv('wd:photoPick'),photo:p=>inv('wd:photo',p),power:w=>send('wd:power',w),onFolderDrop:cb=>on('wd:drop',o=>cb(o)),icon:t=>inv('icon',t),appList:()=>inv('apps'),launchpad:o=>send('launchpad',o),
 pathOf:f=>(window.__dgPaths&&window.__dgPaths.get(f))||f.path||'',
 pin:i=>inv('pin',i),unpin:t=>inv('unpin',t),
 autostart:{get:()=>inv('autostart:get'),set:v=>inv('autostart:set',v)},
 log:m=>send('dbg:log',String(m).slice(0,300)),
 admin:{get:()=>inv('admin:get'),set:v=>inv('admin:set',v)},
 openSettings:()=>send('settings:open'),dockExtra:k=>send('dock:extra',k),displays:()=>inv('displays'),
 dockMenu:(i,p)=>send('dock:menu',i,p),onDockMenu:cb=>on('dock:menu:show',(items,pos)=>cb(items,pos)),dockMenuDo:i=>send('dock:menu:do',i),
 running:()=>inv('running'),onRunning:cb=>on('running',d=>cb(d)),activate:k=>send('activate',k),onLevel:cb=>on('level',v=>cb(v)),
 fg:()=>inv('fg:get'),onFg:cb=>on('fg',i=>cb(i)),menubarMenu:()=>send('menubar:menu'),menubarMenuDo:a=>send('menubar:menu:do',a),onMbTuck:cb=>on('mbtuck',o=>cb(o)),onMbOutside:cb=>on('mb:outside',p=>cb(p)),
 vol:{get:()=>inv('vol:get'),set:v=>send('vol:set',v),mute:o=>send('mute:set',o),on:cb=>on('vol',x=>cb(x))},
 notifList:()=>inv('notif:list'),
 notifIcon:id=>inv('notif:icon',id),
 search:q=>inv('search:query',q),openSearch:x=>send('island:search',x),island:{state:(o,f,t)=>send('island:state',o,!!f,!!t),onClose:cb=>on('island:close',()=>cb()),onSearch:cb=>on('island:search',()=>cb()),onDarkBg:cb=>on('island:darkbg',v=>cb(!!v))},
 outDev:{list:()=>inv('out:list'),set:id=>inv('out:set',id)},
 ime:{on:cb=>on('ime',v=>cb(v)),toggle:w=>send('ime:toggle',w),list:()=>inv('ime:list'),select:(h,n)=>send('ime:select',h,n)},
 privacy:{get:()=>inv('priv:get'),apps:()=>inv('priv:apps'),on:cb=>on('privacy',p=>cb(p))},
 apps:{get:()=>inv('sessions:get'),on:cb=>on('sessions',x=>cb(x)),vol:(k,v)=>send('appvol:set',k,v),mute:(k,o)=>send('appmute:set',k,o)},
 pv:{windows:(k,f)=>inv('pv:windows',k,!!f),activate:i=>send('pv:activate',i),close:i=>send('pv:close',i),state:o=>send('pv:state',o),onDismiss:cb=>on('pv:dismiss',()=>cb()),inside:()=>inv('pv:inside'),cards:(l,b)=>send('pv:cards',l,b),onThumbs:cb=>on('pv:thumbs',(k,l)=>cb(k,l)),onPeeking:cb=>on('pv:peeking',(o,i)=>cb(o,i))},
 widgetsSize:h=>send('wd:size',h),widgetsActive:cb=>on('widgets:active',o=>cb(o)),widgetsMode:cb=>on('widgets:mode',m=>cb(m)),wdPerf:()=>inv('wd:perf'),wdWeather:f=>inv('wd:weather',!!f),wdDrag:s=>send('wd:drag',s),wdBounds:o=>send('wd:bounds',o),widgetsFullSize:cb=>on('widgets:fullsize',o=>cb(o)),
 wall:{get:()=>inv('wall:get'),onChange:cb=>ev('wall:changed',cb),onMove:cb=>on('wall:move',cb)},lgPanes:(p,l)=>send('lg:panes',p,l),mbExpand:o=>send('mb:expand',o),mbFocus:o=>send('mb:focus',o),
 bright:{get:()=>inv('bright:get'),set:v=>send('bright:set',v)},
 netInfo:()=>inv('net:info'),wifi:q=>inv('net:wifi',q),bt:q=>inv('net:bt',q),startup:{list:()=>inv('startup:list'),open:e=>send('startup:open',e),action:r=>inv('startup:action',r)},
 sys:w=>send('sys:open',w),sysUser:()=>inv('sys:user'),
 onWinFocus:cb=>on('win:focus',o=>cb(o)),onPeek:cb=>on('peek',o=>cb(o)),onOverlay:cb=>on('overlay',m=>cb(m)),
 update:{info:()=>inv('update:info'),check:()=>inv('update:check'),download:()=>inv('update:download'),apply:()=>inv('update:apply'),onProgress:cb=>on('update:progress',o=>cb(o))},
 launchpadDone:()=>send('launchpad:done'),onLaunchpadHide:cb=>ev('launchpad:hide',cb),onLaunchpadShow:cb=>ev('launchpad:show',cb)
};
})();)JS";
const char* ShimJs() { return kShim; }
}  // namespace dgn
