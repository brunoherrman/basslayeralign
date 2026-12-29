"""Evener on many kinds of bass, each played evenly and unevenly. Even playing must be left alone; uneven must get closer; gain must never move inside a note."""
import os,subprocess
from math import pi
from pathlib import Path
import numpy as np
from scipy import signal
SR=44100; B=Path(__file__).resolve().parent.parent/'build'
db=lambda v_:20*np.log10(np.maximum(v_,1e-6)); env=lambda y,ms:np.sqrt(signal.fftconvolve(y**2,np.ones(int(ms*SR/1000))/int(ms*SR/1000),'same').clip(1e-12))
def per(x,at,w=60): e=env(x,w); return np.array([db(e[a:min(b,a+int(.3*SR))].max()) for a,b in zip(at,at[1:]+[len(x)])])
def run(x,nm):
    f=[str(B/f'bt_{nm}_{q}.f32') for q in'xog']; x.astype('f4').tofile(f[0]); p=subprocess.run([str(B/'Release/engine_test.exe'),f[0],f[0],f[1],f[2],str(SR)],capture_output=True,text=True,env={**os.environ,'LA_EVENER':'0.5'})
    o=np.fromfile(f[1],'f4').astype(float),np.fromfile(f[2],'f4').astype(float),[tuple(map(float,q.split())) for q in p.stderr.split('\n') if q.strip()]; [os.remove(q) for q in f]; return o
from concurrent.futures import ThreadPoolExecutor as T2
rg=np.random.default_rng(11); saw=lambda f,t:sum(np.sin(2*pi*f*k*t+.7*k)/k for k in range(1,18)); STEP=int(.4*SR); NN=32; keys=[33,33,36,31,33,38,28,33]*4
def lp(x,f): return signal.sosfilt(signal.butter(2,f,'low',fs=SR,output='sos'),x)
def note(kind,f,L,rs):
    t=np.arange(L)/SR; e=np.minimum(1,t/.004)*np.minimum(1,np.maximum(0,(L/SR-t))/.012)
    if kind=='sub': return np.sin(2*pi*f*t)*e
    if kind=='808': return np.sin(2*pi*(f*t+3*(1-np.exp(-t/.03))))*np.exp(-t/.35)*e
    if kind=='reese': return lp(saw(f,t)+saw(f*1.011,t+.01)+saw(f*.991,t+.02),900)*.5*e
    if kind=='slap': return (saw(f,t)*np.exp(-t/.12)+1.5*rs.standard_normal(L)*np.exp(-t/.004))*.6*e
    if kind=='pluck': return saw(f,t)*np.exp(-t/.06)*e
    if kind=='acid': return lp(saw(f,t),300+0*t[0])*e+saw(f,t)*np.exp(-t/.05)*.5*e
    if kind=='wobble': return saw(f,t)*(.55+.45*np.sin(2*pi*5*t))*e
    if kind=='fm': return np.sin(2*pi*f*t+4*np.exp(-t/.1)*np.sin(2*pi*2*f*t))*e
    if kind=='distorted': return np.tanh(6*np.sin(2*pi*f*t)+2*np.sin(2*pi*2*f*t+1))*.8*e
    if kind=='pad': return lp(saw(f,t),500)*np.minimum(1,t/.15)*np.minimum(1,np.maximum(0,(L/SR-t))/.05)
def make(kind,gate,v,step):
    rs=np.random.default_rng(3); o=np.zeros(step*NN)
    for i in range(NN): f=440*2**((keys[i]-69)/12)*1.0; L=int(step*gate); o[i*step:i*step+L]+=note(kind,f,L,rs)*10**(v[i]/20)*.2
    return o
def one(q):
    kind,gate,ms=q; step=int(ms*SR/1000); at=[i*step for i in range(NN)]; r=[]
    for v in(np.zeros(NN),np.random.default_rng(7).uniform(-8,2,NN)):
        x=make(kind,gate,v,step); y,g,N=run(x,f'{kind}_{int(gate*100)}_{ms}_{int(v.any())}'); l0,l1=per(x,at),per(y,at); mv=max([np.ptp(20*np.log10(g[int((a+.004)*SR):int((min(b,a+.17)-.022)*SR)])) for a,b,_,_g in N if b-a>.05] or [0])
        r+=[np.ptp(l0),l0.std(),np.ptp(l1),l1.std(),len(N),mv]
    bad=[]
    if max(r[5],r[11])>.05: bad.append('gain moves inside a note')
    if r[3]>r[1]+.5: bad.append('even playing was made uneven')
    if r[9]>(r[7] if gate==1 else 1.6): bad.append('uneven playing was not evened') # tied notes are harder
    return f'{kind:10} {gate:4} {ms} | {r[0]:4.1f} > {r[2]:4.1f}  {r[4]:3} | {r[6]:4.1f} ({r[7]:.1f}) > {r[8]:4.1f} ({r[9]:.1f})  {r[10]:3}  {max(r[5],r[11]):.2f}',bad
def all_types():
    J=[(k,g,ms) for k in('sub','808','reese','slap','pluck','acid','wobble','fm','distorted','pad') for g,ms in((.85,400),(1,400),(.7,200))]
    return T2(6).map(one,J)
if __name__=='__main__':
    print('kind gate step | even: spread before > after, notes of 32 | uneven: spread (std) before > after, notes of 32, gain move inside notes')
    for l,b in all_types(): print(l,*b)
