
import ctypes as C, ctypes.wintypes as W, time, pathlib, sys
from ctypes import byref
U=C.WinDLL('user32',use_last_error=True); K=C.WinDLL('kernel32',use_last_error=True)
H=W.HANDLE; P=C.c_void_p
def sig(d,n,rest,types):
 f=getattr(d,n); f.restype=rest; f.argtypes=types; return f
class SI(C.Structure):
 _fields_=[('cb',W.DWORD),('lpReserved',W.LPWSTR),('lpDesktop',W.LPWSTR),('lpTitle',W.LPWSTR),('dwX',W.DWORD),('dwY',W.DWORD),('dwXSize',W.DWORD),('dwYSize',W.DWORD),('dwXCountChars',W.DWORD),('dwYCountChars',W.DWORD),('dwFillAttribute',W.DWORD),('dwFlags',W.DWORD),('wShowWindow',W.WORD),('cbReserved2',W.WORD),('lpReserved2',P),('hStdInput',H),('hStdOutput',H),('hStdError',H)]
class PI(C.Structure):
 _fields_=[('hProcess',H),('hThread',H),('dwProcessId',W.DWORD),('dwThreadId',W.DWORD)]
create=sig(U,'CreateDesktopW',H,[W.LPCWSTR,W.LPCWSTR,P,W.DWORD,W.DWORD,P])
close=sig(U,'CloseDesktop',W.BOOL,[H])
start=sig(K,'CreateProcessW',W.BOOL,[W.LPCWSTR,W.LPWSTR,P,P,W.BOOL,W.DWORD,P,W.LPCWSTR,C.POINTER(SI),C.POINTER(PI)])
cb=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
enum=sig(U,'EnumDesktopWindows',W.BOOL,[H,cb,W.LPARAM]); child=sig(U,'EnumChildWindows',W.BOOL,[W.HWND,cb,W.LPARAM])
cls=sig(U,'GetClassNameW',C.c_int,[W.HWND,W.LPWSTR,C.c_int])
vis=sig(U,'IsWindowVisible',W.BOOL,[W.HWND]); enabled=sig(U,'IsWindowEnabled',W.BOOL,[W.HWND])
sm=sig(U,'SendMessageTimeoutW',W.LPARAM,[W.HWND,W.UINT,W.WPARAM,W.LPARAM,W.UINT,W.UINT,C.POINTER(C.c_size_t)])
post=sig(U,'PostMessageW',W.BOOL,[W.HWND,W.UINT,W.WPARAM,W.LPARAM])
proc=sig(U,'GetWindowThreadProcessId',W.DWORD,[W.HWND,C.POINTER(W.DWORD)])
openproc=sig(K,'OpenProcess',H,[W.DWORD,W.BOOL,W.DWORD])
term=sig(K,'TerminateProcess',W.BOOL,[H,W.UINT])
ch=sig(K,'CloseHandle',W.BOOL,[H])
def windows(f,root):
 a=[]
 @cb
 def fn(h,_): a.append(h);return 1
 f(root,fn,0);return a
def msg(h,m,w=0,l=0):
 v=C.c_size_t(); ok=sm(h,m,w,l,2,500,byref(v));return v.value if ok else None
def txt(h):
 b=C.create_unicode_buffer(4096);msg(h,13,len(b),C.addressof(b));return b.value
def typ(h):
 b=C.create_unicode_buffer(256);cls(h,b,len(b));return b.value
def children(h):return [x for x in windows(child,h) if vis(x)]
def info(h):return [(hex(x),typ(x),txt(x)) for x in children(h)]
def button(h,parts):
 for x in children(h):
  s=txt(x).replace('&','').lower()
  if enabled(x) and any(p in s for p in parts) and 'button' in typ(x).lower():return x
 return None
def click(h): 
 if not post(h,0xF5,0,0): raise OSError(C.get_last_error())
def waitfor(fn,secs=15):
 until=time.monotonic()+secs
 while time.monotonic()<until:
  r=fn()
  if r:return r
  time.sleep(.2)
 raise RuntimeError('timeout')
exe=pathlib.Path(sys.argv[1]); target=pathlib.Path(sys.argv[2]); initial=target.parent
name='RRSModDirectoryTest'+str(K.GetCurrentProcessId())
d=create(name,None,None,0,0x1ff,None)
assert d, C.get_last_error()
i=SI();i.cb=C.sizeof(i);i.lpDesktop='WinSta0\\'+name
pi=PI(); command=C.create_unicode_buffer(f'"{exe}" /CURRENTUSER /LANG=ru /DIR="{initial}" /NORESTART')
assert start(str(exe),command,None,None,False,0,None,str(exe.parent),byref(i),byref(pi)),C.get_last_error()
try:
 def top(): return [h for h in windows(enum,d) if vis(h)]
 def wiz():return next((h for h in top() if 'wizard' in typ(h).lower()),None)
 w=waitfor(wiz,25)
 print('wizard',typ(w),txt(w),flush=True)
 for _ in range(5):
  b=button(w,['обзор','browse'])
  if b:break
  print(info(w),flush=True)
  n=button(w,['далее','next'])
  assert n,'next missing'
  click(n);time.sleep(.4)
 assert b,'browse missing'
 click(b)
 dlg=waitfor(lambda:next((h for h in top() if h!=w and ('folder' in typ(h).lower() or 'browse' in typ(h).lower())),None),10)
 print('dialog',typ(dlg),txt(dlg),info(dlg),flush=True)
 edits=[h for h in children(dlg) if 'edit' in typ(h).lower()]
 assert len(edits)==1, edits
 edit=edits[0]
 tree=next(x for x in children(dlg) if 'treeview' in typ(x).lower())
 current=msg(tree,0x110A,9,0)
 assert current,'no selected tree item'
 msg(tree,0x1102,2,current)
 time.sleep(.4)
 chosen=msg(tree,0x110A,4,current)
 assert chosen,'no child tree item'
 msg(tree,0x110B,9,chosen)
 time.sleep(.4)
 print('select',txt(edit),flush=True)
 ok=button(dlg,['ok','ок'])
 assert ok,'ok missing'
 click(ok);time.sleep(.4)
 values=[txt(h) for h in children(w) if 'edit' in typ(h).lower()]
 print('RESULT',values,flush=True)
 assert str(target) in values, f'path mismatch: {values}'
 print('PASS exact browse directory',str(target),flush=True)
finally:
 # All windows are on the newly created private desktop; stop only these owned setup processes.
 pids=set()
 for h in windows(enum,d):
  pid=W.DWORD();proc(h,byref(pid));pids.add(pid.value)
 pids.add(pi.dwProcessId)
 for pid in pids:
  if pid and pid!=K.GetCurrentProcessId():
   handle=openproc(1,False,pid)
   if handle:term(handle,0);ch(handle)
 ch(pi.hThread);ch(pi.hProcess);close(d)
