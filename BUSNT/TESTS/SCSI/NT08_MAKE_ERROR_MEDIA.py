"""Generate ordinary deterministic NT08e.5 CD test media on a modern host.
Python 3 + cryptography (AES). No external image, drive, or game required.
Usage: python NT08_MAKE_ERROR_MEDIA.py NEW_DIRECTORY
"""
import hashlib
import pathlib
import struct
import sys
import zlib
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

N = 128
BAD = (41, 56, 57)
MAGIC = b"NT08 ERROR MAP FIXTURE V1"
def u16(b, o, v): struct.pack_into("<H", b, o, v)
def u32(b, o, v): struct.pack_into("<I", b, o, v)
def both16(b, o, v): struct.pack_into("<H", b, o, v); struct.pack_into(">H", b, o+2, v)
def both32(b, o, v): struct.pack_into("<I", b, o, v); struct.pack_into(">I", b, o+4, v)
def msf(lba):
    n = lba+150
    return (n//4500, n//75%60, n%75)
def bcd(n): return (n//10)*16+n%10
def field(p, off, size, s): p[off:off+size] = s.ljust(size,b" ")
def dirent(id):
    p=bytearray(34); p[0]=34
    both32(p,2,20); both32(p,10,2048)
    p[18:25]=bytes((126,12,19,0,0,0,0)); p[25]=2
    both16(p,28,1); p[32:34]=bytes((1,id))
    return p
def payload(lba):
    p=bytearray(2048)
    if lba==16:
        p[0:7]=b"\x01CD001\x01"
        field(p,8,32,b"RETROCD"); field(p,40,32,b"NT08_ERROR_MAP")
        both32(p,80,N); both16(p,120,1); both16(p,124,1)
        both16(p,128,2048); both32(p,132,10)
        u32(p,140,18); struct.pack_into(">I",p,148,19)
        p[156:190]=dirent(0)
        for o in (190,318,446,574): field(p,o,128,b"RETROCD TEST")
        for o in (702,739,776): field(p,o,37,b"")
        for o in (813,830,847,864): p[o:o+16]=b"0000000000000000"
        p[813:829]=b"2026121900000000"; p[881]=1
    elif lba==17: p[:7]=b"\xffCD001\x01"
    elif lba in (18,19):
        p[0]=1
        struct.pack_into("<IH" if lba==18 else ">IH",p,2,20,1)
    elif lba==20: p[:68]=dirent(0)+dirent(1)
    elif lba==42:
        p[:]=b"\x55"*2047+b"\x54" # near-marker MUST be readable
    elif lba>=40:
        p[:]=bytes((lba*29+i*73+(i>>3))&255 for i in range(2048))
        p[:len(MAGIC)]=MAGIC; u32(p,32,lba)
    return bytes(p)

def edc(p):
    c=0
    for v in p:
        c^=v
        for _ in range(8): c=(c>>1)^(0xd8018001 if c&1 else 0)
    return c
def gf2(v): return ((v<<1)^(0x11d if v&128 else 0))&255
INV={gf2(i)^i:i for i in range(256)}
def parity(raw,major,minor,mult,inc):
    n=major*minor
    out=bytearray(major*2)
    for m in range(major):
        k=(m//2)*mult+m%2; a=b=0
        for j in range(minor):
            v=raw[12+k]; k=(k+inc)%n
            a=gf2(a^v); b^=v
        a=INV[gf2(a)^b]; out[m]=a; out[m+major]=a^b
    return out
def raw2352(lba,p):
    r=bytearray(2352); r[:12]=b"\x00"+b"\xff"*10+b"\x00"
    r[12:16]=bytes((*map(bcd,msf(lba)),1))
    r[16:2064]=p; u32(r,2064,edc(r[:2064]))
    r[2076:2248]=parity(r,86,24,2,86)
    r[2248:2352]=parity(r,52,43,86,88)
    return bytes(r)
def sub96(lba):
    q=bytearray((0x41,1,1,*map(bcd, (lba//4500,lba//75%60,lba%75)),0,*map(bcd,msf(lba)),0,0))
    c=0
    for v in q[:10]:
        c^=v<<8
        for _ in range(8): c=((c<<1)^(0x1021 if c&0x8000 else 0))&65535
    struct.pack_into(">H",q,10,c^65535)
    return bytes(0x40 if q[i//8] & (0x80>>(i%8)) else 0 for i in range(96))

def header(v,tracks,lead):
    d=bytearray(768)
    d[:16]=b"MEDIA DESCRIPTOR"; d[16:18]=bytes((v,1))
    u16(d,20,1); u32(d,80,88)
    struct.pack_into("<iiHBBHHII",d,88,0,lead,1,tracks+3,0,1,tracks,0,112)
    for i,point in enumerate((0xa0,0xa1,0xa2)):
        o=112+80*i; d[o+2]=0x41; d[o+4]=point
        d[o+9:o+12]=bytes((1,0,0) if i==0 else (tracks,0,0) if i==1 else msf(lead))
    return d

def mds1(mapped):
    d=header(1,1,N); t=352; extra=432; foot=440; name=456
    d[t]=0xaa; d[t+2]=0x41; d[t+4]=1
    d[t+9:t+12]=bytes(msf(0)); u32(d,t+12,extra); u16(d,t+16,2352)
    u32(d,t+48,1); u32(d,t+52,foot); u32(d,extra+4,N)
    u32(d,foot,name); d[name:name+11]=b"M1DATA.MDF\0"
    if mapped:
        u32(d,84,480); u32(d,480,1); u32(d,484,488)
        struct.pack_into("<4I",d,488,2,4,1,len(BAD))
        struct.pack_into("<3I",d,504,*BAD)
    return bytes(d[:516 if mapped else 467])

def mds1_dpm():
    # MDS v1 DPM extra block: one monotonically increasing sample per LBA.
    # It is deliberately simple; the acceptance test checks transport and
    # timing policy, not a game-specific physical-disc fingerprint.
    size=504+4*N
    d=bytearray(size); base=mds1(False); d[:len(base)]=base
    u32(d,84,480); u32(d,480,1); u32(d,484,488)
    struct.pack_into("<4I",d,488,1,0,1,N)
    struct.pack_into("<%dI"%N,d,504,*range(1,N+1))
    return bytes(d)

def desc2(base,name,second=False,mapped=False):
    # Secondary audio track forces the real multi-track MDX path.
    lead=N+150 if second else N
    d=header(2,2 if second else 1,lead)
    for i in range(2 if second else 1):
        t=352+80*i; foot=512+32*i; noff=608+32*i
        audio=i==1
        d[t:t+5]=bytes((0xe9 if audio else 2,0 if audio else 8,0x01 if audio else 0x41,0,i+1))
        d[t+9:t+12]=bytes(msf(N if audio else 0))
        u16(d,t+16,2352 if audio else 2144)
        u32(d,t+40,base+N*2144 if audio else base)
        u32(d,t+48,1); u32(d,t+52,foot); u32(d,t+56,N if audio else 0)
        u32(d,foot,noff); u32(d,foot+16,150 if audio else N)
        filename=(name+"\0").encode("utf-16le"); d[noff:noff+len(filename)]=filename
    if mapped:
        u32(d,84,672); u32(d,672,1); u32(d,676,680)
        struct.pack_into("<4I",d,680,2,4,1,len(BAD))
        struct.pack_into("<3I",d,696,*BAD)
    return bytes(d)

def scramble(data, material):
    assert len(data)%16==0
    result=bytearray()
    for pos in range(0,len(data),512):
        enc=Cipher(algorithms.AES(material[32:64]),modes.CBC(material[:16])).encryptor()
        block=enc.update(data[pos:pos+512])+enc.finalize()
        result.extend(v^material[8+i%8] for i,v in enumerate(block))
    return bytes(result)
def encode(desc, payload_bytes=None):
    # Reversible storage-format encoding; fixed synthetic keys/salt for reproducibility.
    salt=hashlib.sha512(b"RetroCD NT08e.5 synthetic salt").digest()
    state=edc(salt)^0x567372ff
    password=bytearray()
    for i in range(0,64,4):
        state=(state*0x35e85a6d+0x1548dce9)&0xffffffff
        word=struct.unpack_from("<I",salt,i)[0]^state^0xec564717
        password.extend(v if v else 0x5f for v in struct.pack("<I",word))
    key=hashlib.pbkdf2_hmac("ripemd160",password,salt,2000,64)
    material=hashlib.sha512(b"RetroCD NT08e.5 synthetic descriptor material").digest()
    header=bytearray(512); header[:64]=salt
    header[68:72]=b"EURT"; header[80:144]=material
    u32(header,0x154,len(desc)-18)
    u32(header,64,zlib.crc32(header[80:336]))
    zipped=zlib.compress(desc[18:],9); zipped+=bytes((-len(zipped))%16)
    encdesc=scramble(zipped,material)
    secret=salt+scramble(header[64:],key)
    if payload_bytes is None:
        front=bytearray(48); front[:18]=desc[:18]; u32(front,44,48+len(encdesc))
        return bytes(front)+encdesc+secret
    front=bytearray(64); front[:18]=desc[:18]; u32(front,44,0xffffffff)
    u32(front,48,64+len(payload_bytes)); u32(front,56,len(encdesc)+64)
    return bytes(front)+payload_bytes+encdesc+secret

def main():
    if len(sys.argv)!=2: raise SystemExit(__doc__)
    out=pathlib.Path(sys.argv[1]); out.mkdir(parents=True,exist_ok=False)
    p=[payload(i) for i in range(N)]
    raw=b"".join(raw2352(i,v) for i,v in enumerate(p))
    good=b"".join(v+sub96(i) for i,v in enumerate(p))
    bad=b"".join((b"\x55"*2048 if i in BAD else v)+sub96(i) for i,v in enumerate(p))
    images={"M1DATA.MDF":raw,"M1OK.MDS":mds1(False),
            "M1BAD.MDS":mds1(True),"M1DPM.MDS":mds1_dpm()}
    for suffix,data in (("OK",good),("BAD",bad)):
        name="M2"+suffix+".MDF"; images[name]=data
        images["M2"+suffix+".MDS"]=encode(desc2(0,name))
        images["MX"+suffix+".MDX"]=encode(desc2(64,"*.mdx"),data)
    for suffix in ("OK","BAD"):
        images["MXMAP"+suffix+".MDX"]=encode(
            desc2(64,"*.mdx",second=True,mapped=(suffix=="BAD")),
            good+bytes(150*2352))
    for name,data in images.items(): (out/name).write_bytes(data)
    (out/"SHA256.TXT").write_text("".join(f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name,data in sorted(images.items())),encoding="ascii")
    print(f"Generated {len(images)} files; expected failing LBA {BAD}.")
if __name__=="__main__": main()
