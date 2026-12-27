import pathlib as P,json,hashlib,collections,urllib.parse,os,struct,difflib,shutil,xml.etree.ElementTree as ET
import argparse
parser=argparse.ArgumentParser(description='Build the verified Rostov route delta from isolated input copies')
parser.add_argument('--working-route',type=P.Path,required=True)
parser.add_argument('--stock-route',type=P.Path,required=True)
parser.add_argument('--second-stock-route',type=P.Path,required=True)
parser.add_argument('--output',type=P.Path,default=P.Path(__file__).parent/'payload')
args=parser.parse_args();A=args.working_route.resolve();B=args.stock_route.resolve();C=args.second_stock_route.resolve();D=args.output.resolve();D.mkdir(parents=True,exist_ok=True)
sha=lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
J=json.loads((A/'ng_turnouts.json').read_text(encoding='utf-8-sig'));assert len(J['bindings'])==932 and len({(b['name'],b['direction']) for b in J['bindings']})==907
refs={}
for l in (A/'objects.ref').read_text(encoding='utf-8-sig').splitlines():
 q=l.split()
 if len(q)>1:refs[q[0]]=q[1].lstrip('/').replace('\\','/')
files={refs[b['label']] for b in J['bindings']};files|={f"topology/trajectories/{b[x]}.traj" for b in J['bindings'] for x in ('plus','minus')};files.add('topology/topology.xml')
external=set();bufs=set();imgs=set()
for f in sorted(files):
 if not f.endswith('.gltf'):continue
 path=A/f;d=json.loads(path.read_text(encoding='utf-8-sig'))
 for b in d.get('buffers',[]):
  u=b.get('uri','');
  if u and not u.startswith('data:'):bufs.add((path.parent/urllib.parse.unquote(u).replace('\\','/')).resolve().relative_to(A).as_posix())
 for im in d.get('images',[]):
  u=im.get('uri','');
  if u and not u.startswith('data:'):imgs.add((path.parent/urllib.parse.unquote(u).replace('\\','/')).resolve().relative_to(A).as_posix())
for path in (A/'ng_turnouts').glob('*.gltf'):
 d=json.loads(path.read_text(encoding='utf-8-sig'))
 for rec in d.get('buffers',[])+d.get('images',[]):
  u=rec.get('uri','')
  if u and not u.startswith('data:'):
   dep=(path.parent/urllib.parse.unquote(u).replace('\\','/')).resolve(); rel=dep.relative_to(A).as_posix()
   assert dep.is_file(),dep
   if not rel.startswith('ng_turnouts/'):external.add(rel)
files|=bufs|imgs|external
# strict hash equality across both tested stock routes and working route
rows=[]
for f in sorted(files):
 q=sha(A/f);assert sha(B/f)==q and sha(C/f)==q,f
 rows.append(f'{q}\t{f}\n')
print('Gate source exact',len(files),'trajectories',sum(f.endswith('.traj') for f in files),flush=True)
for rel,target in [('objects.ref','objects.patch'),('topology/map/route1.map','map.patch')]:
 old=(B/rel).read_bytes();new=(A/rel).read_bytes();assert (C/rel).read_bytes()==old
 x=old.splitlines(keepends=True);y=new.splitlines(keepends=True); offsets=[0]
 for line in x: offsets.append(offsets[-1]+len(line))
 edits=[]
 for tag,i,j,k,l in difflib.SequenceMatcher(None,x,y,autojunk=True).get_opcodes():
  if tag!='equal':edits.append((offsets[i],offsets[j]-offsets[i],b''.join(y[k:l])))
 patch=b'RRSDELTA'+struct.pack('<QQ',len(old),len(new))+hashlib.sha256(old).digest()+hashlib.sha256(new).digest()+struct.pack('<I',len(edits))
 pos=0;check=b''
 for at,drop,put in edits:
  patch+=struct.pack('<QQQ',at,drop,len(put))+put
  check+=old[pos:at]+put;pos=at+drop
 check+=old[pos:];assert check==new
 (D/target).write_bytes(patch);rows.append(f'{hashlib.sha256(old).hexdigest()}\t{rel}\n')
 print(rel,'edits',len(edits),'patch bytes',len(patch),'old',hashlib.sha256(old).hexdigest(),'new',hashlib.sha256(new).hexdigest(),flush=True)
(D/'gate.tsv').write_text(''.join(sorted(rows)),encoding='utf8')
shutil.copy2(A/'ng_turnouts.json',D/'ng_turnouts.json');shutil.copytree(A/'ng_turnouts',D/'ng_turnouts',dirs_exist_ok=True)
assets=[D/'ng_turnouts.json']+sorted((D/'ng_turnouts').rglob('*'))
manifest=[]
for f in assets:
 assert not f.is_symlink()
 if f.is_file(): manifest.append(f'{sha(f)}\t{f.relative_to(D).as_posix()}\n')
(D/'assets.tsv').write_text(''.join(manifest),encoding='utf8');print('Assets',len(manifest),flush=True)
print('done',flush=True)
