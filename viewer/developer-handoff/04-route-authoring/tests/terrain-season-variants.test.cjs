const A=require('node:assert/strict'),vm=require('node:vm'),fs=require('node:fs'),path=require('node:path');
const ROOT=path.resolve(__dirname,'..');const ctx={console,Blob,TextDecoder,TextEncoder,Uint8Array,DataView,structuredClone,setTimeout,clearTimeout,Response,CompressionStream};ctx.window=ctx;vm.createContext(ctx);
for(const f of ['terrain-season-variants.js','native-save.js','route-export.js','route-optimizer.js'])vm.runInContext(fs.readFileSync(path.join(ROOT,f),'utf8'),ctx);
const S=ctx.RRSTerrainSeasons,N=ctx.RRSNativeSave,E=ctx.RRSRouteExport,O=ctx.RRSRouteOptimizer, plain=x=>JSON.parse(JSON.stringify(x));
const base='textures/terrain/summer/fields/dirt.ktx2', autumn='textures/terrain/autumn/fields/dirt.ktx2',fall='textures/terrain/fall/fields/dirt.ktx2', winter='textures/custom/snow-dirt.ktx2', implicit='textures/terrain/fields/grass.ktx2', implicitSnow='textures/terrain/winter/fields/grass.ktx2';
const doc={version:1,textures:{[base]:{autumn, winter}}};
(async()=>{
 A.deepEqual(plain(S.conventional(base,'autumn')),[fall,autumn]); A.deepEqual(plain(S.conventional(implicit,'winter')),[implicitSnow]);
 A.deepEqual(plain(S.candidates(base,'fall',S.normalize(doc))),[autumn,fall,base]); A.deepEqual(plain(S.candidates(base,'summer',null)),[base]);
 A.throws(()=>S.normalize({version:1,textures:{[base]:{winter:'../private.ktx2'}}}));A.throws(()=>S.normalize({version:1,textures:{[base]:{winter:'textures/%2e%2e/bad.ktx2'}}}));
 A.throws(()=>S.normalize({version:1,textures:{[base]:{fall,autumn}}}));A.throws(()=>S.normalize({version:1,textures:{[base]:{winter},[base.toUpperCase()]:{winter}}}));
 const nativeState={tracks:[],switches:[],objects:[],waypoints:[],signals:[],terrain:[],nativeModules:{}};
 const rawFiles=Object.entries({'topology/topology.xml':'<Config/>','objects.ref':'','topology/map/route1.map':''}).map(([name,value])=>Object.assign(new Blob([value]),{name}));
 const source=await N.capture(rawFiles,f=>f.name,nativeState);
 A.equal(N.plan(source,nativeState).size,0);
 nativeState.terrainSeasons=S.normalize(doc);
 const native=N.plan(source,nativeState);A.deepEqual([...native.keys()],[S.PATH]);A.deepEqual(JSON.parse(native.get(S.PATH)),plain(S.normalize(doc)));
 const draft=Object.assign(new Blob(['bad JSON']),{name:S.PATH});const bad=await N.capture([...rawFiles,draft],f=>f.name,nativeState);
 A.equal(nativeState.terrainSeasons,null);A.equal(N.plan(bad,nativeState).size,0);A.equal(bad.raw.get(S.PATH),'bad JSON');
 const gltf=JSON.stringify({images:[{uri:'../'+base},{uri:'../'+implicit}]});
 const values={'description.xml':'<Config/>','objects.ref':'test\t/models/test.gltf\n','topology/map/route1.map':'test,0,0,0,0,0,0;','topology/topology.xml':'<Config/>',
 'models/test.gltf':gltf,[base]:'original',[fall]:'fall',[autumn]:'autumn',[winter]:'legacy winter',[implicit]:'implicit',[implicitSnow]:'implicit winter',
 'textures/unrelated.ktx2':'unrelated',[S.PATH]:JSON.stringify(doc)};
 const files=new Map(Object.entries(values).map(([p,v])=>[p,{path:p,file:new Blob([v])}]));
 const report=await E.analyze(files,{routeName:'test'});
 A.deepEqual(plain(report.missing),[]);for(const p of [base,fall,autumn,winter,implicit,implicitSnow,S.PATH]) A.ok(report.output.has(p),p);
 A.ok(!report.output.has('textures/unrelated.ktx2'));A.equal(await report.output.get('models/test.gltf').text(),gltf);
 const packed=await E.zip(report.output,'test'); A.ok(packed.size>0);
 const clean=await O.analyze(files,{includeOriginal:true}); A.ok(clean.entries.every(e=>![base,fall,autumn,winter,implicit,implicitSnow,S.PATH].includes(e.path)));
 console.log('PASS native plan only manifest, paths and autumn alias, invalid-manifest preservation, archive dependency / byte preservation, cleanup safe');
})().catch(e=>{console.error(e);process.exit(1);});
