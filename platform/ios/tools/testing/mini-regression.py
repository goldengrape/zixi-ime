"""Run on 12 mini SimBox with the validation Probe app and HL keyboard enabled in Settings."""
from pathlib import Path
import subprocess as s,time,re,json
from PIL import Image
base=Path('build').resolve(); d='hl-ime-mini'
def sim(cmd,*args):
 r=s.run(['simbox','native',cmd,d,*map(str,args)],text=True,capture_output=True)
 if r.returncode: raise RuntimeError(r.stdout+' '+r.stderr)
 if cmd!='snapshot':print(cmd,r.stdout[:140],flush=True)
 return r.stdout
def click(x,y):sim('tap','--x',round(x*3),'--y',round(y*3));time.sleep(.10)
def shot(name):
 f=base/(name+'.png');sim('screenshot','--out',f);return f
def value(expect):
 snap=sim('snapshot','--all','--text')
 row=next((l for l in snap.splitlines() if 'id=probe' in l and 'textfield' in l),'')
 print('VALUE',row,flush=True);assert ('value="'+expect+'"') in row,row
 return row
def write(code): 
 keys={'n':(250,633),'i':(268,525),'h':(215,579),'k':(286,579),
 'b':(215,633),'w':(56,525),'j':(250,579),';':(292,687),'q':(20,525)}
 for ch in code:click(*keys[ch])
sim('install',base/'simulator/Payload/HLInput.app')
sim('launch','com.goldengrape.HLInputValidation','--terminate');time.sleep(2.5)
click(160,215);time.sleep(3)
# focus on the new custom keyboard and ensure it is fully present
img=shot('mini-final-idle')
print('REFERENCE/FINAL: native 10/9/7 key centers, screenshot',img,flush=True)
write('nihk');time.sleep(.6);shot('mini-final-nihk')
click(87,687);value('你好，')
write('bwj;');time.sleep(.6);shot('mini-final-ing')
click(261,687);value('你好，北京。')
click(87,687);click(261,687);value('你好，北京。，。')
write('nihk');shot('mini-final-candidate');click(113,477);value('你好，北京。，。你好')
click(22,687);shot('mini-final-numbers');click(20,525);value('你好，北京。，。你好1')
click(22,687);shot('mini-final-alpha');click(42,738);time.sleep(2);shot('mini-final-globe')
print('PASS',flush=True)
