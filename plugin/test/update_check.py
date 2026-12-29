"""Update path against a local server: good, same, older, tampered, unsigned, foreign key, cut short, missing, off. Then the installer in a sandbox folder, with the plugin file in use."""
import sys,threading,http.server,shutil,ctypes,subprocess,hashlib,base64,os
from pathlib import Path
sys.path.insert(0,str(Path('../tools').resolve())); import release as R
from cryptography.hazmat.primitives.asymmetric import ec
W=Path('build/upd').resolve(); shutil.rmtree(W,ignore_errors=True); (W/'www').mkdir(parents=True); EXE=os.getcwd()+'/build/update_test_artefacts/Release/update_test.exe'
class Q(http.server.SimpleHTTPRequestHandler):
    def __init__(s,*a,**k): super().__init__(*a,directory=str(W/'www'),**k)
    def log_message(s,*a): pass
srv=http.server.ThreadingHTTPServer(('127.0.0.1',0),Q); threading.Thread(target=srv.serve_forever,daemon=True).start(); url=f'http://127.0.0.1:{srv.server_port}/'
n=R.key().public_key().public_numbers(); K=(n.x.to_bytes(32,'big')+n.y.to_bytes(32,'big')).hex()
hdr=Path('src/UpdateKey.h').read_text(); assert ''.join(x.strip()[2:] for x in hdr[hdr.index('= {')+3:hdr.index('}')].split(','))==K; print('key in the plugin matches the signing key')
S=W/'www/BassLayerAlign-Setup.exe'; L=W/'www/latest.txt'; good=os.urandom(3_000_000); ok=True
def case(name,want,setup=good,man=None,u=url,mine='0.2.0'):
    global ok
    S.write_bytes(good); m=R.manifest('0.3.0',S); S.write_bytes(setup); L.unlink(missing_ok=True)
    if man is not None: m=man(m)
    if m: L.write_text(m,newline='\n')
    d=W/('d_'+name.replace(' ','_')); o=subprocess.run([EXE,u,mine,K,str(d)],capture_output=True,text=True).stdout.strip(); g=o.startswith(want) and (('file 1' in o)==(want=='ready')); ok&=g; print(f"{'ok  ' if g else 'FAIL'} {name:28} {o}")
fk=ec.generate_private_key(ec.SECP256R1())
def foreign(m): k=R.key; R.key=lambda:fk; S.write_bytes(good); x=R.manifest('0.3.0',S); R.key=k; return x
case('new version','ready'); case('same version','current',mine='0.3.0'); case('older on server','current',mine='0.10.0'); case('installer tampered','failed',setup=good[:-1]+b'x'); case('installer cut short','failed',setup=good[:1000]); case('version edited','failed',man=lambda m:m.replace('0.3.0','9.9.9')); case('signed by someone else','failed',man=foreign); case('garbage','failed',man=lambda m:'hello'); case('no release yet','current',man=lambda m:''); case('server off','offline',u='http://127.0.0.1:9/')
box=W/'box'; inst=W/'setup.exe'; mk=['C:/Program Files (x86)/NSIS/makensis.exe','/V2','/DVERSION=0.2.0',f'/DVST={R.VST}',f'/DOUT={inst}',f'/DSANDBOX={box}',str(R.ROOT/'tools/setup.nsi')]; subprocess.run(mk,check=True)
dll=box/'VST3/BassLayerAlign.vst3/Contents/x86_64-win/BassLayerAlign.vst3'; src=R.VST/'Contents/x86_64-win/BassLayerAlign.vst3'; same=lambda:dll.read_bytes()==src.read_bytes()
r=subprocess.run([str(inst),'/S']).returncode; print('fresh install',r,same()); ok&=r==0 and same()
h=ctypes.WinDLL(str(dll)); r=subprocess.run([str(inst),'/S']).returncode; print('update while a program uses it',r,same(),[p.name for p in dll.parent.iterdir()]); ok&=r==0 and same()
print('ALL OK' if ok else 'FAILED'); os._exit(0 if ok else 1)
