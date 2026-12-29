"""The checks a pull request must pass. Needs only numpy and scipy; every sound is made here."""
import os,subprocess,sys
from pathlib import Path
import numpy as np
P=Path(__file__).resolve().parent.parent; B=P/'build'; W=B/'check'; W.mkdir(exist_ok=True); sys.path.insert(0,str(P/'test')); import bass_types as T
bad=[]
def need(ok,what): print('ok  ' if ok else 'FAIL',what); bad.append(what) if not ok else None
bass=np.tile(T.make('reese',.85,np.random.default_rng(1).uniform(-8,2,T.NN),17640),1); layer=np.tile(T.make('slap',.6,np.random.default_rng(2).uniform(-8,2,T.NN),17640),1)
for n,x in(('bass',bass),('layer',layer)): x.astype('f4').tofile(W/f'{n}.f32')
r=subprocess.run([str(B/'Release/engine_test.exe'),*[str(W/f) for f in('layer.f32','bass.f32','out.f32','gain.f32')],'44100','0','0','0','0','0','1','0','300','0','99','-'],capture_output=True,text=True); need(r.returncode==0 and np.array_equal(np.fromfile(W/'out.f32','f4'),layer.astype('f4')),'engine with everything off is bit-transparent')
r=subprocess.run([str(B/'host_test_artefacts/Release/host_test.exe'),str(B/'LayerAlign_artefacts/Release/VST3/BassLayerAlign.vst3'),str(W/'layer.f32'),str(W/'bass.f32')],capture_output=True,text=True); print(r.stdout); need(r.returncode==0,'the plugin loads and behaves in a host')
for line,problems in T.all_types(): print(line); need(not problems,line.split('|')[0].strip()+' '+', '.join(problems)) if problems else None
need(True,'bass types done'); print('FAILED: '+'; '.join(bad) if bad else 'ALL OK'); sys.exit(bool(bad))
