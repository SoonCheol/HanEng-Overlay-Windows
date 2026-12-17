import base64, hashlib, math
from pathlib import Path
from PIL import Image, ImageDraw
root = Path(__file__).resolve().parents[1]
data = base64.b64decode((root/'artwork/taegeuk_reference.webp.b64').read_text(), validate=False)
assert len(data)==4156 and hashlib.sha256(data).hexdigest()=='f14e9391333ffc20ab62e291e6aaa6b1710d9e5f2100865d9bbbcada3de09b3c'
from io import BytesIO
original=Image.open(BytesIO(data)).convert('RGB')
assert original.size==(217,206)
N=384
ko=original.crop((33,21,182,170)).resize((N,N),Image.Resampling.LANCZOS)
us=Image.new('RGB',(N,N),'white')
d=ImageDraw.Draw(us)
# Center crop a standard 1:1.9 flag, keeping the canton visible.
W=round(N*1.9)
left=round((W-N)/2)
flag=Image.new('RGB',(W,N),'white')
f=ImageDraw.Draw(flag)
for i in range(0,13,2):
    f.rectangle((0,round(i*N/13),W,round((i+1)*N/13)-1),fill='#B31942')
cw=round(W*0.4); ch=round(N*7/13)
f.rectangle((0,0,cw-1,ch-1),fill='#0A3161')
for row in range(9):
    for col in range(6 if row%2==0 else 5):
        x=(col+(.5 if row%2==0 else 1))*cw/6
        y=(row+1)*ch/10
        pts=[(x+math.cos(-math.pi/2+j*math.pi/5)*N*(.029 if j%2==0 else .011),y+math.sin(-math.pi/2+j*math.pi/5)*N*(.029 if j%2==0 else .011)) for j in range(10)]
        f.polygon(pts,fill='white')
# Use left-side crop so the canton and stripes both remain legible.
us=flag.crop((round(W*.12),0,round(W*.12)+N,N))
mask=Image.new('L',(N,N)); ImageDraw.Draw(mask).ellipse((0,0,N-1,N-1),fill=255)
out=root/'generated';out.mkdir(exist_ok=True)
lines=['#pragma once','constexpr int BADGE_N=96;','constexpr int FLAG_N=96;']
for name,im in [('ko',ko),('en',us)]:
    # Unframed flag textures are used to fill the cursor silhouette itself.
    texture=im.resize((96,96),Image.Resampling.LANCZOS).convert('RGBA')
    texture_values=[]
    for rr,gg,bb,aa in texture.getdata():
        texture_values.extend((round(bb*aa/255),round(gg*aa/255),round(rr*aa/255),aa))
    lines.append('constexpr unsigned char flag_'+name+'[] = {')
    for i in range(0,len(texture_values),32): lines.append(','.join(map(str,texture_values[i:i+32]))+',')
    lines.append('};')
    # Preserve the tray/application icon; add borders only to the cursor badges.
    if name=='ko':
        app=im.copy()
        app.putalpha(mask)
        app.resize((96,96),Image.Resampling.LANCZOS).save(out/'app.ico',sizes=[(16,16),(24,24),(32,32),(48,48),(64,64),(96,96)])
    # Equal high-contrast rings, each 7.5% of the outer diameter.
    # At the default 20px display size each ring is about 1.5px thick.
    ring=round(N*0.075)
    canvas=Image.new('RGBA',(N,N),(0,0,0,0))
    draw=ImageDraw.Draw(canvas)
    draw.ellipse((0,0,N-1,N-1),fill=(0,0,0,255))
    draw.ellipse((ring,ring,N-1-ring,N-1-ring),fill=(255,255,255,255))
    inset=2*ring
    inner=N-2*inset
    flag_image=im.resize((inner,inner),Image.Resampling.LANCZOS)
    inner_mask=Image.new('L',(inner,inner))
    ImageDraw.Draw(inner_mask).ellipse((0,0,inner-1,inner-1),fill=255)
    canvas.paste(flag_image,(inset,inset),inner_mask)
    # Check the ring order and transparency before downsampling.
    assert canvas.getpixel((N//2,ring//2))==(0,0,0,255)
    assert canvas.getpixel((N//2,ring+ring//2))==(255,255,255,255)
    assert canvas.getpixel((0,0))[3]==0
    im=canvas.resize((96,96),Image.Resampling.LANCZOS)
    vals=[]
    for r,g,b,a in im.getdata():
        vals.extend((round(b*a/255),round(g*a/255),round(r*a/255),a))
    lines.append('constexpr unsigned char badge_'+name+'[] = {')
    for i in range(0,len(vals),32): lines.append(','.join(map(str,vals[i:i+32]))+',')
    lines.append('};')
(out/'badges.h').write_text('\n'.join(lines),encoding='ascii')
print('Original SHA-256 verified; unrotated flag textures and double-bordered overlay assets generated.')
