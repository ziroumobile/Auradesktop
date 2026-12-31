const char* kShimJs = R"JS((()=>{
const wv=window.chrome.webview;let seq=0;const pend=new Map(),subs={};
const raw=(ch,id,p)=>wv.postMessage(ch+'\n'+id+'\n'+p);
const send=(ch,...a)=>raw(ch,0,JSON.stringify(a));
const inv=(ch,...a)=>new Promise(r=>{const id=++seq;pend.set(id,r);raw(ch,id,JSON.stringify(a));});
const on=(ch,cb)=>{(subs[ch]||(subs[ch]=[])).push(cb);};
wv.addEventListener('message',e=>{const m=e.data;if(m.t==='r'){const f=pend.get(m.id);pend.delete(m.id);if(f)f(m.v);}else if(m.t==='drop'&&window.__dgLastDrop){const fs=window.__dgLastDrop;window.__dgLastDrop=null;window.__dgPaths=window.__dgPaths||new WeakMap();for(let i=0;i<Math.min(fs.length,(m.paths||[]).length);i++)window.__dgPaths.set(fs[i],m.paths[i]);if(window.__dgDropCb){const cb=window.__dgDropCb;window.__dgDropCb=null;cb(m.paths||[]);}}else if(m.t==='e'){(subs[m.ch]||[]).forEach(cb=>{try{cb(...m.a);}catch(x){}});}});
addEventListener('drop',e=>{try{if(e.dataTransfer&&e.dataTransfer.files&&e.dataTransfer.files.length&&wv.postMessageWithAdditionalObjects){const fs=[...e.dataTransfer.files];window.__dgLastDrop=fs;wv.postMessageWithAdditionalObjects('dg:drop',fs);}}catch(x){}},true);
const hit=rs=>raw('hit-rects',0,rs.map(r=>r.join(',')).join(';'));
const glass=r=>{r=r||{};raw('glass-rects',0,['dock','pv','bar','panel'].map(k=>k+'='+(r[k]?[r[k].l,r[k].t,r[k].w,r[k].h,r[k].r].join(','):'-')).join('|'));};
window.dg={
 cfg:{get:k=>inv('cfg:get',k),all:()=>inv('cfg:all'),set:(k,v)=>inv('cfg:set',k,v),onChange:cb=>on('cfg:changed',cb)},
 media:{cmd:c=>send('media:cmd',c),last:()=>inv('media:last'),open:i=>send('media:open',i),on:cb=>on('media',cb)},
 ignoreMouse:b=>send('ignore-mouse',b),hitRects:hit,glassRects:glass,
 launch:t=>send('launch',t),icon:t=>inv('icon',t),appList:()=>inv('apps'),launchpad:o=>send('launchpad',o),
 pathOf:f=>(window.__dgPaths&&window.__dgPaths.get(f))||f.path||'',lyricsGet:u=>inv('lyrics:get',u),pin:i=>inv('pin',i),unpin:t=>inv('unpin',t),
 autostart:{get:()=>inv('autostart:get'),set:v=>inv('autostart:set',v)},
 log:m=>send('dbg:log',String(m).slice(0,300)),
 admin:{get:()=>inv('admin:get'),set:v=>inv('admin:set',v)},
 openSettings:()=>send('settings:open'),dockExtra:k=>send('dock:extra',k),displays:()=>inv('displays'),
 dockMenu:(i,p)=>send('dock:menu',i,p),onDockMenu:cb=>on('dock:menu:show',cb),dockMenuDo:i=>send('dock:menu:do',i),
 running:()=>inv('running'),onRunning:cb=>on('running',cb),activate:k=>send('activate',k),onLevel:cb=>on('level',cb),
 fg:()=>inv('fg:get'),onFg:cb=>on('fg',cb),menubarMenu:()=>send('menubar:menu'),menubarMenuDo:a=>send('menubar:menu:do',a),onMbTuck:cb=>on('mbtuck',cb),
 vol:{get:()=>inv('vol:get'),set:v=>send('vol:set',v),mute:o=>send('mute:set',o),on:cb=>on('vol',cb)},
 island:{state:o=>send('island:state',o),onClose:cb=>on('island:close',cb)},
 outDev:{list:()=>inv('out:list'),set:i=>inv('out:set',i)},
 ime:{on:cb=>on('ime',cb),toggle:w=>send('ime:toggle',w)},
 privacy:{get:()=>inv('priv:get'),apps:()=>inv('priv:apps'),on:cb=>on('privacy',cb)},
 apps:{get:()=>inv('sessions:get'),on:cb=>on('sessions',cb),vol:(k,v)=>send('appvol:set',k,v),mute:(k,o)=>send('appmute:set',k,o)},
 pv:{windows:(k,f)=>inv('pv:windows',k,!!f),activate:i=>send('pv:activate',i),close:i=>send('pv:close',i),state:o=>send('pv:state',o),onDismiss:cb=>on('pv:dismiss',cb),inside:()=>inv('pv:inside'),cards:(l,b)=>send('pv:cards',l,b),onThumbs:cb=>on('pv:thumbs',cb),onPeeking:cb=>on('pv:peeking',cb)},
 widgetsSize:h=>send('wd:size',h),widgetsActive:cb=>on('widgets:active',cb),widgetsMode:cb=>on('widgets:mode',cb),
 wall:{get:()=>inv('wall:get'),onChange:cb=>on('wall:changed',cb),onMove:cb=>on('wall:move',cb)},lgPanes:(p,l)=>send('lg:panes',p,l),mbExpand:o=>send('mb:expand',o),
 bright:{get:()=>inv('bright:get'),set:v=>send('bright:set',v)},
 netInfo:()=>inv('net:info'),startup:{list:()=>inv('startup:list'),open:e=>send('startup:open',e),action:r=>inv('startup:action',r)},
 sys:w=>send('sys:open',w),onWinFocus:cb=>on('win:focus',cb),onPeek:cb=>on('peek',cb),onOverlay:cb=>on('overlay',cb),
 update:{info:()=>inv('update:info'),check:()=>inv('update:check'),download:()=>inv('update:download'),apply:()=>inv('update:apply'),onProgress:cb=>on('update:progress',cb)},
 search:q=>inv('search:query',q),
 startApps:()=>inv('start:apps'),startRecent:()=>inv('start:recent'),startAct:(a,t)=>send('start:act',a,t),startUser:()=>inv('start:user'),startPainted:()=>send('start:painted'),startClose:r=>send('start:close',!!r),startPower:w=>send('start:power',w),onStartShow:cb=>on('start:show',cb),onStartHide:cb=>on('start:hide',cb),
 wp:{state:()=>inv('wp:state'),pickVideo:()=>inv('wp:pickVideo'),pickFolder:()=>inv('wp:pickFolder'),addUrl:(u,t)=>inv('wp:addUrl',u,t||''),addPath:p=>inv('wp:addPath',p),onDrop:cb=>on('wp:drop',cb),thumb:id=>inv('wp:thumb',id),apply:id=>inv('wp:apply',id),remove:id=>inv('wp:remove',id),openFolder:id=>inv('wp:openFolder',id),togglePause:()=>inv('wp:togglePause'),stop:()=>inv('wp:stop')},
 launchpadDone:()=>send('launchpad:done'),onLaunchpadHide:cb=>on('launchpad:hide',cb),onLaunchpadShow:cb=>on('launchpad:show',cb)
};
})();)JS";
