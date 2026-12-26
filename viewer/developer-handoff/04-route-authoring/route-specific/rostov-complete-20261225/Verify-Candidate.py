import pathlib,sys,json,collections,xml.etree.ElementTree as ET,math,re,hashlib
r=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2]);candidate=out/'candidate-compact';src=r/'topology/map/route1.map';raw=src.read_bytes();lines=raw.splitlines(keepends=True)
dedup=json.loads((out/'duplicate-map-row.json').read_text())
for b in dedup:
 def match(line):
  try:
   q=line.decode('utf-8-sig').strip().strip(';').split(',');return len(q)==7 and q[0]==b['label'] and [float(x) for x in q[1:4]]==b['position'] and [float(x) for x in q[4:]]==b['rotation']
  except: return False
 ids=[i for i,l in enumerate(lines) if match(l)]
 assert len(ids)==2 and lines[ids[0]].strip()==lines[ids[1]].strip(),(b,ids)
 del lines[ids[1]]
 print('REMOVED EXACT DUPLICATE',b['name'],ids)
mapped=b''.join(lines);(candidate/'route1.map').write_bytes(mapped)
old=json.loads((r/'ng_turnouts.json').read_text(encoding='utf-8-sig'));new=json.loads((candidate/'ng_turnouts.json').read_text())
assert len(new['bindings'])==830 and new['bindings'][:len(old['bindings'])]==old['bindings']
assert all(new['families'][k]==v for k,v in old['families'].items())
def slot(b):return b['name'],b['direction']
def placement(b):return b['label'],tuple(b['position']),tuple(b['rotation'])
assert len({slot(b) for b in new['bindings']})==len(new['bindings'])
assert len({(*placement(b),b.get('part',0)) for b in new['bindings']})==len(new['bindings'])
top={}
for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch'):
 for s in ('fwd','bwd'):
  a=x.findtext(s+'PlusTraj') or x.findtext(s+'PlusTrajReversed');b=x.findtext(s+'MinusTraj') or x.findtext(s+'MinusTrajReversed')
  if a and b:top[(x.findtext('Name'),s)]=(a,b)
placements=collections.Counter()
for l in mapped.decode('utf-8-sig').splitlines():
 q=l.strip(';').split(',')
 try:
  if len(q)==7:placements[(q[0],tuple(map(float,q[1:4])),tuple(map(float,q[4:])))] += 1
 except ValueError:pass
for b in new['bindings']:
 assert top[slot(b)]==(b['plus'],b['minus'])
 assert placements[placement(b)]==1, (b,placements[placement(b)])
 f=new['families'][b['label']]
 assert 'blades' in f or b.get('part',0) in {x['id'] for x in f['parts']}
for n,f in new['families'].items():
 paths=[f['base']]+(f.get('blades') or [p for pp in f['parts'] for p in pp['blades']])
 for path in paths:
  p=candidate/path
  if not p.exists():p=r/path
  assert p.exists(),path
  data=json.loads(p.read_text())
  for b in data['buffers']:
   uri=b['uri'].replace(chr(92),'/')
   file=(p.parent/uri).resolve()
   if not file.exists() and p.is_relative_to(candidate):
    file=(r/'ng_turnouts'/uri).resolve()
   assert file.exists() and file.stat().st_size==b['byteLength'],(path,uri,file)
  for im in data.get('images',[]):
   uri=im.get('uri','')
   if not uri or uri.startswith('data:'):continue
   file=(p.parent/uri).resolve()
   if not file.exists() and p.is_relative_to(candidate):file=(r/'ng_turnouts'/uri).resolve()
   assert file.exists(),(path,uri)
missing=sorted(set(top)-{slot(b) for b in new['bindings']})
(out/'remaining.json').write_text(json.dumps([{'name':k[0],'direction':k[1],'plus':top[k][0],'minus':top[k][1]} for k in missing],indent=2),encoding='utf8')
print('VERIFIED',len(old['bindings']),'preserved',len(new['bindings']),'unique placements and logical sides',len(new['families']),'families',len(missing),'unverified')
print('source map',hashlib.sha256(raw).hexdigest(),'candidate',hashlib.sha256(mapped).hexdigest())