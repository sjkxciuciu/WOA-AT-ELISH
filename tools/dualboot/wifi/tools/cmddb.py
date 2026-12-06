import sys, struct
# Linux drivers/soc/qcom/cmd-db.c layout.
b = open(sys.argv[1], 'rb').read()
ver, magic = struct.unpack_from('<I4s', b, 0)
print('version', hex(ver), 'magic', magic)
HDR = 8
data_start = HDR + 8 * 16 + 8
for i in range(8):
    slv, hoff, doff, cnt, v = struct.unpack_from('<HHHHH', b, HDR + i * 16)
    if cnt == 0:
        continue
    print(f'slave {slv} cnt {cnt} hoff {hoff:#x} doff {doff:#x}')
    for k in range(cnt):
        e = data_start + hoff + k * 24
        name = b[e:e + 8].split(b'\0')[0].decode('ascii', 'replace')
        addr, ln, off = struct.unpack_from('<IHH', b, e + 16)
        flt = sys.argv[2:] or None
        if flt is None or any(f in name for f in flt):
            print(f'  {name:10s} addr {addr:#07x} len {ln}')
