import struct, zipfile, sys
jar=r"D:\ebba-kernel\out\v63_lineage-platform.jar"
z=zipfile.ZipFile(jar)
d=z.read("classes.dex")
print("dex size",len(d),"magic",d[:8])
def u32(o): return struct.unpack_from("<I",d,o)[0]
def u16(o): return struct.unpack_from("<H",d,o)[0]
def uleb(o):
    r=0;s=0
    while True:
        b=d[o];o+=1;r|=(b&0x7f)<<s
        if b<0x80: break
        s+=7
    return r,o
str_n=u32(0x38); str_off=u32(0x3c); typ_n=u32(0x40); typ_off=u32(0x44); proto_n=u32(0x48); proto_off=u32(0x4c); meth_n=u32(0x58); meth_off=u32(0x5c); cls_n=u32(0x60); cls_off=u32(0x64)
def s(idx):
    so=u32(str_off+idx*4)
    n,o=uleb(so); e=d.index(b"\0",o)
    return d[o:e].decode("utf-8","replace")
def t(idx): return s(u32(typ_off+idx*4))
def proto_str(idx):
    po=u32(proto_off+idx*12)
    shorty_idx=u32(po); ret=u32(po+4); params_off=u32(po+8)
    ps=[]
    if params_off:
        n=u32(params_off)
        for i in range(n): ps.append(t(u32(params_off+4+i*2)))
    return "("+ "".join(ps) +")"+t(ret)
print("method count",meth_n,"class defs",cls_n)
for ci in range(cls_n):
    co=cls_off+ci*32
    cidx=u32(co); cdata=u32(co+24)
    if t(cidx)!="Llineageos/hardware/LineageHardwareManager;": continue
    print("class idx",cidx,"class_data_off",hex(cdata))
    o=cdata
    sf,o=uleb(o); inf,o=uleb(o); dm,o=uleb(o); vm,o=uleb(o)
    print("sizes",sf,inf,dm,vm)
    for kind,cnt in (("direct",dm),("virtual",vm)):
        midx=0
        for i in range(cnt):
            diff,o=uleb(o); acc,o=uleb(o); code,o=uleb(o); midx+=diff
            mo=meth_off+midx*8
            mc=u16(mo); mp=u16(mo+2); mn=u32(mo+4)
            if s(mn)=="getAIDLService":
                print(kind,"method_idx",midx,"name",s(mn),"proto",proto_str(mp),"access",hex(acc),"code_off",hex(code))
                if code:
                    print("  code_item regs",u16(code),"ins",u16(code+2),"outs",u16(code+4),"tries",u16(code+6),"debug",hex(u32(code+8)),"insns_size",u32(code+12))
                    print("  first insns:", " ".join("%04x"%u16(code+16+i*2) for i in range(10)))
