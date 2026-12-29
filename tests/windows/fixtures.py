"""Produce synthetic, copyright-free input files without accessing a real library."""
from pathlib import Path
import math
import struct
import sqlite3
import sys
import zlib


def png(width, height):
    def chunk(kind, body):
        return struct.pack(">I",len(body)) + kind + body + struct.pack(">I",zlib.crc32(kind+body))

    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend((round(255*x/(width-1)),round(230*y/(height-1)),65+80*((x//67+y//67)%2)))
    header = struct.pack(">2I5B",width,height,8,2,0,0,0)
    return b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",header)+chunk(b"IDAT",zlib.compress(rows))+chunk(b"IEND",b"")


def dng(width, height):
    """Little-endian, uncompressed RGGB mosaic with a D65 color matrix."""
    tags = {}
    def entry(tag, typ, values):
        if isinstance(values,bytes):
            count,raw = len(values),values
        else:
            count = len(values)//(2 if typ in (5,10) else 1)
            raw = struct.pack("<"+str(len(values))+{3:"H",4:"I",5:"I",10:"i"}[typ],*values)
        tags[tag]=(typ,count,raw)

    for tag, value in [(256,width),(257,height),(273,0),(278,height),(279,width*height*2),(50717,65535)]:
        entry(tag,4,[value])
    for tag, value in [(258,16),(259,1),(262,32803),(274,1),(277,1),(284,1),(50714,128),(50778,21)]:
        entry(tag,3,[value])
    entry(271,2,b"Koma\x00")
    entry(272,2,b"Test camera\x00")
    entry(33421,3,[2,2])
    entry(33422,1,bytes([0,1,1,2]))
    entry(50706,1,bytes([1,4,0,0]))
    entry(50707,1,bytes([1,1,0,0]))
    entry(50708,2,b"Koma Test camera\x00")
    entry(50721,10,[32405,10000,-15371,10000,-4985,10000,-9693,10000,18760,10000,415,10000,
                    556,10000,-2040,10000,10572,10000])
    entry(50728,5,[1,1,1,1,1,1])
    offset=8+2+12*len(tags)+4
    data = bytearray()
    entries = bytearray()
    for tag,(typ,count,buf) in sorted(tags.items()):
        if len(buf)>4:
            p=offset+len(data)
            data.extend(buf)
            if len(data)%2:
                data.append(0)
            buf=struct.pack("<I",p)
        if tag==273:
            strip_offset=len(entries)+8
        entries.extend(struct.pack("<HHI4s",tag,typ,count,buf))
    struct.pack_into("<I",entries,strip_offset,offset+len(data))
    header=struct.pack("<2sHIH",b"II",42,8,len(tags))+entries+bytes(4)+data
    pixels=bytearray()
    for y in range(height):
        for x in range(width):
            u,v=x/width,y/height
            rgb=(.08+u*.88,.035+v*.64,.25+math.sin(17*u)*.195)
            pixels.extend(struct.pack("<H",128+int(65280*rgb[(y%2)+(x%2)])))
    return header+pixels


def landscape(width, height):
    """Sky, mountain ridges and a red balloon for offline mask integration."""
    def chunk(kind, body):
        return struct.pack(">I",len(body)) + kind + body + struct.pack(">I",zlib.crc32(kind+body))
    pixels=bytearray()
    for y in range(height):
        pixels.append(0)
        for x in range(width):
            u,v=x/width,y/height
            p=(46+205*v,122+147*v,211+72*v)
            if v>.61-.092*math.sin(u*10)-.026*math.cos(u*53):
                p=(96+65*v,147+12*v,157+13*v)
            if v>.73-.052*math.cos(u*9)-.015*math.sin(u*40):
                p=(46+50*u,91+44*u,76+32*u)
            if v>.86+.06*u:
                p=(30+60*u,75+65*u,22+30*u)
            a,b=(u-.52)/.155,(v-.43)/.25
            d=a*a+b*b
            if d<1:
                light=math.sqrt(1-d)*.68+.27-.11*a-.11*b
                spec=55*math.exp(-((a+.43)**2+(b+.54)**2)*44)
                p=(52+203*light+spec,10+20*light+spec,8+8*light+spec)
            elif abs(a)<.055 and 1<b<1.04:
                p=(160,30,20)
            elif abs(a-.11*math.sin(9*(b-1.04)))<.008 and b>=1.04:
                p=(227,230,203)
            pixels.extend(max(0,min(255,int(t))) for t in p)
    head=struct.pack(">2I5B",width,height,8,2,0,0,0)
    return b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",head)+chunk(b"IDAT",zlib.compress(pixels))+chunk(b"IEND",b"")


def create(target):
    target.mkdir(parents=True, exist_ok=False)
    (target/"光影 sample.png").write_bytes(png(1201,743))
    (target/"胶片 raw.dng").write_bytes(dng(720,480))
    (target/"balloon.png").write_bytes(landscape(720,480))
    photos=target/"迁移样本"
    photos.mkdir()
    (photos/"胶片 01.png").write_bytes(png(200,120))
    db=sqlite3.connect(target/"外部目录.lrcat")
    try:
        db.executescript("""
            CREATE TABLE AgLibraryRootFolder (id_local INTEGER PRIMARY KEY,absolutePath TEXT);
            CREATE TABLE AgLibraryFolder (id_local INTEGER PRIMARY KEY,rootFolder INTEGER,pathFromRoot TEXT);
            CREATE TABLE AgLibraryFile (id_local INTEGER PRIMARY KEY,folder INTEGER,baseName TEXT,extension TEXT);
            CREATE TABLE Adobe_images (id_local INTEGER PRIMARY KEY,rootFile INTEGER,rating REAL,colorLabels TEXT,pick REAL);
            CREATE TABLE AgLibraryCollection (id_local INTEGER PRIMARY KEY,name TEXT);
            CREATE TABLE AgLibraryCollectionImage (collection INTEGER,image INTEGER);
            INSERT INTO AgLibraryRootFolder VALUES(1,'/Volumes/Fixture/迁移样本');
            INSERT INTO AgLibraryFolder VALUES(1,1,'');
            INSERT INTO AgLibraryFile VALUES(1,1,'胶片 01','png'),(2,1,'离线照片','dng');
            INSERT INTO Adobe_images VALUES(1,1,5,'Green',1),(2,2,4,'Blue',0);
            INSERT INTO AgLibraryCollection VALUES(1,'精选');
            INSERT INTO AgLibraryCollectionImage VALUES(1,1),(1,2);
        """)
        db.commit()
    finally:
        db.close()
    (target/"broken.png").write_bytes(b"\x89PNG\r\n\x1a\n\x00\x00\xff")


if __name__ == "__main__":
    create(Path(sys.argv[1]))
