import sys,struct
b=open(sys.argv[1],'rb').read()
pe=struct.unpack_from('<I',b,0x3c)[0]; n=struct.unpack_from('<H',b,pe+6)[0]; osz=struct.unpack_from('<H',b,pe+20)[0]
secs=[struct.unpack_from('<IIII',b,pe+24+osz+i*40+8) for i in range(n)]
def rd(va,sz):
  r=va-0x140000000
  for vs,v,rs,ro in secs:
    if v<=r<v+rs: return b[ro+r-v:ro+r-v+sz]
for a in sys.argv[2:]:
  print(a, rd(int(a,16),8).hex())
