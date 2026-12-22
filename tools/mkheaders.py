#!/usr/bin/env python3
"""mkheaders.py PPC_DIR FONT.psf[u][.gz] OUT_DIR: writes font.h (console font) and palette.h (the 8-bit system palette, read from
the user's own app_server). Neither is part of this repository."""
import sys,os,gzip,struct
from pefdis import Pef
ppc,font,out=sys.argv[1:]
d=(gzip.open if font.endswith('.gz') else open)(font,'rb').read()
g=d[4:4+4096] if d[:2]==b'\x36\x04' else d[struct.unpack('<I',d[8:12])[0]:][:4096]; assert len(g)==4096,'need an 8x16 font with 256+ glyphs'
a=bytes(Pef(ppc+'/beos/system/servers/app_server').data); o=a.find(b''.join(bytes([8*i]*3+[255]) for i in range(1,6))); assert o>=4,'palette not found'
p=b''.join(a[o-4+4*i:o-1+4*i] for i in range(256))
for n,b in(('font',g),('palette',p)): open(os.path.join(out,n+'.h'),'w').write('static const unsigned char %s[%d]={%s};\n'%(n,len(b),','.join(map(str,b))))
