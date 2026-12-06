import sys,re
b=open(sys.argv[1],'rb').read()
out=open(sys.argv[2],'w',encoding='ascii')
for x in re.findall(rb'[\x20-\x7e]{8,}',b):
    if x.startswith(b'mhi_xprt') or x.startswith(b'wmi cmd endpoint'): continue
    out.write(x.decode()+'\n')
