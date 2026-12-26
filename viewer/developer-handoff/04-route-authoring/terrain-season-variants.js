/* Route-local seasonal KTX2 linkage. No texture copying, rebaking, or glTF rewriting. */
(function(root){'use strict';
const PATH='terrain-season-variants.json', SEASONS=['spring','summer','fall','winter'], LIMIT=5000;
const labels={spring:'Весна',summer:'Лето',fall:'Осень',winter:'Зима'};
const empty=()=>({version:1,textures:{}});
const seasonOf=s=>s==='autumn'?'fall':s;
function safePath(value) {
 return typeof value==='string' && value.length<=300 && /^textures\/.+\.ktx2$/i.test(value)
   && !/[\\:?#%\u0000-\u001f]/.test(value)
   && value.split('/').every(c=>c!=='.'&&c!=='..'&&c&&c===c.trim()&&!/[. ]$/.test(c))
   && !/(?:^|\/)(?:_studio_baked|tunnel_baked|_editor_backup)(?:\/|$)/i.test(value);
}
function normalize(doc) {
 if(!doc||typeof doc!=='object'||Array.isArray(doc)||doc.version!==1||!doc.textures||typeof doc.textures!=='object'||Array.isArray(doc.textures))throw Error('Неверный формат '+PATH);
 const out=empty(),seen=new Set(),entries=Object.entries(doc.textures);
 if(entries.length>LIMIT)throw Error('Слишком много сезонных связей.');
 for(const [key,raw] of entries.sort((a,b)=>a[0].toLowerCase().localeCompare(b[0].toLowerCase(),'en'))){
  if(!safePath(key)||seen.has(key.toLowerCase())||!raw||typeof raw!=='object'||Array.isArray(raw))throw Error('Некорректная базовая текстура: '+key);
  seen.add(key.toLowerCase()); const row={};
  for(const [source,value] of Object.entries(raw)){
   if(!SEASONS.includes(seasonOf(source))||!safePath(value))throw Error('Некорректный сезонный вариант: '+key+' / '+source);
   if(row[seasonOf(source)] && row[seasonOf(source)]!==value)throw Error('Два варианта осени: '+key);
   row[seasonOf(source)]=value;
  }
  if(Object.keys(row).length)out.textures[key]=Object.fromEntries(SEASONS.filter(s=>row[s]).map(s=>[s,row[s]]));
 }
 return out;
}
function conventional(base,season){
 if(!safePath(base)||!SEASONS.includes(seasonOf(season)))return [];
 const m=base.match(/^textures\/terrain\/(.+)$/i); if(!m)return [];
 const rel=m[1].replace(/^(?:spring|summer|fall|autumn|winter)\//i,'');
 return [...(seasonOf(season)==='fall'?['fall','autumn']:[seasonOf(season)])].map(s=>'textures/terrain/'+s+'/'+rel);
}
function candidates(base,season,manifest){
 const entry=Object.entries(manifest?.textures||{}).find(([p])=>p.toLowerCase()===base.toLowerCase())?.[1];
 return [...new Set([entry?.[seasonOf(season)],...conventional(base,season),base].filter(safePath))];
}
function routePath(f,relative){
 return String(relative?relative(f):(f.relativePath||f.webkitRelativePath||f.name)||'').replace(/\\/g,'/').replace(/^(?:[^/]+\/)?(?=textures\/|terrain-season-variants\.json$)/i,'');
}
async function capture(files,relative,state,raw){
 state.terrainSeasons=empty();state.terrainSeasonsError='';
 const f=files.find(f=>!f.libraryResource&&routePath(f,relative).toLowerCase()===PATH);
 if(!f)return;
 const text=await f.text();raw.set(PATH,text);
 try{
  if(text.length>8*1024*1024)throw Error('Слишком большой файл.');
  state.terrainSeasons=normalize(JSON.parse(text.replace(/^\uFEFF/,'')));
 }catch(e){state.terrainSeasons=null;state.terrainSeasonsError=e.message;}
}
function planAssets(source,state,changes){
 if(state.terrainSeasons==null||JSON.stringify(state.terrainSeasons)===JSON.stringify(source.base.terrainSeasons))return;
 const doc=normalize(state.terrainSeasons);
 if(Object.keys(doc.textures).length||source.raw.has(PATH))changes.set(PATH,JSON.stringify(doc,null,2)+'\n');
}
function panel(parent,state,cat,api,rerender,notify){
 if(!api.canImportDem?.())return;
 const d=document.createElement('details'),head=document.createElement('summary');head.textContent='Сезонные варианты для Viewer';d.id='lsTerrainSeasonVariants';d.className='landscape-textures';d.append(head);parent.append(d);
 if(state.terrainSeasonsError){const p=document.createElement('p');p.textContent='Файл оставлен без изменений: '+state.terrainSeasonsError;d.append(p);return;}
 const files=new Map(cat.filter(t=>!t.file.libraryResource&&safePath(t.path)).map(t=>[t.path.toLowerCase(),t.path]));
 if(!files.size){const p=document.createElement('small');p.textContent='В маршруте не найдено подходящих KTX2 в textures/. ';d.append(p);return;}
 const hint=document.createElement('small');hint.className='beginner-help';hint.textContent='Связь меняет только выбор файла в Viewer; исходные пути и текстуры не переписываются. Пустое поле оставляет автопоиск по папкам сезонов и исходный вариант. Ctrl+S — сохранить.';d.append(hint);
 const list=document.createElement('datalist');list.id='lsSeasonTextureNames';
 for(const p of files.values()){const opt=document.createElement('option');opt.value=p;list.append(opt);}d.append(list);
 const fields=new Map();
 function input(key,title){const l=document.createElement('label'),e=document.createElement('input');l.textContent=title;e.type='text';e.setAttribute('list',list.id);e.autocomplete='off';e.id='lsSeasonVariant-'+key;e.maxLength=300;l.append(e);d.append(l);fields.set(key,e);return e;}
 const base=input('base','Исходная KTX2, указанная в GLTF');
 const doc=state.terrainSeasons||empty();let selected=state.terrainSeasonPanelBase||Object.keys(doc.textures)[0]||'';
 for(const season of SEASONS)input(season,labels[season]);
 const preview=document.createElement('small');preview.setAttribute('role','status');d.append(preview);
 function update(){
  selected=base.value.trim();state.terrainSeasonPanelBase=selected;
  const old=Object.entries(doc.textures).find(([p])=>p.toLowerCase()===selected.toLowerCase())?.[1]||{};
  for(const s of SEASONS)fields.get(s).value=old[s]||'';
  preview.textContent=SEASONS.map(s=>{const p=conventional(selected,s).map(v=>files.get(v.toLowerCase())).find(Boolean);return labels[s]+': '+(p||'исходная');}).join(' · ');
 }
 base.value=selected;base.onchange=update;update();
 const save=document.createElement('button');save.type='button';save.textContent='Сохранить связи в проекте';save.disabled=!!state.modelsProtected;d.append(save);
 save.onclick=()=>{
  if(state.modelsProtected||!api.canImportDem?.())return;
  try{
   const p=files.get(base.value.trim().toLowerCase());
   if(!p)throw Error('Укажите существующую исходную KTX2 из списка.');
   const next=structuredClone(doc);
   for(const k of Object.keys(next.textures))if(k.toLowerCase()===p.toLowerCase())delete next.textures[k];
   const row={};
   for(const s of SEASONS){const v=fields.get(s).value.trim();if(!v)continue;const path=files.get(v.toLowerCase());if(!path)throw Error(labels[s]+': укажите существующую KTX2 из списка.');row[s]=path;}
   if(Object.keys(row).length)next.textures[p]=row;
   const valid=normalize(next);if(JSON.stringify(valid)===JSON.stringify(doc)){notify('Сезонные связи не изменились.');return;}
   api.pushHistory();state.terrainSeasons=valid;state.terrainSeasonPanelBase=p;rerender();notify('Сезонные связи обновлены. Ctrl+S — сохранить маршрут.');
   const n=document.getElementById(d.id);if(n)n.open=true;
  }catch(e){notify(e.message);}
 };
}
root.RRSTerrainSeasons={PATH,SEASONS,empty,safePath,normalize,conventional,candidates,capture,planAssets,panel};
})(typeof window==='undefined'?globalThis:window);
