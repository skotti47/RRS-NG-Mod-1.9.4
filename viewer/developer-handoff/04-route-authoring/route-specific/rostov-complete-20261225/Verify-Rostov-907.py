import pathlib,sys,json,collections,xml.etree.ElementTree as ET,math
r=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2]);j=json.loads((r/'ng_turnouts.json').read_text(encoding='utf-8-sig'));old=json.loads((out/'before-install/ng_turnouts.json').read_text(encoding='utf-8-sig'))
def slot(b):return b['name'],b['direction']
def placement(b):return b['label'],tuple(b['position']),tuple(b['rotation'])
def identity(b):return b['name'],b['direction'],b['plus'],b['minus'],tuple(b['position']),tuple(b['rotation']),b.get('part',0)
assert len(j['bindings'])==932 and len(set(map(slot,j['bindings'])))==907
assert not (collections.Counter(map(identity,old['bindings']))-collections.Counter(map(identity,j['bindings'])))
assert len({(*placement(b),b.get('part',0)) for b in j['bindings']})==len(j['bindings'])
refs={}
for l in (r/'objects.ref').read_text(encoding='utf-8-sig').splitlines():
 q=l.split()
 if len(q)>1:refs[q[0]]=q[1].lstrip('/')
maprows=collections.Counter()
for l in (r/'topology/map/route1.map').read_text(encoding='utf-8-sig').splitlines():
 q=l.strip(';').split(',')
 try:
  if len(q)==7:maprows[(q[0],tuple(map(float,q[1:4])),tuple(map(float,q[4:])))] += 1
 except:pass
top={}
for e in ET.parse(r/'topology/topology.xml').getroot().findall('Switch'):
 for s in ('fwd','bwd'):
  a=e.findtext(s+'PlusTraj') or e.findtext(s+'PlusTrajReversed');b=e.findtext(s+'MinusTraj') or e.findtext(s+'MinusTrajReversed')
  if a and b:top[e.findtext('Name'),s]=(a,b)
assert len(top)==923
for b in j['bindings']:
 assert top[slot(b)]==(b['plus'],b['minus'])
 assert maprows[placement(b)]==1,placement(b)
 assert b['label'] in refs and (r/refs[b['label']]).exists()
 f=j['families'][b['label']];assert 'blades' in f or b.get('part',0) in {x['id'] for x in f['parts']}
for label,f in j['families'].items():
 paths=[f['base']]+(f.get('blades') or [p for pp in f['parts'] for p in pp['blades']])
 for path in paths:
  p=r/path;assert p.is_file();data=json.loads(p.read_text())
  for b in data['buffers']:
   file=(p.parent/b['uri'].replace(chr(92),'/')).resolve();assert file.exists() and file.stat().st_size==b['byteLength'],(path,file)
  for im in data.get('images',[]):
   uri=im.get('uri','')
   if uri and not uri.startswith('data:'):assert (p.parent/uri).resolve().exists(),(path,uri)
remaining=sorted(set(top)-{slot(b) for b in j['bindings']})
assert len(remaining)==16
audit=json.loads((out/'legacy-rail-audit.json').read_text());by={(x['name'],x['direction']):x for x in audit}
rows=[]
for k in remaining:
 x=by.get(k,{})
 p=x.get('plusModels',[]);m=x.get('minusModels',[])
 rows.append(dict(name=k[0],direction=k[1],plus=top[k][0],minus=top[k][1],plusModel=p[0]['label'] if p else None,minusModel=m[0]['label'] if m else None,plusHits=p[0]['plusHits'] if p else 0,minusHits=m[0]['minusHits'] if m else 0,origin=x.get('origin')))
(out/'remaining-16.json').write_text(json.dumps(rows,ensure_ascii=False,indent=2),encoding='utf8')
print('VERIFIED',len(old['bindings']),'original bindings untouched',len(j['bindings']),'physical',len(set(map(slot,j['bindings']))),'logical',len(j['families']),'families',len(remaining),'remaining')
for x in rows:print(x['name'],x['direction'],x['plusModel'],x['minusModel'],x['plusHits'],x['minusHits'])