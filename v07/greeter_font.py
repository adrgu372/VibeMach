"""Generate antialiased glyph coverage at native pixel sizes using host FreeType."""
from pathlib import Path
from PIL import ImageFont
def generate(root,out):
    data=bytearray()
    tables=[]
    for size,bold,chars in [(14,False,None),(18,False,None),(23,True,None),(32,False,None),(52,False,'ABCDEFGHIJKLMNOPQRSTUVWXYZ')]:
        path=root/'browser-port/native/fonts'/('DejaVuSans-Bold.ttf' if bold else 'DejaVuSans.ttf')
        font=ImageFont.truetype(str(path),size)
        glyphs=[]
        for i in range(32,127):
            c=chr(i)
            if chars and c not in chars:
                glyphs.append('{0}');continue
            mask,(x,y)=font.getmask2(c,mode='L',anchor='ls')
            glyphs.append('{%d,%d,%d,%d,%d,%d}'%(len(data),x,y,*mask.size,round(font.getlength(c))))
            data.extend(bytes(mask))
        tables.append('{'+','.join(glyphs)+'}')
    with out.open('w') as f:
        f.write('static const struct glyph fonts[5][95]={'+',\n'.join(tables)+'};\n')
        f.write('static const unsigned char pixels[]={\n')
        for i in range(0,len(data),64): f.write(','.join(map(str,data[i:i+64]))+',\n')
        f.write('};\n')
