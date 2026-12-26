const fs=require('node:fs/promises'),p=require('node:path'),vm=require('node:vm'),crypto=require('node:crypto');
const root=process.argv[2],out=process.argv[3],script=process.argv[4];
const ctx={console,Blob,File,TextDecoder,TextEncoder,Uint8Array,Int32Array,Float32Array,Uint32Array,DataView,structuredClone,setTimeout,clearTimeout,Response,CompressionStream};ctx.window=ctx;vm.createContext(ctx);
(async()=>{
vm.runInContext(await fs.readFile(script,'utf8'),ctx);
for(const name of ['experimental-polygon_v2.0','experimental-polygon_v2.0_ktx','experimental-polygon-gltf']){
const dir=p.join(root,name),target=p.join(out,name),files={};
const read=async q=>{const f=p.resolve(dir,q); if(!f.startsWith(p.resolve(dir)+p.sep))throw Error('outside route');try{let b=await fs.readFile(f);files[q.replaceAll('\\','/')]=crypto.createHash('sha256').update(b).digest('hex');return new Uint8Array(b)}catch(e){if(e.code==='ENOENT')return null;throw e;}};
const result=await ctx.RRSNgTurnouts.generate(read);
console.log(JSON.stringify({name,bindings:result.manifest.bindings.length,generated:result.generated,warnings:result.warnings,output:result.output.size}));
if(result.manifest.bindings.length>0){
for(const [q,b] of result.output){const f=p.resolve(target,q);if(!f.startsWith(p.resolve(target)+p.sep))throw Error('outside output');await fs.mkdir(p.dirname(f),{recursive:true});await fs.writeFile(f,typeof b==='string'?b:Buffer.from(b));}
await fs.writeFile(p.join(target,'ng_turnouts.json'),JSON.stringify(result.manifest,null,2));
await fs.writeFile(p.join(target,'source-hashes.json'),JSON.stringify(files,null,2));
console.log('wrote',target,'source hashes',Object.keys(files).length);
}
}
})().catch(e=>{console.error(e);process.exit(1)});
