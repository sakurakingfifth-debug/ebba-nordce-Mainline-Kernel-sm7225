import struct, zipfile
d=zipfile.ZipFile(r"D:\ebba-kernel\out\v63_lineage-platform.jar").read("classes.dex")
def u32(o): return struct.unpack_from("<I",d,o)[0]
def u16(o): return struct.unpack_from("<H",d,o)[0]
def uleb(o):
    r=0;s=0
    while True:
        b=d[o];o+=1;r|=(b&0x7f)<<s
        if b<0x80: break
        s+=7
    return r,o
str_off=u32(0x3c); typ_off=u32(0x44); proto_off=u32(0x4c); meth_off=u32(0x5c)
def s(idx):
    so=u32(str_off+idx*4); n,o=uleb(so); e=d.index(b"\0",o); return d[o:e].decode("utf-8","replace")
for ci in range(u32(0x60)):
    co=u32(0x64)+ci*32; cidx=u32(co); cdata=u32(co+24)
    if s(u32(typ_off+cidx*4))!="Llineageos/hardware/LineageHardwareManager;": continue
    o=cdata
    sf,o=uleb(o); inf,o=uleb(o); dm,o=uleb(o); vm,o=uleb(o)
    # skip fields
    for _ in range(sf+inf):
        _,o=uleb(o); _,o=uleb(o)
    for kind,cnt in (("direct",dm),("virtual",vm)):
        midx=0
        for i in range(cnt):
            diff,o=uleb(o); acc,o=uleb(o); code,o=uleb(o); midx+=diff
            mo=meth_off+midx*8; mn=u32(mo+4)
            print(kind,midx,hex(acc),hex(code),s(mn))
