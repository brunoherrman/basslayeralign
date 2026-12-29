"""release.py            : builds the installer, the zip and the signed latest.txt in DISTRIBUIR/<version>
release.py --publish  : also uploads them as a GitHub release (needs the repository to exist)"""
import base64,hashlib,os,re,shutil,subprocess,sys
from pathlib import Path
from cryptography.hazmat.primitives import hashes,serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature
ROOT=Path(__file__).resolve().parent.parent; KEY=ROOT.parent/'LayerAlign-keys'/'update_key.pem'; OUT=ROOT/'DISTRIBUIR'; REPO='brunoherrman/basslayeralign'
VST=ROOT/'plugin/build/LayerAlign_artefacts/Release/VST3/BassLayerAlign.vst3'
def key():
    if not KEY.exists(): KEY.write_bytes(ec.generate_private_key(ec.SECP256R1()).private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()))
    return serialization.load_pem_private_key(KEY.read_bytes(),None)
def public_header(path):
    n=key().public_key().public_numbers(); b=n.x.to_bytes(32,'big')+n.y.to_bytes(32,'big'); path.write_text('// made by tools/release.py: public half of the update signing key\n#pragma once\nstatic const unsigned char kUpdateKey[64] = { '+', '.join(f'0x{c:02x}' for c in b)+' };\n')
def manifest(version,setup):
    h=hashlib.sha256(setup.read_bytes()).hexdigest(); r,s=decode_dss_signature(key().sign(f'BassLayerAlign {version} {h}'.encode(),ec.ECDSA(hashes.SHA256()))); return f"{version} {h} {base64.b64encode(r.to_bytes(32,'big')+s.to_bytes(32,'big')).decode()}\n"
def setup(version,out,vst=VST): subprocess.run(['C:/Program Files (x86)/NSIS/makensis.exe','/V2',f'/DVERSION={version}',f'/DVST={vst}',f'/DOUT={out}',str(ROOT/'tools/setup.nsi')],check=True)
if __name__=='__main__':
    if '--header' in sys.argv: public_header(ROOT/'plugin/src/UpdateKey.h'); sys.exit()
    v=re.search(r'VERSION (\d+\.\d+\.\d+) LANG',(ROOT/'plugin/CMakeLists.txt').read_text())[1]
    assert f'"{v}"' in (VST/'Contents/Resources/moduleinfo.json').read_text(),'build the plugin first'
    READ=OUT/'LEIA-ME.txt'; OUT=OUT/v; OUT.mkdir(exist_ok=True); s=OUT/'BassLayerAlign-Setup.exe' # one folder per version; an installer already there (the one that was listened to) is kept
    if not s.exists(): setup(v,s)
    (OUT/'latest.txt').write_text(manifest(v,s),newline='\n')
    stage=ROOT/'plugin/build/zip'; shutil.rmtree(stage,ignore_errors=True); stage.mkdir(); shutil.copytree(VST,stage/VST.name); shutil.copy(READ,stage); shutil.make_archive(str(OUT/f'BassLayerAlign-{v}-Windows'),'zip',stage)
    print('\n'.join(f'{p.name} {p.stat().st_size}' for p in OUT.iterdir() if p.is_file()))
    if '--publish' in sys.argv: subprocess.run(['gh','release','create','v'+v,str(s),str(OUT/'latest.txt'),str(OUT/f'BassLayerAlign-{v}-Windows.zip'),'--repo',REPO,'--title',f'BassLayerAlign {v}','--notes-file',str(ROOT/'tools/notes.md')],check=True)
