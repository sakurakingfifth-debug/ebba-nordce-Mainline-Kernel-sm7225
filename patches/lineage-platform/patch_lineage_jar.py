import struct, zipfile, hashlib, zlib
src=r"D:\ebba-kernel\out\v63_lineage-platform.jar"
out=r"D:\ebba-kernel\work\ahb\lineage-platform.patched.jar"
zin=zipfile.ZipFile(src)
d=bytearray(zin.read("classes.dex"))
code=0x3109c
regs,ins,outs,tries=struct.unpack_from("<HHHH",d,code)
dbg=struct.unpack_from("<I",d,code+8)[0]
size=struct.unpack_from("<I",d,code+12)[0]
print("code_item: regs",regs,"ins",ins,"outs",outs,"tries",tries,"insns_size",size)
io=code+16
print("orig first8:", " ".join("%04x"%struct.unpack_from("<H",d,io+i*2)[0] for i in range(8)))
# patch
struct.pack_into("<HH",d,io,0x0012,0x0011)
for i in range(2,size):
    struct.pack_into("<H",d,io+i*2,0x0000)
print("new first6:", " ".join("%04x"%struct.unpack_from("<H",d,io+i*2)[0] for i in range(6)))
# update dex header signature (sha1 over bytes 0x20..end) & checksum (adler32 over 0x0c..end)
sha=hashlib.sha1(bytes(d[0x20:])).digest()
d[0x0c:0x20]=sha
chk=zlib.adler32(bytes(d[0x0c:])) & 0xffffffff
struct.pack_into("<I",d,0x08,chk)
print("new sig",sha.hex()[:16],"checksum",hex(chk))
# write zip preserving entries
zo=zipfile.ZipFile(out,"w")
for info in zin.infolist():
    data=zin.read(info.filename)
    if info.filename=="classes.dex": data=bytes(d)
    zinfo=zipfile.ZipInfo(info.filename, date_time=info.date_time)
    zinfo.external_attr=info.external_attr
    if info.is_dir(): zinfo.compress_type=zipfile.ZIP_STORED
    elif info.filename=="classes.dex": zinfo.compress_type=zipfile.ZIP_STORED
    else: zinfo.compress_type=zipfile.ZIP_DEFLATED
    zo.writestr(zinfo,data)
zo.close(); zin.close()
zz=zipfile.ZipFile(out); print("testzip",zz.testzip()); dd=zz.read("classes.dex")
print("patched jar",__import__("os").path.getsize(out),"dex",len(dd),"magic",dd[:8],"first", " ".join("%04x"%struct.unpack_from("<H",dd,io+i*2)[0] for i in range(4)))
print("sha256",hashlib.sha256(open(out,"rb").read()).hexdigest()[:16])
