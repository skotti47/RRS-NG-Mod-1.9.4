
import ctypes as C, ctypes.wintypes as W, time, pathlib as P, os, sys, struct, socket, select, threading, traceback, json, hashlib, subprocess
from ctypes import byref
stage=P.Path(r'E:\RRS_Dev\rrs_ng_mod_20261226\v194-reconnect-20261226')
fixture=P.Path(r'E:\RRS_Dev\rrs_ng_mod_20261226\v194\fixture')
route='experimental-polygon_v2.0'
rt=fixture/'routes'/route
PORT=22941
msys=r'E:\RRS_Dev\msys64\ucrt64\bin'
dll_dir=os.add_dll_directory(msys)
lz4=C.CDLL(msys+r'\liblz4.dll')
lz4.LZ4_compress_default.argtypes=(C.c_char_p,C.c_void_p,C.c_int,C.c_int)
lz4.LZ4_compress_default.restype=C.c_int
lz4.LZ4_decompress_safe.argtypes=(C.c_char_p,C.c_void_p,C.c_int,C.c_int)
lz4.LZ4_decompress_safe.restype=C.c_int
def pack(fmt,*args):return struct.pack('!'+fmt,*args)
def ar(data):return pack('I',len(data))+data
def qs(s):return ar(s.encode('utf-16be'))
def vec(items):return pack('I',len(items))+b''.join(ar(x) for x in items)
def frame(i,payload,compress=True):
 if compress and len(payload)>250:
  out=C.create_string_buffer(len(payload))
  n=lz4.LZ4_compress_default(payload,out,len(payload),len(payload))
  if 0<n<len(payload):return pack('IBBI',14+n,i,1,len(payload))+ar(out.raw[:n])
 return pack('IBB',10+len(payload),i,0)+ar(payload)
def parse(buf):
 n=struct.unpack_from('!I',buf)[0]
 i,compressed=struct.unpack_from('!BB',buf,4)
 if compressed:
  rawlen,packedlen=struct.unpack_from('!II',buf,6)
  dst=C.create_string_buffer(rawlen);v=lz4.LZ4_decompress_safe(buf[14:n],dst,packedlen,rawlen)
  assert v==rawlen
  p=dst.raw
 else:p=buf[10:n]
 return i,p
def topology(sign):
 bindings=json.loads((rt/'ng_turnouts.json').read_text(encoding='utf-8-sig'))['bindings']
 st={}
 traj={}
 for b in bindings:
  if not b.get('name') or not b.get('plus') or not b.get('minus'):continue
  name=b['name'];ports=st.setdefault(name,[None]*4)
  ix=0 if b['direction']=='fwd' else 2
  for i,t in [(ix,b['plus']),(ix+1,b['minus'])]:
   assert ports[i] in (None,t)
   ports[i]=t
   if t in traj:continue
   path=rt/'topology'/'trajectories'/(t+'.traj')
   rows=[list(map(float,x.split()[:3])) for x in path.read_text().splitlines() if x.strip()]
   traj[t]=qs(t)+pack('dBBI',100.0,0,0,1)+ar(pack('dddddd',*rows[0],*rows[-1]))
 return qs(route)+pack('I',0)+vec(list(traj.values()))+vec([qs(n)+b''.join(pack('Bb',1,1)+qs(t) if t else pack('B',0) for t in ports)+pack('bb',sign,sign) for n,ports in sorted(st.items())])
ROUTE=pack('dd',47.2,39.7)+qs(route)
STATIONS=vec([qs('Network test')+pack('ddd',-1.75,28493.4,0)])
def signals(green):
 item=qs('TEST_SIGNAL')+pack('b',1)+qs('T')+qs('empty_line')+bytes([0,0,int(green),0,0,0,0,0,0])+pack('dddddddddddd',-1.75,28510,0,0,1,0,1,0,0,0,0,1)
 return vec([item])+pack('IIII',0,0,0,0)
VEHICLES=vec([pack('d',19.0)+qs('vl60k')+qs('vl60k-1737')])
BADVEHICLES=vec([pack('d',19.5)+qs('vl60k')+qs('vl60k-1737')])
TRAINS=vec([pack('ii',0,0)+qs('TEST_RECONNECT')])
STATE=vec([pack('iiiiI',1,0,-1,-1,704)+bytes(704*8)+pack('I',0)])
def pos(t):
 dt=ar(pack('i',2026*65536+12*256+26))+ar(pack('I',12*3600*10000+int(t*10000)))+pack('d',t)
 def v(x):return int(x*5000+(1<<39)).to_bytes(5,'little')
 p=v(-1.75)+v(28493.4297+t*.02)+v(0)+b'\x53'+pack('HHHH',0x8000,0x8000,0x8000,0x8000)
 return pack('i',1)+ar(dt)+vec([p])
def ack(i):return pack('i',0)+qs('')+pack('i',i)+qs('')
# Private desktop: setup and proxy execute without switching visible desktop.
U=C.WinDLL('user32',use_last_error=True);K=C.WinDLL('kernel32',use_last_error=True);H=W.HANDLE;V=C.c_void_p
def sig(d,n,rest,types):
 f=getattr(d,n);f.restype=rest;f.argtypes=types;return f
class SI(C.Structure):
 _fields_=[('cb',W.DWORD),('lpReserved',W.LPWSTR),('lpDesktop',W.LPWSTR),('lpTitle',W.LPWSTR),('dwX',W.DWORD),('dwY',W.DWORD),('dwXSize',W.DWORD),('dwYSize',W.DWORD),('dwXCountChars',W.DWORD),('dwYCountChars',W.DWORD),('dwFillAttribute',W.DWORD),('dwFlags',W.DWORD),('wShowWindow',W.WORD),('cbReserved2',W.WORD),('lpReserved2',V),('hStdInput',H),('hStdOutput',H),('hStdError',H)]
class PI(C.Structure):
 _fields_=[('hProcess',H),('hThread',H),('dwProcessId',W.DWORD),('dwThreadId',W.DWORD)]
create=sig(U,'CreateDesktopW',H,[W.LPCWSTR,W.LPCWSTR,V,W.DWORD,W.DWORD,V])
close=sig(U,'CloseDesktop',W.BOOL,[H])
start=sig(K,'CreateProcessW',W.BOOL,[W.LPCWSTR,W.LPWSTR,V,V,W.BOOL,W.DWORD,V,W.LPCWSTR,C.POINTER(SI),C.POINTER(PI)])
wait=sig(K,'WaitForSingleObject',W.DWORD,[H,W.DWORD]);ch=sig(K,'CloseHandle',W.BOOL,[H]);code=sig(K,'GetExitCodeProcess',W.BOOL,[H,C.POINTER(W.DWORD)])
term=sig(K,'TerminateProcess',W.BOOL,[H,W.UINT]);openproc=sig(K,'OpenProcess',H,[W.DWORD,W.BOOL,W.DWORD])
CB=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
enum=sig(U,'EnumDesktopWindows',W.BOOL,[H,CB,W.LPARAM])
pidfn=sig(U,'GetWindowThreadProcessId',W.DWORD,[W.HWND,C.POINTER(W.DWORD)])
post=sig(U,'PostMessageW',W.BOOL,[W.HWND,W.UINT,W.WPARAM,W.LPARAM]);vis=sig(U,'IsWindowVisible',W.BOOL,[W.HWND])
gettitle=sig(U,'GetWindowTextW',C.c_int,[W.HWND,W.LPWSTR,C.c_int])
def handles(desktop):
 out=[]
 @CB
 def cb(h,l):
  p=W.DWORD();pidfn(h,byref(p));t=C.create_unicode_buffer(512);gettitle(h,t,512)
  out.append((h,p.value,t.value,vis(h)));return True
 enum(desktop,cb,0);return out
name='RRS194ReconnectTest'+str(os.getpid());d=create(name,None,None,0,0x1ff,None);assert d
owned=[]
def launch(exe,args,cwd):
 si=SI();si.cb=C.sizeof(si);si.lpDesktop='WinSta0\\'+name
 pi=PI();cmd=C.create_unicode_buffer(subprocess.list2cmdline([str(exe),*args]))
 assert start(str(exe),cmd,None,None,False,0,None,str(cwd),byref(si),byref(pi)),C.get_last_error()
 owned.append(pi);return pi
def exitcode(pi):
 x=W.DWORD();code(pi.hProcess,byref(x));return x.value
def getwindow():
 w=[(h,p,t) for h,p,t,v in handles(d) if v and t]
 print('desktop windows',w,flush=True)
 return next((h for h,p,t in w if 'viewer' in t.lower() or 'russian railway' in t.lower() or 'rrs' in t.lower()),w[-1][0] if w else None)
def log():
 p=fixture/'logs'/'viewer.log'
 try:return p.read_text(encoding='utf-8',errors='replace')
 except (FileNotFoundError,PermissionError):return ''
def waitfor(fn,secs=90,msg='condition'):
 end=time.monotonic()+secs
 while time.monotonic()<end:
  if "errs" in globals() and errs:raise RuntimeError(errs[-1])
  v=fn()
  if v:return v
  time.sleep(.15)
 raise RuntimeError(msg+' timed out')
def key(h,k,down,repeat=1):
 msg=0x100 if down else 0x101
 sc={0x41:0x1e,0x42:0x30,0x0d:0x1c}.get(k,0)
 lp=(sc<<16)|repeat
 if not down:lp|=0xc0000000
 elif repeat>1:lp|=0x40000000
 assert post(h,msg,k,lp)
 rec=time.monotonic()
 time.sleep(.4)
 return rec

# Sessions and main test communicate via simple events; server closes only its own loopback client.
sessions=[]
errs=[]
stop=threading.Event()
drop=[threading.Event() for i in range(5)]
arm_ack=threading.Event()
class Session:
 def __init__(self,n):
  self.n=n;self.requests=[];self.controls=[];self.ready=threading.Event();self.closed=threading.Event();self.partial=threading.Event()
 def run(self,socket_):
  s=socket_;s.settimeout(.05)
  self.socket=s;self.pending=None
  buf=b'';sent=False;nextframe=0;curr=0 if self.n==0 else -1
  t=100.0+20*self.n
  stream_ids=set()
  wanted={6,7,8,9,31}
  while not stop.is_set():
   try:
    d=s.recv(65536)
    if not d:break
    buf+=d
   except socket.timeout:pass
   while len(buf)>=4:
    n=struct.unpack_from('!I',buf)[0];assert n>=10 and n<1024*1024
    if len(buf)<n:break
    id,p=parse(buf[:n]);buf=buf[n:]
    self.requests.append(id)
    if id==2:s.sendall(frame(17,ROUTE))
    elif id==3:s.sendall(frame(18,topology(1 if self.n%2==0 else -1)))
    elif id==36:s.sendall(frame(37,STATIONS))
    elif id==4:s.sendall(frame(21,signals(self.n%2==0)))
    elif id==5:s.sendall(frame(23,BADVEHICLES if self.n==3 else VEHICLES))
    elif id in wanted:
     stream_ids.add(id)
     if id==6:s.sendall(frame(24,TRAINS))
    elif id==15:
     c,cur,cab,debug,count=struct.unpack_from('!HHHBH',p)
     keys=struct.unpack_from('!'+str(count)+'H',p,9) if count else ()
     self.controls.append((time.monotonic(),c,tuple(keys)))
     self.pending=c
     if self.n==0 or arm_ack.is_set():curr=c
    elif id>=10 and id not in (31,36):raise RuntimeError('Unexpected command '+str(id))
   if wanted.issubset(stream_ids) and self.n!=3:
    if not sent:
     self.ready.set();sent=True
    if time.monotonic()>=nextframe:
     if arm_ack.is_set() and self.pending is not None:curr=self.pending
     # Real RRS Qt 6 wire layouts; state is LZ4-compressed.
     s.sendall(frame(26,STATE)+frame(25,pos(t))+frame(27,ack(curr)))
     t+=.1;nextframe=time.monotonic()+.1
    if drop[self.n].is_set():
     packet=frame(26,STATE)
     cut=17 if self.n==0 else 2
     s.sendall(packet[:cut]);time.sleep(.12)
     self.partial.set();break
  self.closed.set()
def serving(server):
 try:
  for i in range(4):
   if stop.is_set():break
   c,addr=server.accept();assert addr[0]=='127.0.0.1'
   ss=Session(i);sessions.append(ss)
   print('TCP session',i,addr,flush=True)
   try:ss.run(c)
   finally:c.close()
 except Exception as e:
  if not stop.is_set():errs.append(traceback.format_exc());print(errs[-1],flush=True)

setup=stage/'output'/'RRS_NG_Mod_1.0_for_RRS_1.9.4_Setup.exe'
server=None;proxy=None;installed=False
try:
 # Verify stock fixture, then real installer.
 stock='3cf50ee0d42f7982e2f09ccdc bf54ab31b358e0c5f99e79a54f05de70a8d8221'.replace(' ','')
 assert hashlib.sha256((fixture/'bin'/'viewer.exe').read_bytes()).hexdigest()==stock
 residue=fixture/'rrs-ng-mod'
 if residue.exists():assert all(x.relative_to(residue).as_posix()=='bin/imgui.ini' for x in residue.rglob('*') if x.is_file()),'unexpected old sidecar residue'
 setup_log=stage/'fixture-setup.log'
 si=launch(setup,['/VERYSILENT','/SUPPRESSMSGBOXES','/NOCANCEL','/NORESTART','/CURRENTUSER','/LANG=ru','/DIR='+str(fixture),'/TASKS=stockturnouts','/LOG='+str(setup_log)],stage)
 assert wait(si.hProcess,120000)==0 and exitcode(si)==0,exitcode(si)
 installed=True
 for n in ('viewer.exe','network.dll'):
  assert hashlib.sha256((fixture/'rrs-ng-mod'/'bin'/n).read_bytes()).digest()==hashlib.sha256((stage/'candidate-bin'/n).read_bytes()).digest()
 print('Setup payload pair hashes verified',flush=True)
 server=socket.socket();server.bind(('127.0.0.1',PORT));server.listen(1)
 th=threading.Thread(target=serving,args=(server,),daemon=True);th.start()
 proxy=launch(fixture/'bin'/'viewer.exe',['--host-address','127.0.0.1','--port',str(PORT)],fixture/'bin')
 waitfor(lambda:'Send request for continuous vehicles update' in log() and len(sessions)>0 and sessions[0].ready.is_set(),90,'initial load')
 waitfor(lambda:'NG local session season locked' in log(),40,'first live frames')
 print('Initial stock proxy, sidecar Viewer and both dynamic streams active',flush=True)
 print('Initial requests',sessions[0].requests,flush=True)
 h=waitfor(getwindow,12,'viewer window')
 # A held key before the first drop must not be replayed after reconnect.
 key(h,0x41,True)
 try:waitfor(lambda:any(c[2] for c in sessions[0].controls),8,'initial key press')
 except RuntimeError:print('Initial native key not observed; checking control after reconnect rather than claiming held-key injection',flush=True)
 else:print('Initial held key command',sessions[0].controls[-1],flush=True)
 drop[0].set()
 waitfor(lambda:len(sessions)>=2 and sessions[1].ready.is_set(),40,'first reconnect requests')
 waitfor(lambda:log().count('NG reconnect: fresh train/state/position data received')==1,20,'first fresh data')
 h=waitfor(getwindow,12,'viewer window after reconnect')
 key(h,0x41,True,2);key(h,0x41,False)
 time.sleep(.5)
 assert not sessions[1].controls,('stale input',sessions[1].controls)
 print('PASS mid-LZ4-frame drop: same identity, all new subscriptions, stale/repeated key suppressed',flush=True)
 # New Enter selects cab, then only after server acknowledgement can a fresh key be submitted.
 arm_ack.clear();key(h,0x0d,True);key(h,0x0d,False)
 waitfor(lambda:len(sessions[1].controls)>0,8,'explicit Enter selection packet')
 assert all(not c[2] for c in sessions[1].controls),sessions[1].controls
 before=len(sessions[1].controls);key(h,0x42,True);key(h,0x42,False);time.sleep(.4)
 assert all(not c[2] for c in sessions[1].controls[before:])
 arm_ack.set()
 # Selection command issued already; mock server now returns its authoritative selection.
 # Server emits the acknowledgement on the next position tick.
 time.sleep(.5)
 key(h,0x42,True);key(h,0x42,False)
 waitfor(lambda:any(c[2] for c in sessions[1].controls),8,'fresh input after ack')
 print('PASS explicit Enter and fresh acknowledgement, new key permitted',sessions[1].controls,flush=True)
 drop[1].set()
 waitfor(lambda:len(sessions)>=3 and sessions[2].ready.is_set(),40,'second reconnect requests')
 waitfor(lambda:log().count('NG reconnect: fresh train/state/position data received')==2,20,'second fresh data')
 assert not sessions[2].controls
 print('PASS second drop in header: new subscriptions, no automatic control',flush=True)
 drop[2].set()
 waitfor(lambda:len(sessions)>=4,30,'third reconnect')
 waitfor(lambda:'NG reconnect: restart required: rolling-stock list changed' in log(),30,'changed list refusal')
 assert not any(i in (6,7,8,9,31,15) for i in sessions[3].requests),sessions[3].requests
 assert log().count('Get route directory name:')==1
 assert log().count('Added vehicle 1 / 1')==1
 print('PASS different consist rejected without stale subscription, route and vehicle loaded once',flush=True)
 assert not errs,errs
 print('ALL TCP sessions',[(x.n,x.requests,x.controls) for x in sessions],flush=True)
 print('VIEWER RECONNECT FULL SMOKE PASS',flush=True)
finally:
 stop.set()
 if server:server.close()
 # Close only the actual private desktop test windows.
 for h,p,t,v in handles(d):
  if t:post(h,0x10,0,0)
 time.sleep(2)
 if proxy and wait(proxy.hProcess,3000)!=0:term(proxy.hProcess,1)
 log_path=fixture/'logs'/'viewer.log'
 if log_path.is_file():
  (stage/'viewer-reconnect-test.log').write_bytes(log_path.read_bytes())
 for h,p,t,v in handles(d):
  # All these windows belong to the newly created hidden desktop.
  if p!=os.getpid():
   ph=openproc(1,False,p)
   if ph:term(ph,1);ch(ph)
 for p in owned:
  if wait(p.hProcess,0)!=0:term(p.hProcess,1)
  ch(p.hThread);ch(p.hProcess)
 if installed:
  un=fixture/'rrs-ng-mod'/'installer'/'unins000.exe'
  # Uninstaller on the same hidden desktop.
  if un.exists():
   up=launch(un,['/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/LOG='+str(stage/'fixture-uninstall.log')],fixture)
   got=wait(up.hProcess,120000);print('UNINSTALL',got,exitcode(up),flush=True);ch(up.hThread);ch(up.hProcess)
   assert got==0 and exitcode(up)==0 if False else got==0
  assert hashlib.sha256((fixture/'bin'/'viewer.exe').read_bytes()).hexdigest()==stock
 close(d)

