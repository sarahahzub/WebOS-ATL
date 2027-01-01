
const $=id=>document.getElementById(id);let busy=false,theirs=false; /* theirs: busy with work this page did not start */
const LOST='Lost the connection: is ATL WebOS still open on the TV?';
function msg(t,c){const m=$('msg');m.textContent=t||'';m.className='msg '+(c||'')}
function prog(on,t){$('prog').className='prog'+(on?' on':'');if(t)$('pt').textContent=t;busy=on;theirs=false;$('go').disabled=on}
async function api(u,body,h){const r=await fetch(u,{method:'POST',body:body,headers:h||{'Content-Type':'application/json'}});
 if(r.status==403){location.reload();return {ok:false,msg:'PIN needed'}}return r.json()}
async function run(u,body,h,label){if(busy)return;msg('');prog(true,label);try{const j=await api(u,body,h);msg(j.msg,j.ok?'ok':'err')}
 catch(e){msg(LOST,'err')}prog(false);refresh()}
async function fromLink(u){if(busy)return;msg('');prog(true,'Downloading and installing...');try{const j=await api('/api/url',JSON.stringify({url:u}));msg(j.msg,j.ok?'ok':'err');
  if(j.page){const a=document.createElement('a');a.href=u;a.target='_blank';a.rel='noreferrer';a.textContent='Open the page';a.style.color='inherit';$('msg').append(' ',a)}}
 catch(e){msg(LOST,'err')}prog(false);refresh()}
/* a Downloader code is a number of AFTVnews' link shortener: show where it leads before the TV downloads anything */
async function fromCode(c){if(busy)return;msg('');prog(true,'Looking up code '+c+'...');let j;try{j=await api('/api/code',JSON.stringify({code:c}))}catch(e){j={msg:LOST}}prog(false);
 if(!j.ok){msg(j.msg,'err');return}
 if(confirm('Code '+c+' leads to:\n'+j.url+'\n\nDownload and install it on the TV?'))fromLink(j.url)}
$('go').onclick=()=>{const u=$('url').value.trim(),c=/^(?:(?:https?:\/\/)?(?:www\.)?(?:aftv\.news|go\.aftvnews\.com)\/)?(\d+)\/?$/i.exec(u.replace(/\s+/g,''));
 if(c){fromCode(c[1]);return}
 if(!/^https?:\/\//.test(u)){msg('Paste a link that starts with http(s)://, or enter a Downloader code (only numbers)','err');return}
 fromLink(u)};
function upload(f){if(!f)return;
 if(f.size>400*1048576){msg('That file is over 400 MB, too big to install.','err');return} /* MAX_APK in nrmgr.py */
 if(/\.aab$/i.test(f.name)){msg('Convert the .aab file to .apks with bundletool before uploading.','err');return}
 if(!/\.(apk|apks|xapk|apkm|zip)$/i.test(f.name)&&f.type!='application/vnd.android.package-archive'&&f.type!='application/zip'&&f.type!='application/octet-stream'&&f.type!=''){msg('That is not an APK or bundle (.apk, .apks, .xapk, .apkm, .zip)','err');return}
 run('/api/upload?name='+encodeURIComponent(f.name),f,{'Content-Type':'application/octet-stream'},'Uploading '+f.name+' and installing...')}
$('file').onchange=e=>{const f=e.target.files[0];upload(f);e.target.value=''}; /* else the same file again fires no change */const d=$('drop');
['dragenter','dragover'].forEach(n=>d.addEventListener(n,e=>{e.preventDefault();d.classList.add('on')}));
['dragleave','drop'].forEach(n=>d.addEventListener(n,e=>{e.preventDefault();d.classList.remove('on')}));
d.addEventListener('drop',e=>upload(e.dataTransfer.files[0]));
function drmUpload(f){if(!f||busy)return;
 const m=$('dmsg');m.textContent='';m.className='msg ';
 if(f.size>64*1048576){m.textContent='That plugin file is over 64 MB, too big to install.';m.className='msg err';return} /* MAX_PLUGIN in nrmgr.py */
 if(!/\.(tar\.gz|tgz|zip)$/i.test(f.name)){m.textContent='That is not a plugin bundle (.tar.gz, .tgz or .zip)';m.className='msg err';return}
 prog(true,'Uploading '+f.name+' and installing...');
 api('/api/drm/upload?name='+encodeURIComponent(f.name),f,{'Content-Type':'application/octet-stream'}).then(j=>{m.textContent=j.msg;m.className='msg '+(j.ok?'ok':'err')}).catch(e=>{m.textContent=LOST;m.className='msg err'}).then(()=>{prog(false);refresh()})}
$('drmfile').onchange=e=>{const f=e.target.files[0];drmUpload(f);e.target.value=''};
const dd=$('drmdrop');
['dragenter','dragover'].forEach(n=>dd.addEventListener(n,e=>{e.preventDefault();dd.classList.add('on')}));
['dragleave','drop'].forEach(n=>dd.addEventListener(n,e=>{e.preventDefault();dd.classList.remove('on')}));
dd.addEventListener('drop',e=>drmUpload(e.dataTransfer.files[0]));
function drmRemove(name){if(confirm('Remove DRM plugin '+name+'? Apps will fall back to the built-in DRM stub until another plugin is installed.'))run('/api/drm/remove',JSON.stringify({name:name}),null,'Removing DRM plugin '+name+'...')}
function drmCard(items){if(!items||!items.length)return '<div class=empty>No DRM plugins installed.</div>';let h='';items.forEach(p=>{h+='<div class=row2><span class=lbl>'+esc(p.label)+' <small>'+(p.builtin?'built-in':'uploaded')+' &middot; priority '+p.priority+' &middot; '+(p.active?'probe passed':'inactive')+'</small></span>'+(p.builtin?'':'<button class=bad style="padding:6px 10px;font-size:13px" onclick="drmRemove(\''+esc(p.name.replace(/['\\\r\n\u2028\u2029]/g,' '))+'\')">Remove</button>')+'</div>'});return h}
function esc(t){return (t||'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))}
function seg(id,key,val,opts){return '<span class=seg>'+opts.map(o=>'<button class="'+(o[0]==val?'sel':'')+'" onclick="set(\''+id+'\',\''+key+'\',\''+o[0]+'\')">'+o[1]+'</button>').join('')+'</span>'}
async function set(id,k,v){const b={id:id};b[k]=(k=='cursor'||k=='hw')?v=='on':v;const j=await api('/api/settings',JSON.stringify(b));msg(j.msg,j.ok?'ok':'err');refresh()}
function rm(id,t){if(confirm('Uninstall '+t+' from the TV?'))run('/api/remove',JSON.stringify({id:id}),null,'Uninstalling '+t+'...')}
function rmAll(){if(confirm('Remove ALL Android apps from the TV? The manager itself stays.'))run('/api/remove-all','{}',null,'Removing all apps...')}
function rmLegacy(b){const t=b.dataset.title;if(confirm('Remove leftover '+t+' from the TV? This deletes the app and its data.'))run('/api/legacy-remove',JSON.stringify({id:b.dataset.id,drive:b.dataset.drive,kind:b.dataset.kind}),null,'Removing '+t+'...')}
async function rmLegacyAll(){const items=window._legacy||[];if(!items.length)return;if(!confirm('Remove all '+items.length+' leftovers from the old ATL WebOS? This deletes each app and its data.'))return;prog(true,'Removing leftovers...');let ok=0,bad=0;for(const it of items){try{const j=await api('/api/legacy-remove',JSON.stringify({id:it.id,drive:it.drive||'',kind:it.kind}));if(j.ok)ok++;else bad++}catch(e){bad++}}prog(false);msg(bad?('Removed '+ok+' leftovers, '+bad+' failed'):('Removed '+ok+' leftovers'),bad?'err':'ok');refresh()}
function legacyCard(items){window._legacy=items||[];if(!items||!items.length)return '';let h='<div class=sec>Left over from the old ATL WebOS</div><div class=hint>Left by an older version or a removed app. Nothing is deleted until you tap Remove.</div>';items.forEach(a=>{h+='<div class=row2><span class=lbl>'+esc(a.title)+'</span><span>'+a.mb+' MB &middot; '+(a.kind=='manager'?'old manager':a.kind=='usb-runtime'?'runtime on USB':'app')+' &nbsp;<button class=bad style="padding:6px 10px;font-size:13px" data-id="'+a.id+'" data-drive="'+(a.drive||'')+'" data-kind="'+a.kind+'" data-title="'+esc(a.title)+'" onclick="rmLegacy(this)">Remove</button></span></div>'});h+='<div class=btns><button class=bad onclick="rmLegacyAll()">Remove all leftovers</button></div>';return h}
function rb(id,t){run('/api/rebuild',JSON.stringify({id:id}),null,'Reinstalling '+t+'...')}
function rmsg(t,c){const m=$('rmsg');m.textContent=t;m.className='msg '+(c||'');m.scrollIntoView({block:'nearest'})}
/* the page is plain http on the home network, where browsers allow the clipboard API only on localhost; there
   the textarea is selected and copied with execCommand, which works from a tap (the Copy button) */
function selBox(){const b=$('sumbox');b.focus();b.select();try{b.setSelectionRange(0,b.value.length)}catch(e){}}
function execCopy(){try{return document.execCommand('copy')}catch(e){return false}}
function clip(t){if(navigator.clipboard&&window.isSecureContext)return navigator.clipboard.writeText(t).then(()=>true,()=>{selBox();return execCopy()});
 selBox();return Promise.resolve(execCopy())}
function copyBox(){const btn=$('sumcopy');clip($('sumbox').value).then(ok=>{btn.textContent=ok?'Copied':'Copy failed: select the text';
 setTimeout(()=>{btn.textContent='Copy'},2500)})}
function copyText(t,title){$('sumbox').value=t;$('sumtitle').textContent='Summary: '+(title||'app');$('sumwrap').hidden=false;
 return clip(t).then(ok=>ok?'Summary copied: paste it into your bug report. It is also shown below.':'Tap Copy below to copy the summary, then paste it into your bug report.')}
function sum(id){const a=(window._apps||[]).find(x=>x.id==id);rmsg('Making the summary. This can take a minute on some TVs.');
 fetch('/api/summary?id='+id,{cache:'no-store'}).then(async r=>{const t=await r.text();if(!r.ok)throw t;return t})
 .then(t=>copyText(t,a&&a.title)).then(m=>rmsg(m,'ok')).catch(e=>rmsg('Could not get the summary'+(typeof e=='string'&&e?': '+e:''),'err'))}
function rep(){rmsg('Making the report. The download starts when it is ready, which can take a minute on some TVs.')}
async function xl(id,on){const j=await api('/api/extra',JSON.stringify({id:id,on:on}));rmsg(j.msg,j.ok?'ok':'err');refresh()}
function sm(t,c){const m=$('smsg');m.textContent=t;m.className='msg '+(c||'')}
async function useDrive(m){const j=await api('/api/storage/use',JSON.stringify({mount:m}));sm(j.msg,j.ok?'ok':'err');refresh()}
async function mv(id,to){if(busy)return;sm('');prog(true,to=='usb'?'Moving to the USB drive...':'Moving back to internal storage...');try{const j=await api('/api/storage/move',JSON.stringify({id:id,to:to}));sm(j.msg,j.ok?'ok':'err')}catch(e){sm(LOST,'err')}prog(false);refresh()}
function storageCard(s){
 if(!s)return '<div class=empty>Loading...</div>';
 let h='<div class=row2><span class=lbl>Internal storage</span><span>'+(s.internal_free_mb==null?'?':s.internal_free_mb+' MB free')+'</span></div>';
 if(s.jail&&!s.jail.ok)h+='<div class=msg err>USB move is off: '+esc(s.jail.reason||'no verified jail files for this TV')+'</div>';
 if(!s.drives.length)h+='<div class=hint>No USB stick found.</div>';
 s.drives.forEach(d=>{
  const fs=(d.fstype&&d.fstype!='?')?esc(d.fstype):'filesystem unknown';
  const free=d.free_mb==null?'free space unknown':d.free_mb+' MB free';
  const where=d.mounted?'separate drive':'on internal storage';
  h+='<div class=drive><div class=drive-top><span class=drive-name>USB drive &middot; '+esc(d.dev)+'/'+esc(d.part)+'</span>'+
   (d.usable?(s.atl_drive==d.mount?'<span class=drive-badge>app-data drive</span>':'<button class=ghost style="padding:6px 10px;font-size:13px" onclick="useDrive(\''+d.mount+'\')">Use for app data</button>'):'')+
   '</div><div class=drive-path>'+esc(d.mount)+'</div>'+
   '<div class=drive-meta>'+fs+' &middot; '+free+' &middot; '+where+'</div>'+
   (d.usable?'':'<div class=drive-meta style="color:var(--bad)">'+esc(d.reason||'not usable')+'</div>')+'</div>';
 });
 const blocked=s.apps.filter(a=>a.on_usb&&!a.usb_ok);
 if(blocked.length)h+='<div class=msg err>USB drive not connected — reconnect '+(blocked[0].usb_drive||'it')+' to use: '+blocked.map(a=>esc(a.title)).join(', ')+'</div>';
 return h}
const open_={};let last='',lastPlugins='';
function tog(id){open_[id]=!open_[id];const e=document.getElementById('a_'+id.replace(/\./g,'_'));if(e)e.classList.toggle('open',!!open_[id])}
const CHEV='<svg width=18 height=18 viewBox="0 0 24 24"><path d="M6 9l6 6 6-6" fill=none stroke="#e8eaf0" stroke-width=2.4 stroke-linecap=round stroke-linejoin=round></path></svg>';
$('genchev').innerHTML=CHEV;let lastGen='';
function genCard(g){const b=(v,t)=>'<button class="'+(g.memguard==v?'sel':'')+'" data-v='+v+' onclick="gset(this)">'+t+'</button>';
 return '<div class=row2><span class=lbl>Memory guard</span><span class=seg>'+b('off','Off')+b('on','On')+'</span></div>'+
 '<div class=hint>On (the default): an app closes itself when the TV is about to run out of memory (under 10 MB free), before webOS restarts the TV. Off: apps keep running, and webOS may restart the TV if memory runs out. Applies to every app the next time it starts.</div>'}
async function gset(e){const j=await api('/api/general',JSON.stringify({memguard:e.dataset.v}));const m=$('gmsg');m.textContent=j.msg||'';m.className='msg '+(j.ok?'ok':'err');refresh()}
function card(a){const q=esc((a.title||'').replace(/['\\\r\n\u2028\u2029]/g,' ')); /* inside a quoted onclick argument: esc() alone is undone by the HTML parser */return '<div class="app'+(open_[a.id]?' open':'')+'" id="a_'+a.id.replace(/\./g,'_')+'">'+
 '<div class=head onclick="tog(\''+a.id+'\')"><img src="/icon?id='+a.id+'&v='+encodeURIComponent(a.ver)+'" alt="" width=56 height=56 style="border-radius:13px">'+
 '<div class=txt><div class=t>'+esc(a.title)+(a.leanback?'<span class=tag>TV app</span>':'')+'</div><div class=p>'+esc(a.pkg)+' &middot; '+a.mb+' MB</div></div>'+
 '<div class=chev>'+CHEV+'</div></div><div class=more>'+
 '<div class=sec>App settings</div>'+
 '<div class=row2><span class=lbl>Movement</span>'+seg(a.id,'dpad',a.dpad,[['keys','Focus'],['mouse','Cursor']])+'</div>'+
 (a.dpad=='mouse'?'<div class=row2><span class=lbl>Cursor arrow</span>'+seg(a.id,'cursor',a.cursor?'on':'off',[['on','Show'],['off','Hide']])+'</div>':'')+
 '<div class=row2><span class=lbl>Video</span>'+seg(a.id,'hw',a.hw?'on':'off',[['on','Hardware'],['off','Software']])+'</div>'+
 (a.hw?'<div class=row2><span class=lbl>A/V pipeline</span>'+seg(a.id,'av',a.av,[['old','Old'],['new','New']])+'</div>':'')+
 '<div class=row2><span class=lbl>Drawing</span>'+seg(a.id,'skia',a.skia,[['off','Standard'],['gpu','Skia']])+'</div>'+
 '<div class=row2><span class=lbl>Startup</span>'+seg(a.id,'startup',a.startup,[['normal','Normal'],['speed','Optimize']])+'</div>'+
 '<div class=row2><span class=lbl>CPU buffers</span>'+seg(a.id,'buffers',a.buffers,[['auto','Auto'],['small','Low RAM']])+'</div>'+
 '<div class=row2><span class=lbl>4K video</span>'+seg(a.id,'uhd',a.uhd,[['off','Off'],['on','On']])+'</div>'+
 '<div class=row2><span class=lbl>Microphone</span>'+seg(a.id,'mic',a.mic,[['off','Off'],['on','On']])+'</div>'+
 '<div class=row2><span class=lbl>Storage</span><span class=seg><button class="'+(a.usb[0]?'':'sel')+'"'+(a.usb[0]?'':' disabled')+' onclick="mv(\''+a.id+'\',\'internal\')">Internal</button><button class="'+(a.usb[0]?'sel':'')+'"'+(a.usb[0]?' disabled':'')+' onclick="mv(\''+a.id+'\',\'usb\')">USB</button></span>'+(a.usb[0]&&!a.usb[1]?' <b style="color:var(--bad)">USB drive missing</b>':'')+(a.usb_cache_bad?' <b style="color:var(--bad)">USB copy damaged: move it back to Internal</b>':'')+'</div>'+
 '<div class=btns><button class=ghost onclick="rb(\''+a.id+'\',\''+q+'\')">Reinstall</button><button class=bad onclick="rm(\''+a.id+'\',\''+q+'\')">Uninstall</button></div>'+
 '<div class=sec>Logging</div>'+
 '<div class=row2><span class=lbl>Extra logging</span><span class=seg><button class="'+(a.xl?'':'sel')+'" onclick="xl(\''+a.id+'\',false)">Off</button>'+
 '<button class="'+(a.xl?'sel':'')+'" onclick="xl(\''+a.id+'\',true)">On</button></span></div>'+
 (a.xl&&a.xl_once?'<div class=hint>Installed by an older ATL WebOS: extra logging covers only the next start. Tap Reinstall once so it stays on.</div>':'')+
 '<div class=btns><a class=btn onclick="rep()" href="/api/report?id='+a.id+'">Get report</a>'+
 '<button class=ghost onclick="sum(\''+a.id+'\')">Copy summary</button></div></div></div>'}
async function refresh(){let s;try{s=await (await fetch('/api/state',{cache:'no-store'})).json()}catch(e){return}
 if(s.auth===false){location.reload();return}
 $('log').textContent=s.status||'';if(s.busy&&(!busy||theirs)){prog(true,'Busy: '+s.busy);theirs=true}else if(!s.busy&&theirs)prog(false)
 $('storage').innerHTML=storageCard(s.storage);window._apps=s.apps;
 if(s.general){const gk=JSON.stringify(s.general);if(gk!==lastGen){lastGen=gk;$('genbody').innerHTML=genCard(s.general)}}
 const plugs=s.plugins||[];const pk=JSON.stringify(plugs);if(pk!==lastPlugins){lastPlugins=pk;$('drmplugins').innerHTML=drmCard(plugs)}
 const key=JSON.stringify([s.apps,s.legacy]);if(key===last)return;last=key;
 $('apps').innerHTML=s.apps.length?s.apps.map(card).join(''):'<div class=empty>No apps yet. Add your first one above.</div>'
 $('legacy').innerHTML=legacyCard(s.legacy);}
refresh();setInterval(refresh,3000);
