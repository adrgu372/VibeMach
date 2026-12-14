#!/usr/bin/env python3
# Build-time rasterization only. No font renderer or font file in the guest.
from PIL import Image, ImageFont, ImageDraw
from pathlib import Path
import sys
out=Path(__file__).with_name('glyphs.h')
fonts=[('ui',sys.argv[1] if len(sys.argv)>1 else '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf',14,14,18),('mono',sys.argv[2] if len(sys.argv)>2 else '/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf',13,8,17)]
with out.open('w') as f:
    f.write('/* Generated 4-bit antialiased ASCII glyph masks; rasterized at native resolution. */\n')
    for name,path,size,w,h in fonts:
        font=ImageFont.truetype(path,size)
        adv=[]; data=[]
        for c in range(32,127):
            ch=chr(c); im=Image.new('L',(w,h)); d=ImageDraw.Draw(im); d.text((0,0),ch,font=font,fill=255)
            pixels=[(v+8)//17 for v in im.getdata()]; pixels += [0]*(len(pixels)%2)
            data.append([(pixels[i]<<4)|pixels[i+1] for i in range(0,len(pixels),2)])
            adv.append(8 if name=='mono' else max(3,round(font.getlength(ch))))
        f.write(f'#define {name.upper()}_GW {w}\n#define {name.upper()}_GH {h}\nstatic const unsigned char {name}_advance[95]={{'+','.join(map(str,adv))+'};\n')
        f.write(f'static const unsigned char {name}_glyph[95][{len(data[0])}]={{\n')
        for row in data:f.write('{'+','.join(map(str,row))+'},\n')
        f.write('};\n')
