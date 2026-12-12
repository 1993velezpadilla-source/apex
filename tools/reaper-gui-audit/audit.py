"""Black-box GUI audit of the user's portable REAPER, on real Windows only.
No user projects/settings are opened; no third-party binaries are published.
"""
import ctypes as C, ctypes.wintypes as W
import hashlib, html, json, os, pathlib, re, shutil, struct, subprocess, sys, tempfile, time, zipfile
import requests
from PIL import ImageGrab
ROOT=pathlib.Path(os.environ['RUNNER_TEMP'])/'apex-reaper-gui-audit'
OUT=pathlib.Path('evidence/reaper-gui-audit');OUT.mkdir(parents=True,exist_ok=True)
ROOT.mkdir(parents=True,exist_ok=True)
def download(url,path):
    with requests.get(url,headers={'User-Agent':'Mozilla/5.0'},timeout=60,stream=True) as r:
        r.raise_for_status()
        with path.open('wb') as f:
            for b in r.iter_content(1024*1024):f.write(b)
    return hashlib.sha256(path.read_bytes()).hexdigest()
def extract(path,dest):
    with zipfile.ZipFile(path) as z:
        assert z.testzip() is None
        for n in z.namelist():
            assert '..' not in pathlib.PurePosixPath(n.replace('\\','/')).parts and not n.startswith(('/','\\')) and ':' not in n
        z.extractall(dest)
page=requests.get('https://www.mediafire.com/file/lesesf5dftbe8nc/reaperp.zip/file',headers={'User-Agent':'Mozilla/5.0'},timeout=60)
page.raise_for_status()
links=re.findall(r'<a[^>]+id=["\']downloadButton["\'][^>]+href=["\']([^"\']+)',page.text)
if not links:links=re.findall(r'<a[^>]+href=["\']([^"\']+)["\'][^>]+id=["\']downloadButton',page.text)
assert links,'MediaFire did not expose the download button'
z=ROOT/'reaper-user.zip';source_sha=download(html.unescape(links[0]),z)
extract(z,ROOT/'portable')
def is64(p):
    b=p.read_bytes();off=struct.unpack_from('<I',b,60)[0]
    return b[:2]==b'MZ' and b[off:off+4]==b'PE\0\0' and struct.unpack_from('<H',b,off+4)[0]==0x8664
exes=[p for p in (ROOT/'portable').rglob('*') if p.is_file() and p.name.lower()=='reaper.exe' and is64(p)]
assert exes,'No actual x64 reaper.exe in supplied ZIP'
exe=exes[0]
vstzip=ROOT/'WetCompressor.zip'
vsha=download('https://github.com/yonie/WetCompressor/releases/download/v1.1.1/WetCompressor-v1.1.1.zip',vstzip)
assert vsha=='72b13d1b974ad2aefda4f7d7a85c496529a2c0f5519cd81764e6bb28569acd83'
extract(vstzip,ROOT/'external')
vsts=list((ROOT/'external').rglob('WetCompressor.vst3'));assert vsts
vst=vsts[0]
config=ROOT/'isolated';config.mkdir(exist_ok=True)
ini=config/'reaper.ini'
ini.write_text('[REAPER]\nlastcwd='+str(ROOT)+'\nvstpath64='+str(vst.parent)+'\n',encoding='utf-8')
state=ROOT/'state.json';command=ROOT/'command.txt';lua=ROOT/'audit.lua'
lua.write_text(r'''
local base=os.getenv('APEX_REAPER_GUI_AUDIT')
local function write(s) local f=assert(io.open(base..'/state.json','w'));f:write(s);f:close() end
local function esc(s)return tostring(s):gsub('\\','\\\\'):gsub('"','\\"')end
local names={'ReaComp (Cockos)','ReaEQ (Cockos)','WetCompressor'}
reaper.InsertTrackAtIndex(0,true)
local track=reaper.GetTrack(0,0)
local index=1
local fx=-1
local function load()
 fx=reaper.TrackFX_AddByName(track,names[index],false,-1)
 if fx<0 then write('{"error":"FX unavailable: '..esc(names[index])..'"}');return end
 reaper.TrackFX_Show(track,fx,3)
 local function ready()
  local hwnd=reaper.TrackFX_GetFloatingWindow(track,fx)
  if hwnd then
   write('{"version":"'..esc(reaper.GetAppVersion())..'","name":"'..esc(names[index])..'","handle":"'..esc(tostring(hwnd))..'","index":'..index..'}')
  else reaper.defer(ready) end
 end
 reaper.defer(ready)
end
local function loop()
 local f=io.open(base..'/command.txt','r')
 if f then
  local cmd=f:read('*a');f:close();os.remove(base..'/command.txt')
  if cmd=='next' then
   reaper.TrackFX_Show(track,fx,2);index=index+1
   if index>#names then write('{"done":true}');return else load()end
  end
 end
 reaper.defer(loop)
end
load();reaper.defer(loop)
''',encoding='utf-8')
u=C.windll.user32
u.GetWindowRect.argtypes=[W.HWND,C.POINTER(W.RECT)];u.GetClientRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
u.IsWindowVisible.argtypes=[W.HWND];u.GetWindowTextW.argtypes=[W.HWND,W.LPWSTR,C.c_int]
u.GetWindowTextLengthW.argtypes=[W.HWND];u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
CALLBACK=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
def title(h):
    b=C.create_unicode_buffer(u.GetWindowTextLengthW(h)+1);u.GetWindowTextW(h,b,len(b));return b.value
def rect(h,client=False):
    r=W.RECT();(u.GetClientRect if client else u.GetWindowRect)(h,C.byref(r));return [r.left,r.top,r.right-r.left,r.bottom-r.top]
def children(h):
    out=[]
    @CALLBACK
    def cb(c,_):
        if u.IsWindowVisible(c):out.append({'hwnd':int(c),'rect':rect(c),'caption':title(c)[:80]})
        return True
    u.EnumChildWindows(W.HWND(h),cb,0);return out
def dismiss_known_startup():
    @CALLBACK
    def cb(h,_):
        if not u.IsWindowVisible(h):return True
        controls=children(h)
        audio_prompt=any('not yet selected an audio device' in c['caption'] for c in controls)
        for c in controls:
            if title(h)=='Error opening devices' and c['caption'].replace('&','')=='Close':
                u.SendMessageW(c['hwnd'],0x00F5,0,0)
            if audio_prompt and c['caption'].replace('&','')=='No':
                u.SendMessageW(c['hwnd'],0x00F5,0,0)
            if c['caption'].replace('&','').lower().startswith('still evaluating'):
                u.SendMessageW(c['hwnd'],0x00F5,0,0)
        return True
    u.EnumWindows(cb,0)
report={'source_url':'https://www.mediafire.com/file/lesesf5dftbe8nc/reaperp.zip/file','source_zip_sha256':source_sha,'reaper_exe_sha256':hashlib.sha256(exe.read_bytes()).hexdigest(),'external_fixture_sha256':vsha,'cases':[]}
(OUT/'source-identity.json').write_text(json.dumps(report,indent=2))
def observed_windows():
    out=[]
    @CALLBACK
    def cb(h,_):
        if u.IsWindowVisible(h):
            b=C.create_unicode_buffer(256);u.GetClassNameW(W.HWND(h),b,len(b))
            out.append({'class':b.value,'title':title(h)[:120],
                        'controls':[c['caption'] for c in children(h) if c['caption']][:30]})
        return True
    u.EnumWindows(cb,0);return out
env=dict(os.environ,APEX_REAPER_GUI_AUDIT=str(ROOT).replace('\\','/'))
p=subprocess.Popen([str(exe),'-newinst','-new','-nosplash','-ignoreerrors','-cfgfile',str(ini),str(lua)],env=env,cwd=exe.parent)
try:
    for index in range(1,4):
        deadline=time.time()+120;s={}
        while time.time()<deadline:
            dismiss_known_startup()
            try:s=json.loads(state.read_text())
            except (OSError,json.JSONDecodeError):pass
            if s.get('error'):raise RuntimeError(s['error'])
            if s.get('index')==index:break
            time.sleep(.25)
        assert s.get('index')==index,'REAPER script did not expose a real floating FX window'
        report['reaper_version']=s['version']
        matches=re.findall(r'(?:0x|: )([0-9a-fA-F]+)',s['handle']);assert matches,s['handle']
        dismiss_known_startup();time.sleep(.5)
        h=int(matches[-1],16);native=rect(h)
        for label,w,hh in [('native',native[2],native[3]),('large',900,650),('medium',700,420),('phone_landscape',620,300),('phone_portrait',340,620)]:
            u.SetWindowPos(h,0,8,8,0,0,0x0041) # move only; actual resize is a border drag
            dismiss_known_startup();u.SetForegroundWindow(W.HWND(h));time.sleep(.2)
            before=rect(h);sx=before[0]+before[2]-2;sy=before[1]+before[3]-2
            u.SetCursorPos(sx,sy);u.mouse_event(0x0002,0,0,0,0)
            for step in range(1,9):
                u.SetCursorPos(int(sx+(w-before[2])*step/8),int(sy+(hh-before[3])*step/8));time.sleep(.05)
            u.mouse_event(0x0004,0,0,0,0);time.sleep(.5)
            b=rect(h);cs=children(h)
            # Screen capture of real GUI. Only FX windows, no user config/license.
            ImageGrab.grab(bbox=(b[0],b[1],b[0]+b[2],b[1]+b[3])).save(OUT/f'{index}-{label}.png')
            report['cases'].append({'fx':s['name'],'case':label,'method':'interactive-border-drag','requested':[w,hh],'actual_window':b,'client':rect(h,True),'visible_children':cs})
        assert len({tuple(c['actual_window'][2:]) for c in report['cases'] if c['fx']==s['name']})>1,'No effective resize observed'
        command.write_text('next')
    (OUT/'measurements.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps({'status':'REAPER_REAL_GUI_CAPTURED','version':report['reaper_version'],'fx_count':3,'resize_cases':len(report['cases']),'source_zip_sha256':source_sha}))
finally:
    (OUT/'startup-windows.json').write_text(json.dumps({'process_exit':p.poll(),'state':s if 's' in locals() else {},'windows':observed_windows()},indent=2))
    if p.poll() is None:p.terminate()
    # Only sanitized screenshots/metrics in OUT are uploaded, never the package.
