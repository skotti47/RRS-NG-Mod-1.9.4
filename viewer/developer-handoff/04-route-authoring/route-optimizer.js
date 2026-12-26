/* Conservative, route-local asset audit. Never touches shared libraries or the undo backups. */
(function(root){'use strict';
const REF='objects.ref',MAP='topology/map/route1.map';
const norm=p=>String(p||'').replace(/\\/g,'/').replace(/^\/+/, '').toLowerCase();
const base=p=>norm(p).split('/').at(-1),stem=p=>base(p).replace(/\.[^.]+$/,'');
const generated=n=>/^rrs_(?:landscape_[a-z0-9_]{1,60}|ks_[a-z0-9_]{1,50}|(?:mirror|nasip)_[a-f0-9]{16})$/i.test(n);
const model=p=>/^models\/.+\.(?:gltf|glb)$/i.test(p),resource=p=>/^models\/.+\.bin$/i.test(p)||/^textures\/terrain\/_studio_baked\/rrs_landscape_[a-z0-9_]+\.ktx2$/i.test(p);
const textFile=p=>/\.(?:map|xml|json|ref|conf|cfg|ini|txt|lua|js|csv|yaml|yml|mat|osg|obj|mtl|scene|traj)$/i.test(p);
const tokens=t=>String(t).toLowerCase().matchAll(/[\p{L}\p{N}_.@-]+/gu);
const equalFile=(a,b)=>a.size===b.size&&a.lastModified===b.lastModified;
async function list(handle,{notify=()=>{},backup=false}={}){const out=new Map();let count=0;async function walk(dir,prefix){for await(const [name,h] of dir.entries()){if(name==='.git'||(!backup&&name==='_editor_backup'))continue;const path=prefix?prefix+'/'+name:name;if(h.kind==='directory')await walk(h,path);else{const file=await h.getFile(),key=norm(path);if(out.has(key))throw Error('Неоднозначный регистр пути: '+path);out.set(key,{path,file});if(++count%50===0){notify('Чтение файлов: '+count);await new Promise(r=>setTimeout(r,0));}}}}await walk(handle,'');return out;}
function refRows(text){return text.split(/(?<=\n)/).filter(Boolean).map(raw=>{const cells=raw.trim().split('\t');return {raw,name:cells.length===2?cells[0].trim().toLowerCase():null,target:cells.length===2?norm(cells[1].trim()):null};});}
async function modelText(file,path){if(/\.gltf$/i.test(path))return await file.text();const b=await file.slice(0,20).arrayBuffer(),d=new DataView(b);if(b.byteLength<20||d.getUint32(0,true)!==0x46546c67||d.getUint32(4,true)!==2||d.getUint32(16,true)!==0x4e4f534a||20+d.getUint32(12,true)>file.size)throw Error('Некорректный GLB: '+path);return new TextDecoder().decode(new Uint8Array(await file.slice(20,20+d.getUint32(12,true)).arrayBuffer())).trim();}
// Some legacy exporters write nan/inf instead of JSON numbers. Tokenize strings
// first so file names/URIs containing these words are never changed.
function parseModelForAudit(text){
 try{return {json:JSON.parse(text),legacy:false};}catch(original){
  let replaced=0;const fixed=text.replace(/"(?:\\[\s\S]|[^"\\])*"|(?<=[\s[:,])[-+]?(?:nan|infinity|inf)(?=\s*[,}\]])/gi,token=>{if(token[0]==='"')return token;replaced++;return 'null';});
  if(!replaced)throw original;
  return {json:JSON.parse(fixed),legacy:true};
 }
}
async function analyze(files,{notify=()=>{},includeOriginal=false}={}){
 notify('Анализ ссылок: 0 / '+files.size,{done:0,total:files.size});const warnings=[],protect=new Set(),assets=new Map(),refs=files.get(REF),map=files.get(MAP);if(!refs||!map)throw Error('Не найдены objects.ref или topology/map/route1.map. Очистка недоступна.');
 const refText=await refs.file.text(),rows=refRows(refText);const usedTokens=new Set(),ordinary=[];
 // A model group consists of models and same-stem generated buffers/baked textures. Ordinary assets are report-only unless explicitly selected.
 for(const [p,f] of files)if(model(p)||resource(p)&&generated(stem(p))){const n=stem(p);let a=assets.get(n);if(!a)assets.set(n,a={name:n,generated:generated(n),files:[],models:[],aliases:new Set([n]),dependencies:new Set()});a.files.push(p);if(model(p))a.models.push(p);}
 // Bind aliases to their exact local path. Ambiguous names, duplicate basenames and malformed reference rows keep assets protected.
 const byPath=new Map();for(const a of assets.values())for(const p of a.models)byPath.set(p,a);
 const aliasTargets=new Map();for(const row of rows){if(!row.name||!row.target){for(const [t] of tokens(row.raw)){usedTokens.add(t);usedTokens.add(stem(t));}continue;}const a=byPath.get(row.target);if(a){a.aliases.add(row.name);if(!aliasTargets.has(row.name))aliasTargets.set(row.name,new Set());aliasTargets.get(row.name).add(a.name);}else{for(const [t] of tokens(row.target)){if(assets.has(stem(t)))protect.add(stem(t));}}}
 if(root.RRSTopologyIntegrity){try{const topology=await root.RRSTopologyIntegrity.diskState(files);for(const msg of root.RRSTopologyIntegrity.audit(topology).values())warnings.push('Топология: '+msg);for(const sig of root.RRSTopologyIntegrity.signals(topology).values()){const name=norm(sig.model),n=stem(name);for(const a of assets.values())if(a.name===n||a.aliases.has(name)||a.aliases.has(n))protect.add(a.name);}}catch(e){warnings.push('Проверка сигнализации не пройдена: '+e.message);for(const a of assets.values())protect.add(a.name);}}
 const wanted=new Set();for(const a of assets.values()){if(a.models.length>1)protect.add(a.name);for(const n of a.aliases){wanted.add(n);wanted.add(base(n));if(!/^[\p{L}\p{N}_.@/-]+$/u.test(n))protect.add(a.name);}}for(const ns of aliasTargets.values())if(ns.size>1)for(const n of ns)protect.add(n);
 // Scan all route text/configuration including auxiliary maps, profile/landscape/catenary metadata, unknown user XML etc. Keep any referenced alias or filename.
 // All glTF and GLB documents are also scanned for dependency names, even if they are not currently placed.
 let scanned=0,broken=false;for(const [p,f] of files){if(p===REF)continue;if(p==='_rrs_editor_base_map.json')continue; // map settings contain image data, not game resource references
  if(/\.(?:gltf|glb)$/i.test(p)){try{const parsed=parseModelForAudit(await modelText(f.file,p)),json=parsed.json,owner=byPath.get(p);if(parsed.legacy){if(owner)protect.add(owner.name);warnings.push('Старая модель с NaN/Inf сохранена без изменений: '+f.path+' (ссылки проверены).');}const stack=[json];while(stack.length){const x=stack.pop();if(!x||typeof x!=='object')continue;for(const [k,v] of Object.entries(x)){if(k==='uri'&&typeof v==='string'&&!/^data:/i.test(v)){let u;try{u=decodeURIComponent(v);}catch{u=v;}const n=stem(u);if(owner)owner.dependencies.add(n);if(n!==owner?.name)protect.add(n);}else if(v&&typeof v==='object')stack.push(v);else if(typeof v==='string'&&!/^data:/i.test(v)){for(const [t] of tokens(v)){const n=stem(t);if(n!==owner?.name&&assets.has(n))protect.add(n);}}}}}catch(e){warnings.push('Не удалось прочитать модель '+f.path+': '+e.message);broken=true;}}
  else if(textFile(p)){try{const text=await f.file.text();for(const [t] of tokens(text)){if(wanted.has(t))usedTokens.add(t);if(t.includes('.')&&wanted.has(stem(t)))usedTokens.add(stem(t));} // conservative exact matching, including names with Cyrillic
  }catch(e){warnings.push('Не удалось прочитать '+f.path);broken=true;}}
  if(++scanned%50===0){notify('Анализ ссылок: '+scanned+' / '+files.size,{done:scanned,total:files.size});await new Promise(r=>setTimeout(r,0));}}
 // Alias with a slash may appear in configs; its final component is also tested. Preserve referenced ordinary buffers and all ordinary textures.
 const candidates=[];for(const a of assets.values()){if(a.aliases.size&&[...a.aliases].some(n=>usedTokens.has(n)||usedTokens.has(base(n))))protect.add(a.name);if(protect.has(a.name)||broken)continue;
  if(!a.generated){if(a.models.length!==1)continue;ordinary.push({name:a.name,paths:a.models.slice(),bytes:a.models.reduce((s,p)=>s+files.get(p).file.size,0)});if(!includeOriginal)continue;
   // Only the model file is removed for original resources. Buffers/texture libraries may be shared or intended for other assets.
   candidates.push({...a,files:a.models.slice()});continue;}
  // Generated dependencies may have multiple owners. Protect any same-stem group referenced by another model; never delete unrelated resource names.
  candidates.push(a);
 }
 const deleting=new Set(candidates.flatMap(a=>a.files));const removeRows=new Set(rows.filter(r=>r.target&&deleting.has(r.target)));const newRef=rows.filter(r=>!removeRows.has(r)).map(r=>r.raw).join('');
 const entries=[...deleting].map(p=>files.get(p)).sort((a,b)=>a.path.localeCompare(b.path));const bytes=entries.reduce((s,x)=>s+x.file.size,0);
 return {entries,bytes,modelCount:candidates.length,generatedCount:candidates.filter(a=>a.generated).length,ordinary,refText,newRef,warnings,broken,filesCount:files.size};
}
async function dirAt(root,path,create=false){const pieces=path.split('/'),name=pieces.pop();let d=root;for(const p of pieces)d=await d.getDirectoryHandle(p,{create});return {d,name};}
async function get(root,path){const {d,name}=await dirAt(root,path);return (await d.getFileHandle(name)).getFile();}
async function put(root,path,data){const {d,name}=await dirAt(root,path,true),f=await d.getFileHandle(name,{create:true}),w=await f.createWritable();try{await w.write(data);await w.close();}catch(e){await w.abort?.().catch(()=>{});throw e;}}
async function del(root,path){const {d,name}=await dirAt(root,path);await d.removeEntry(name);}
async function verify(a,b){if(a.size!==b.size)return false;const block=1024*1024;for(let i=0;i<a.size;i+=block){const aa=new Uint8Array(await a.slice(i,i+block).arrayBuffer()),bb=new Uint8Array(await b.slice(i,i+block).arrayBuffer());for(let j=0;j<aa.length;j++)if(aa[j]!==bb[j])return false;}return true;}
const signature=p=>JSON.stringify([p.refText,p.entries.map(e=>[e.path,e.file.size,e.file.lastModified])]);
async function execute(route,backupRoot,prior,{notify=()=>{},includeOriginal=false}={}){
 if(!route||!backupRoot)throw Error('Нет папки маршрута или резервных копий.');if(!prior.entries.length)return null;
 // Re-scan immediately before deletion, so the preview cannot remove files added to the route meanwhile.
 notify('Повторная проверка файлов перед очисткой…');const scanned=await list(route,{notify:(t,p)=>notify('Повторная проверка · '+t,p)});const fresh=await analyze(scanned,{notify:(t,p)=>notify('Повторная проверка · '+t,p),includeOriginal});if(fresh.broken||signature(fresh)!==signature(prior))throw Error('Файлы маршрута изменились. Выполните анализ ещё раз.');
 const id=new Date().toISOString().replace(/[:.]/g,'-')+'-'+Math.random().toString(36).slice(2,8),backup=await backupRoot.getDirectoryHandle(id,{create:true});
 const origRef=await get(route,REF);if(await origRef.text()!==prior.refText)throw Error('objects.ref изменился.');
 const files=[{path:REF,file:origRef},...fresh.entries];notify('Создание резервной копии…',{done:0,total:files.length});let i=0;
 for(const e of files){await put(backup,e.path,e.file);if(!await verify(e.file,await get(backup,e.path)))throw Error('Не удалось проверить резервную копию '+e.path);notify('Резервная копия: '+(++i)+' / '+files.length,{done:i,total:files.length});}
 await put(backup,'manifest.json',JSON.stringify({version:1,route:route.name,created:new Date().toISOString(),files:files.map(e=>e.path),removedBytes:fresh.bytes},null,2));
 // Re-check route inventory after copying; an external writer must not change the reachability graph during cleanup.
 notify('Контроль изменений после резервного копирования…');const latest=await list(route,{notify:(t,p)=>notify('Контроль изменений · '+t,p)});if(latest.size!==scanned.size||[...scanned].some(([p,e])=>!latest.has(p)||!equalFile(e.file,latest.get(p).file)))throw Error('Маршрут изменился во время подготовки копии. Повторите анализ.');
 // Re-check all affected files after copying; then delete with rollback on error.
 for(const e of files){const now=await get(route,e.path);if(!equalFile(e.file,now)&&!await verify(e.file,now))throw Error('Файл изменился после анализа: '+e.path);}
 const attempted=[];let refAttempt=false;try{if(fresh.newRef!==fresh.refText){refAttempt=true;await put(route,REF,fresh.newRef);}for(const e of fresh.entries){attempted.push(e.path);notify('Удаление '+attempted.length+' / '+fresh.entries.length,{done:attempted.length-1,total:fresh.entries.length});await del(route,e.path);}}
 catch(e){const failures=[];for(const p of attempted)try{await put(route,p,await get(backup,p));}catch{failures.push(p);}if(refAttempt)try{await put(route,REF,await get(backup,REF));}catch{failures.push(REF);}throw Error('Очистка прервана: '+e.message+(failures.length?' · Восстановите из копии: '+failures.join(', '):' · Изменения восстановлены')+' · Копия '+id);}
 notify('Удаление завершено',{done:fresh.entries.length,total:fresh.entries.length});return {id,bytes:fresh.bytes,count:fresh.entries.length};
}
root.RRSRouteOptimizer={list,analyze,execute,generated};})(typeof window==='undefined'?globalThis:window);
