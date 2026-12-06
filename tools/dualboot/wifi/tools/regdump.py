import sys,struct,re
p=sys.argv[1]; b=open(p,'rb').read()
pe=struct.unpack_from('<I',b,0x3c)[0]; n=struct.unpack_from('<H',b,pe+6)[0]; osz=struct.unpack_from('<H',b,pe+20)[0]
secs=[(bytes(b[pe+24+osz+i*40:pe+24+osz+i*40+8]).rstrip(b'\0'),)+struct.unpack_from('<IIII',b,pe+24+osz+i*40+8) for i in range(n)]
base=0x140000000
def v2o(va):
  r=va-base
  for nm,vs,v,rs,ro in secs:
    if v<=r<v+rs: return ro+r-v
flt=re.compile(sys.argv[2],re.I) if len(sys.argv)>2 else None
for nm,vs,v,rs,ro in secs:
  if nm!=b'.data': continue
  for o in range(ro,ro+rs-64,8):
    ln,mx=struct.unpack_from('<HH',b,o)
    if ln==0 or ln>160 or ln%2 or mx!=ln+2: continue
    ptr=struct.unpack_from('<Q',b,o+8)[0]
    so=v2o(ptr)
    if so is None: continue
    try: s=b[so:so+ln].decode('utf-16le')
    except: continue
    if not re.fullmatch(r'[\*A-Za-z0-9_\.]+',s): continue
    f=struct.unpack_from('<IIIIQQQ',b,o+16)
    if flt and not flt.search(s): continue
    print(f'{s:36} type {f[0]} off {f[1]:4x} size {f[2]} def {f[4]} min {f[5]} max {f[6]}')
