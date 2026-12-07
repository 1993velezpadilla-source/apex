import pathlib,sys,subprocess,tempfile,wave,struct,math
host,plugin=map(lambda p:str(pathlib.Path(p).resolve()),sys.argv[1:3])
def read_float(p):
 b=p.read_bytes()
 assert b[:4]==b'RIFF' and b[8:12]==b'WAVE'
 pos=12
 while pos+8<=len(b):
  tag,n=struct.unpack_from('<4sI',b,pos);pos+=8
  if tag==b'data':return struct.unpack_from('<'+'f'*(n//4),b,pos)
  pos+=n+(n&1)
 raise AssertionError('missing data')
with tempfile.TemporaryDirectory() as temp:
 root=pathlib.Path(temp)
 for channels in (1,2):
  source=root/f'input{channels}.wav'
  frames=24000
  samples=[int(12000*math.sin(.13*i+.7*c)) for i in range(frames) for c in range(channels)]
  with wave.open(str(source),'wb') as w:
   w.setparams((channels,2,48000,frames,'NONE','not compressed'))
   w.writeframes(struct.pack('<'+'h'*len(samples),*samples))
  out=root/f'out{channels}'
  subprocess.run([host,'--capture',plugin,str(out),'--input',str(source),'--block','512'],check=True)
  dry=read_float(out/'wav/dry_48000Hz_file_512blk.wav')
  wet=read_float(out/'wav/wet_48000Hz_file_512blk.wav')
  assert len(dry)==len(wet)==96000
  for i in range(frames):
   for c in (0,1):
    expected=samples[i*channels+min(c,channels-1)]/32768
    assert dry[2*i+c]==expected and wet[2*i+c]==expected*.5
  assert not any(dry[2*frames:]) and not any(wet[2*frames:])
 print('PASS mono/stereo file capture, 192000 exact fixture PCM comparisons, silent tail')
