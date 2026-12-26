/* Read-only release packaging. Dependencies are resolved from native route files, not editor metadata. */
(function(g){'use strict';
const REF='objects.ref', slash=p=>String(p).replace(/\\/g,'/'), key=p=>slash(p).toLowerCase(), enc=new TextEncoder();
const model=p=>/\.(gltf|glb)$/i.test(p), asset=p=>/\.(gltf|glb|bin|ktx2|png|jpe?g|webp|dds|tga|bmp|gif|tiff?|hdr|exr)$/i.test(p);
const excluded=p=>p.split('/').some(n=>n==='_editor_backup'||n==='.git'||n.startsWith('_rrs_editor_')||/\.(bak|tmp|old)$/i.test(n)||n==='Thumbs.db'||n==='.DS_Store');
const xmlDecode=s=>s.replace(/&(?:#x([0-9a-f]+)|#(\d+)|(amp|lt|gt|quot|apos));/gi,(_,h,d,n)=>h?String.fromCodePoint(parseInt(h,16)):d?String.fromCodePoint(+d):({amp:'&',lt:'<',gt:'>',quot:'"',apos:"'"}[n]||_));
function resolve(base,uri){uri=slash(uri);if(/^[a-z][a-z0-9+.-]*:|^\/\//i.test(uri)||/[?#\x00-\x1f]/.test(uri))throw Error('Внешний или некорректный URI: '+uri);try{uri=decodeURIComponent(uri);}catch{throw Error('Некорректный URI: '+uri)}uri=slash(uri);if(/[\x00-\x1f:]/.test(uri))throw Error('Некорректный URI: '+uri);const parts=uri.startsWith('/')?[]:base.split('/').slice(0,-1).filter(Boolean);for(const n of uri.split('/')){if(!n||n==='.')continue;if(n==='..'){if(!parts.length)throw Error('Ссылка выходит за пределы маршрута: '+uri);parts.pop();}else parts.push(n);}return parts.join('/');}
async function readModel(file,path){if(/\.gltf$/i.test(path))return JSON.parse((await file.text()).replace(/^\uFEFF/,''));const b=await file.slice(0,20).arrayBuffer(),d=new DataView(b);if(b.byteLength!==20||d.getUint32(0,true)!==0x46546c67||d.getUint32(4,true)!==2||d.getUint32(8,true)!==file.size||d.getUint32(16,true)!==0x4e4f534a||20+d.getUint32(12,true)>file.size)throw Error('Некорректный GLB: '+path);return JSON.parse(await file.slice(20,20+d.getUint32(12,true)).text());}
function placementNames(text,path){const names=new Set();let count=0;for(const chunk of text.split(';')){const lines=chunk.trim().split(/\r?\n/).map(x=>x.trim()).filter(Boolean);if(!lines.length)continue;const line=lines.at(-1),v=line.split(',').map(x=>x.trim());if(v.length>=7&&v[0]&&v.slice(1,7).every(x=>x!==''&&Number.isFinite(+x))){if(lines.slice(0,-1).some(l=>l.includes(',')))throw Error('Неоднозначная запись карты '+path);names.add(v[0]);count++;}else if(lines.some(l=>l.includes(',')))throw Error('Некорректная запись карты '+path+': '+line.slice(0,100));}return {names,count};}
function signalDir(text,route){const read=tag=>xmlDecode((text.match(new RegExp('<'+tag+'(?:\\s[^>]*)?>([\\s\\S]*?)</'+tag+'>','i'))?.[1]||'').trim());const dir=read('SignalModelsDir')||'default-objects',animations=read('SignalAnimationsDir');function interpret(p){const a=[];for(const n of ('data/models/'+slash(p)).split('/')){if(!n||n==='.')continue;if(n==='..'){if(!a.length)throw Error('Путь сигнализации выходит за пределы RRS');a.pop();}else a.push(n);}const s=a.join('/'),prefix='routes/'+route+'/';if(s.toLowerCase().startsWith(prefix.toLowerCase()))return {local:s.slice(prefix.length)};return {external:s};}return {models:interpret(dir),animations:animations?interpret(animations):null};}
const textAsset=p=>/\.(xml|json|ref|conf|cfg|ini|txt|lua|js|csv|yaml|yml|mat|osg|obj|mtl|scene)$/i.test(p);
async function analyze(input,{routeName,repairImages=false,notify=()=>{}}={}){
 if(!routeName||/[\\/:*?"<>|\x00-\x1f]/.test(routeName)||routeName==='.'||routeName==='..')throw Error('Некорректное имя папки маршрута.');
 const files=new Map(),ignored=[];for(const item of input.values()){const p=slash(item.path);if(excluded(p)){ignored.push(item);continue;}if(files.has(key(p)))throw Error('Неоднозначный регистр пути: '+p);files.set(key(p),{path:p,file:item.file});}
 const get=p=>files.get(key(p)),required=p=>{const f=get(p);if(!f)throw Error('Не найден обязательный файл: '+p);return f;};
 required('description.xml');required('topology/topology.xml');const ref=required(REF);required('topology/map/route1.map');
 const refText=(await ref.file.text()).replace(/^\uFEFF/,''),eol=refText.includes('\r\n')?'\r\n':'\n',rows=[],aliases=new Map();
 for(const line of refText.split(/\r?\n/)){if(!line.trim())continue;const c=line.split('\t');if(c.length!==2||!c[0].trim()||!c[1].trim())throw Error('Некорректная строка objects.ref: '+line.slice(0,120));const name=c[0].trim(),p=c[1].trim();if(aliases.has(name.toLowerCase()))throw Error('Неоднозначное имя objects.ref: '+name);const row={name,p,line};aliases.set(name.toLowerCase(),row);rows.push(row);}
 const keep=new Set(),used=new Set(),missing=new Set(),warnings=new Set(),repairs=[],overrides=new Map(),queue=[];let placements=0;
 if(![...files.values()].some(f=>/^topology\/trajectories\/.+\.traj$/i.test(f.path)))warnings.add('Маршрут не содержит траекторий .traj. Архив не является готовым маршрутом для поездки.');
 let terrainSeasons=null;const seasonApi=g.RRSTerrainSeasons;
 const seasonFile=seasonApi&&get(seasonApi.PATH);
 if(seasonFile){try{terrainSeasons=seasonApi.normalize(JSON.parse((await seasonFile.file.text()).replace(/^\uFEFF/,'')));}catch(e){warnings.add('Сезонные связи: '+e.message);}}
 function addFile(p,from,includeSeason=true){const f=get(p);if(!f){missing.add(from+' → '+p);return false;}const k=key(f.path);if(!keep.has(k)){keep.add(k);if(model(k))queue.push(f);
   if(includeSeason&&seasonApi?.safePath(f.path)){for(const season of seasonApi.SEASONS)for(const variant of seasonApi.conventional(f.path,season))if(get(variant))addFile(variant,from,false);}
 }return true;}
 if(terrainSeasons)for(const [base,variants] of Object.entries(terrainSeasons.textures)){
  let found=get(base); if(found)addFile(found.path,seasonApi.PATH);else warnings.add('Не найдена исходная сезонная текстура: '+base);
  for(const path of Object.values(variants)){found=get(path);if(found)addFile(found.path,seasonApi.PATH);else warnings.add('Не найден сезонный вариант (используется запасной): '+path);}
 }
 function useAlias(name,from,strict=false){const row=aliases.get(name.toLowerCase());if(!row){if(strict)missing.add(from+' → нет записи objects.ref: '+name);return false;}if(strict&&row.name!==name){missing.add(from+' → регистр имени не совпадает: '+name+' / '+row.name);return false;}if(used.has(row.name.toLowerCase()))return true;used.add(row.name.toLowerCase());try{addFile(resolve(REF,row.p),from+' · '+row.name);}catch(e){missing.add(from+' · '+row.name+' → '+e.message);}return true;}
 // Preserve non-resource game configuration (including scenarios) even if not recognized by the editor.
 for(const f of files.values())if(!asset(f.path)&&key(f.path)!==REF)keep.add(key(f.path));
 for(const f of files.values())if(/\.map$/i.test(f.path)&&!/^models\/|^textures\//i.test(f.path)){const r=placementNames(await f.file.text(),f.path);placements+=r.count;for(const n of r.names)useAlias(n,f.path,true);}
 if(g.RRSTopologyIntegrity){const topologyState=await g.RRSTopologyIntegrity.diskState(files);for(const msg of g.RRSTopologyIntegrity.audit(topologyState).values())warnings.add('Топология: '+msg);}
 const config=get('topology/models-config.xml'),dir=signalDir(config?await config.file.text():'',routeName),topology=await required('topology/topology.xml').file.text();
 // Other resource families (scenario attachments, route preview, sound packs) can be implicitly loaded. Preserve rather than guess.
 const resourceRoots=['models/','textures/','rm_signals/',...(dir.models.local?[key(dir.models.local).replace(/\/$/,'')+'/']:[])];
 for(const f of files.values()){const p=key(f.path),known=resourceRoots.some(prefix=>p.startsWith(prefix));if(asset(p)&&!known)addFile(f.path,'Дополнительный ресурс маршрута');if(known&&!asset(p)&&!textAsset(p))warnings.add('Нераспознанный формат сохранён: '+f.path);}
 const signals=new Set([...topology.matchAll(/<SignalModel(?:Fwd|Bwd)\s*>([\s\S]*?)<\/SignalModel(?:Fwd|Bwd)\s*>/gi)].map(m=>xmlDecode(m[1].trim())).filter(n=>n&&n!=='empty_line'));
 for(const n of signals){if(dir.models.local){const base=dir.models.local+'/'+n,candidates=/\.(gltf|glb)$/i.test(n)?[base]:[base+'.gltf',base+'.glb'];const present=candidates.filter(p=>get(p));if(present.length!==1)missing.add('Светофор '+n+' → '+(present.length?'неоднозначная модель':candidates.join(' / ')));else addFile(present[0],'Светофор '+n);}else if(dir.models.external?.toLowerCase()==='data/models/default-objects'){warnings.add('Штатные модели светофоров берутся из RRS: '+dir.models.external);}else missing.add('Внешняя библиотека светофоров: '+dir.models.external+'. Перенесите используемые ресурсы в маршрут перед экспортом.');}
 if(signals.size&&dir.animations?.external&&!dir.animations.external.startsWith('data/'))missing.add('Внешняя папка анимаций: '+dir.animations.external);
 // Inspect game config/scripts for additional explicit references, outside placement maps.
 // Exact tokens (including + in signal names) and explicit paths, no basename guessing for placed objects.
 const byName=new Map();for(const f of files.values())if(asset(f.path)){const base=key(f.path).split('/').at(-1);for(const n of [base,model(base)?base.replace(/\.(gltf|glb)$/i,''):base]){if(!byName.has(n))byName.set(n,new Set());byName.get(n).add(f.path);}}
 for(const f of files.values())if(key(f.path)!==REF&&!asset(f.path)&&textAsset(f.path)){
  const t=await f.file.text();
  if(/\.lua$|\.js$/i.test(f.path)&&/\b(?:loadModel|addObject|setModel|spawnObject|loadTexture)\s*\(\s*[^'"]|\b(?:loadModel|addObject|setModel|spawnObject|loadTexture)\s*\([^\n]*\.\./i.test(t)){
    warnings.add('Динамическая ссылка сценария: '+f.path+'. Для безопасности все ресурсы и записи objects.ref сохранены.');
    for(const row of rows)useAlias(row.name,f.path);for(const candidate of files.values())if(asset(candidate.path))addFile(candidate.path,f.path);
  }
  function scanToken(token){token=xmlDecode(token.trim());const v=key(token);if(!v)return;if(aliases.has(v))useAlias(token,f.path);if(v.includes('/')){for(const p of [v.replace(/^\/+/,''),(()=>{try{return resolve(f.path,token)}catch{return ''}})()])if(p&&get(p)&&asset(p))addFile(p,f.path);}else if(byName.has(v)){for(const p of byName.get(v))addFile(p,f.path);}}
  for(const [token] of t.matchAll(/[\p{L}\p{N}_@.+\-/\\%]+/gu))scanToken(token);
  for(const m of t.matchAll(/"([^"\r\n]+)"|'([^'\r\n]+)'|>([^<>\r\n]+)</g))scanToken(m[1]||m[2]||m[3]);
 }
 // XML topology uses native signal names. Config scanning may retain duplicate basenames conservatively.
 let scanned=0;for(let i=0;i<queue.length;i++){
  const f=queue[i];notify('Проверка моделей: '+(++scanned)+' / '+queue.length);let j;try{j=await readModel(f.file,f.path);}catch(e){missing.add(f.path+' → не удалось прочитать GLTF/GLB: '+e.message);continue;}
  let changed=false;for(const [kind,items] of [['buffer',j.buffers||[]],['image',j.images||[]]])for(const item of items){if(typeof item.uri!=='string'||/^data:/i.test(item.uri))continue;let p;try{p=resolve(f.path,item.uri);}catch(e){missing.add(f.path+' → '+e.message);continue;}if(!get(p)&&kind==='image'&&/\.(?:png|jpe?g)$/i.test(p)&&get(p.replace(/\.[^.]+$/,'.ktx2'))&&repairImages&&/\.gltf$/i.test(f.path)){const replacement=item.uri.replace(/\.[^.]+$/,'.ktx2').replace(/\\/g,'/');repairs.push(f.path+' · '+item.uri+' → '+replacement);item.uri=replacement;changed=true;p=resolve(f.path,replacement);}addFile(p,f.path);}
  // Preserve extension URI resources too, except embedded data URIs.
  const walk=x=>{if(!x||typeof x!=='object')return;for(const [k,v] of Object.entries(x)){if(k==='uri'&&typeof v==='string'&&!/^data:/i.test(v)){try{addFile(resolve(f.path,v),f.path);}catch(e){missing.add(f.path+' → '+e.message);}}else if(typeof v==='object')walk(v);}};walk(j);
  if(changed)overrides.set(key(f.path),new Blob([JSON.stringify(j)],{type:'model/gltf+json'}));if(scanned%20===0)await new Promise(r=>setTimeout(r,0));
 }
 // Preserve ancillary animation XML and unknown game file types. Only confirmed unused resources are excluded.
 const output=new Map();for(const [k,f] of files)if(keep.has(k))output.set(f.path,overrides.get(k)||f.file);
 const retained=rows.filter(r=>used.has(r.name.toLowerCase()));output.set(ref.path,new Blob([retained.map(r=>r.line).join(eol)+(retained.length?eol:'')],{type:'text/plain'}));
 let turnoutReport=null;
 if(g.RRSNgTurnouts){const api=g.RRSNgTurnouts,existing=get(api.PATH);try{const old=existing?await existing.file.text():null;if(old!==null&&!api.ownManifest(old)){warnings.add('Существующая внешняя анимация стрелок сохранена без изменений.');turnoutReport={external:true};}else{turnoutReport=await api.generate(async p=>overrides.get(key(p))||get(p)?.file,notify);for(const warning of turnoutReport.warnings)warnings.add(warning);for(const p of [...output.keys()])if(p===api.PATH||api.managedAsset(p))output.delete(p);for(const [p,v] of turnoutReport.output)output.set(p,new Blob([v],{type:p.endsWith('.gltf')?'model/gltf+json':'application/octet-stream'}));if(turnoutReport.manifest.bindings.length)warnings.add('Анимация NG: '+turnoutReport.manifest.bindings.length+' стрелочных привязок, '+turnoutReport.generated+' семейств.');}}catch(e){warnings.add('Анимация NG не обновлена: '+e.message+'. Исходные стрелки сохранены.');}}
 const omitted=[...ignored,...[...files].filter(([k,f])=>!output.has(f.path)&&k!==REF).map(([,f])=>f)];
 const size=[...output.values()].reduce((s,f)=>s+f.size,0),removedBytes=omitted.reduce((s,f)=>s+f.file.size,0)+Math.max(0,ref.file.size-output.get(ref.path).size);
 return {output,omitted,missing:[...missing],warnings:[...warnings],repairs,placements,signals:signals.size,models:[...output.keys()].filter(model).length,refs:retained.length,originalRefs:rows.length,size,removedBytes,inputCount:input.size,turnoutReport};
}
const crcTable=Uint32Array.from({length:256},(_,i)=>{let c=i;for(let k=0;k<8;k++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c>>>0});
async function crc32(file){let c=0xffffffff;const reader=file.stream().getReader();try{while(true){const {value,done}=await reader.read();if(done)break;for(const x of value)c=crcTable[(c^x)&255]^(c>>>8);}}finally{reader.releaseLock();}return (c^0xffffffff)>>>0;}
async function zip(output,routeName,notify=()=>{}){if(output.size>=65535)throw Error('Больше 65 534 файлов: ZIP64 пока не поддерживается.');const parts=[],central=[];let offset=0,centralSize=0,i=0;const now=new Date(),date=((Math.max(1980,now.getFullYear())-1980)<<9)|((now.getMonth()+1)<<5)|now.getDate(),time=(now.getHours()<<11)|(now.getMinutes()<<5)|(now.getSeconds()>>1);const max=0xffffffff;
 for(const [p,f] of output){if(p.split('/').some(n=>!n||n==='.'||n==='..'||/[\\:\x00-\x1f]/.test(n)))throw Error('Некорректный путь в ZIP: '+p);const name=enc.encode(routeName+'/'+p);if(name.length>65535||f.size>=max||offset+f.size+name.length+76>=max)throw Error('Размер превышает предел обычного ZIP (4 ГБ).');const crc=await crc32(f);let data=f,method=0;
  if(typeof CompressionStream!=='undefined'&&f.size>=256&&!/\.(ktx2|png|jpe?g|webp|zip|gz|glb)$/i.test(p)){try{const b=await new Response(f.stream().pipeThrough(new CompressionStream('deflate-raw'))).blob();if(b.size<f.size){data=b;method=8;}}catch{}}
  const h=new Uint8Array(30+name.length),v=new DataView(h.buffer),u=(o,n)=>v.setUint16(o,n,true),l=(o,n)=>v.setUint32(o,n,true);l(0,0x04034b50);u(4,20);u(6,0x800);u(8,method);u(10,time);u(12,date);l(14,crc);l(18,data.size);l(22,f.size);u(26,name.length);h.set(name,30);
  const c=new Uint8Array(46+name.length),d=new DataView(c.buffer),cu=(o,n)=>d.setUint16(o,n,true),cl=(o,n)=>d.setUint32(o,n,true);cl(0,0x02014b50);cu(4,20);cu(6,20);cu(8,0x800);cu(10,method);cu(12,time);cu(14,date);cl(16,crc);cl(20,data.size);cl(24,f.size);cu(28,name.length);cl(42,offset);c.set(name,46);parts.push(h,data);central.push(c);offset+=h.length+data.size;centralSize+=c.length;notify('Упаковка: '+(++i)+' / '+output.size);if(i%15===0)await new Promise(r=>setTimeout(r,0));
 }
 if(offset+centralSize+22>=max)throw Error('Размер превышает предел ZIP (4 ГБ).');const end=new Uint8Array(22),d=new DataView(end.buffer);d.setUint32(0,0x06054b50,true);d.setUint16(8,output.size,true);d.setUint16(10,output.size,true);d.setUint32(12,centralSize,true);d.setUint32(16,offset,true);return new Blob([...parts,...central,end],{type:'application/zip'});
}
g.RRSRouteExport={analyze,zip,resolve,placementNames,signalDir};})(typeof window==='undefined'?globalThis:window);
