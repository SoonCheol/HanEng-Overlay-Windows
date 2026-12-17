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
FLAG_W=96
FLAG_H=64
lines=['#pragma once','constexpr int BADGE_N=96;','constexpr int FLAG_W=96;','constexpr int FLAG_H=64;']

def draw_trigram(draw,x,y,broken):
    for row,is_broken in enumerate(broken):
        yy=y+row*7
        if is_broken:
            draw.rectangle((x,yy,x+7,yy+3),fill='#111111')
            draw.rectangle((x+11,yy,x+18,yy+3),fill='#111111')
        else:
            draw.rectangle((x,yy,x+18,yy+3),fill='#111111')

# Korean flag panel: full white field, large Taegeuk, and all four trigrams.
cursor_ko=Image.new('RGBA',(FLAG_W,FLAG_H),(255,255,255,255))
kd=ImageDraw.Draw(cursor_ko)
draw_trigram(kd,5,7,[False,False,False])
draw_trigram(kd,73,7,[True,False,True])
draw_trigram(kd,5,40,[False,True,False])
draw_trigram(kd,73,40,[True,True,True])
taegeuk=ko.resize((40,40),Image.Resampling.LANCZOS)
cursor_ko.paste(taegeuk,(28,12))
kd.ellipse((27,11,69,53),outline='#111111',width=2)
kd.rectangle((0,0,95,63),outline='#111111',width=3)
kd.rectangle((3,3,92,60),outline='white',width=2)

# US flag panel: thick red/white stripes and an oversized star in the blue canton.
cursor_en=Image.new('RGBA',(FLAG_W,FLAG_H),(255,255,255,255))
ed=ImageDraw.Draw(cursor_en)
for i in range(13):
    if i%2==0:
        y0=round(i*FLAG_H/13);y1=round((i+1)*FLAG_H/13)
        ed.rectangle((3,y0,92,y1),fill='#B22234')
canton_w=39;canton_h=35
ed.rectangle((3,3,3+canton_w,3+canton_h),fill='#17365D')
star=[]
for i in range(10):
    radius=12 if i%2==0 else 5
    angle=-math.pi/2+i*math.pi/5
    star.append((22+math.cos(angle)*radius,20+math.sin(angle)*radius))
ed.polygon(star,fill='white')
ed.rectangle((0,0,95,63),outline='#111111',width=3)
ed.rectangle((3,3,92,60),outline='white',width=2)

for name,texture in [('ko',cursor_ko),('en',cursor_en)]:
    texture_values=[]
    for rr,gg,bb,aa in texture.getdata():
        texture_values.extend((round(bb*aa/255),round(gg*aa/255),round(rr*aa/255),aa))
    lines.append('constexpr unsigned char flag_'+name+'[] = {')
    for i in range(0,len(texture_values),32): lines.append(','.join(map(str,texture_values[i:i+32]))+',')
    lines.append('};')
for name,im in [('ko',ko),('en',us)]:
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
