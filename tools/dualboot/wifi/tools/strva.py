import sys,struct,re
p=sys.argv[1]; b=open(p,'rb').read()
pe=struct.unpack_from('<I',b,0x3c)[0]; n=struct.unpack_from('<H',b,pe+6)[0]; osz=struct.unpack_from('<H',b,pe+20)[0]
secs=[struct.unpack_from('<IIII',b,pe+24+osz+i*40+8) for i in range(n)]
def off2va(o):
  for vs,va,rs,ro in secs:
    if ro<=o<ro+rs: return 0x140000000+va+o-ro
for s in sys.argv[2:]:
  for m in re.finditer(re.escape(s.encode()),b):
    o=m.start()
    while o>0 and b[o-1]!=0: o-=1
    print(hex(off2va(o)), b[o:o+140].split(b'\0')[0])
