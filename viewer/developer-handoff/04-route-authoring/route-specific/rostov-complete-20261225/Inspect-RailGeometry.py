import json,pathlib,collections,xml.etree.ElementTree as ET,math,re,functools,sys,struct
import numpy as np
from PIL import Image,ImageDraw,ImageFont
r=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2]);target=sys.argv[3]
ref={l.split()[0]:l.split()[1].lstrip('/') for l in (r/'objects.ref').read_text(encoding='utf-8-sig').splitlines() if len(l.split())>=2}
@functools.lru_cache(None)
def pts(n):return np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])
def path(e,s,b):
 n=e.findtext(s+b+'Traj');rev=e.findtext(s+b+'TrajReversed');n=n or rev
 if not n:return None
 p=pts(n)
 if (s=='bwd')!=bool(rev):p=p[::-1]
 return n,p
def mat(angles):
 a,b,c=np.radians(-np.array(angles));Rx=np.array([[1,0,0],[0,np.cos(a),-np.sin(a)],[0,np.sin(a),np.cos(a)]]);Ry=np.array([[np.cos(b),0,np.sin(b)],[0,1,0],[-np.sin(b),0,np.cos(b)]]);Rz=np.array([[np.cos(c),-np.sin(c),0],[np.sin(c),np.cos(c),0],[0,0,1]])
 return Rz@Ry@Rx
def unit(a):return a/np.linalg.norm(a)
def geo(p):
 d=json.loads(p.read_text());a=d['accessors'];v=d['bufferViews'];prim=d['meshes'][0]['primitives'][0];bu=[(p.parent/b['uri'].replace(chr(92),'/')).read_bytes() for b in d['buffers']]
 def read(i):
  x=a[i];y=v[x['bufferView']];b=bu[y['buffer']];dt={5126:'<f4',5125:'<u4',5123:'<u2',5121:'u1'}[x['componentType']];n={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[x['type']];sz=np.dtype(dt).itemsize;return np.ndarray((x['count'],n),dtype=dt,buffer=b,offset=y.get('byteOffset',0)+x.get('byteOffset',0),strides=(y.get('byteStride',n*sz),sz)).copy()
 pos=read(prim['attributes']['POSITION']);inds=read(prim['indices']).reshape(-1,3)
 return pos,inds
@functools.lru_cache(None)
def bounds(p):
 try:
  d=json.loads(p.read_text());a=d['accessors'][d['meshes'][0]['primitives'][0]['attributes']['POSITION']];return np.array(a['min']),np.array(a['max'])
 except:return None
e=next(x for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch') if x.findtext('Name')==target)
s=next(s for s in ['fwd','bwd'] if path(e,s,'Plus') is not None and path(e,s,'Minus') is not None);a,b=path(e,s,'Plus'),path(e,s,'Minus');origin=a[1][0];axis=unit(a[1][1]-origin);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up])
print(target,s,origin,'axis',axis,'lat',lat,'plus/minus',a[0],b[0])
W,H=1300,520;im=Image.new('RGB',(W,H),(25,29,33));dr=ImageDraw.Draw(im);font=ImageFont.truetype(r'C:\Windows\Fonts\segoeui.ttf',16)
# 24m longitudinal and 8m lateral
xmin,xmax=-3,21;ymin,ymax=-4,4
def xy(v):return (int(55+(v[1]-xmin)/(xmax-xmin)*(W-90)),int(30+(ymax-v[0])/(ymax-ymin)*(H-70)))
for t in range(-3,22):dr.line([xy((ymin,t,0)),xy((ymax,t,0))],fill=(46,51,55));dr.text(xy((ymin,t,0)),str(t),font=font,fill='white')
for t in range(-4,5):dr.line([xy((t,xmin,0)),xy((t,xmax,0))],fill=(46,51,55));dr.text(xy((t,xmin,0)),str(t),font=font,fill='white')
colors=[(230,162,72),(111,199,230),(222,100,180),(132,201,125),(217,217,217),(167,140,245)]
cands=[]
for line in (r/'topology/map/route1.map').read_text(encoding='utf-8-sig').splitlines():
 q=line.strip(';').split(',');label=q[0];refp=ref.get(label,'')
 if len(q)!=7 or '/tracks/' not in refp or 'nasip' in refp.lower() or 'motor' in refp.lower():continue
 try:pos=np.array(list(map(float,q[1:4])));angles=list(map(float,q[4:]))
 except:continue
 if np.linalg.norm(pos-origin)>500:continue
 p=r/refp;bb=bounds(p)
 if bb is None:continue
 m=mat(angles);loc=(origin-pos)@m;loc=loc[[0,2,1]]*[1,1,-1]
 if np.any(loc<bb[0]-22) or np.any(loc>bb[1]+22):continue
 try:verts,inds=geo(p)
 except:continue
 world=verts[:,[0,2,1]]*[1,-1,1]@m.T+pos
 rel=(world-origin)@basis.T;tri=rel[inds]
 # Top surface triangles near rail level. Actual trajectory is railhead; y tolerance 0.1m. 
 mask=(tri[:,:,1].max(axis=1)>xmin)&(tri[:,:,1].min(axis=1)<xmax)&(tri[:,:,0].max(axis=1)>ymin)&(tri[:,:,0].min(axis=1)<ymax)&(tri[:,:,2].min(axis=1)>-.13)&(tri[:,:,2].max(axis=1)<.18)
 tri=tri[mask]
 if not len(tri):continue
 color=colors[len(cands)%len(colors)];cands.append((label,color,len(tri),pos.tolist(),angles,loc.tolist()));print(label,len(tri),pos.tolist(),angles,loc.tolist())
 for t in tri:dr.polygon([xy(v) for v in t],fill=color)
for pp,col in [(a[1],(0,255,90)),(b[1],(255,60,60))]:
 rd=(pp-origin)@basis.T;rd=rd[(rd[:,1]>-3)&(rd[:,1]<23)]
 if len(rd)>1:dr.line([xy(v) for v in rd],fill=col,width=3)
dr.text((25,3),target+' '+s+'   green=plus  red=minus  longitudinal metres',fill='white',font=font)
for i,(label,col,n,*_) in enumerate(cands):dr.text((60+i%3*400,H-40+(i//3)*18),label+' ('+str(n)+')',fill=col,font=font)
im.save(out/(target.replace('/','_')+'-rails.png'));(out/(target.replace('/','_')+'-placements.json')).write_text(json.dumps(cands,indent=2))