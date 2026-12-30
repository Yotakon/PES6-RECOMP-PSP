from PIL import Image, ImageDraw
import math
S=512
def new(): im=Image.new('L',(S,S),0); return im,ImageDraw.Draw(im)
def P(*a): return [(x*S/100,y*S/100) for x,y in a]
def E(d,cx,cy,r,f=255): d.ellipse([(cx-r)*S/100,(cy-r)*S/100,(cx+r)*S/100,(cy+r)*S/100],fill=f)
def R(d,x0,y0,x1,y1,r,f=255): d.rounded_rectangle([x0*S/100,y0*S/100,x1*S/100,y1*S/100],r*S/100,fill=f)
I={}
im,d=new(); E(d,50,50,46); d.polygon(P((39,29),(74,50),(39,71)),fill=0); I['PLAY']=im
im,d=new(); w=int(7*S/100); E(d,50,50,46); E(d,50,50,39,0)
d.ellipse([28*S/100,4*S/100,72*S/100,96*S/100],outline=255,width=w); d.line(P((50,6),(50,94)),fill=255,width=w)
d.line(P((8,50),(92,50)),fill=255,width=w); d.line(P((15,28),(85,28)),fill=255,width=w); d.line(P((15,72),(85,72)),fill=255,width=w); I['ONLINE']=im
im,d=new(); R(d,4,12,96,74,8); R(d,12,20,88,66,3,0); d.polygon(P((18,62),(38,38),(50,52),(63,32),(83,62)),fill=255); R(d,42,74,58,86,1); R(d,26,84,74,93,4); I['GFX']=im
im,d=new(); R(d,4,26,96,74,24); E(d,22,66,18); E(d,78,66,18); R(d,18,46,42,54,2,0); R(d,26,38,34,62,2,0); E(d,67,57,5.5,0); E(d,78,45,5.5,0); I['CTL']=im
im,d=new(); d.polygon(P((6,36),(24,36),(48,14),(48,86),(24,64),(6,64)),fill=255); w=int(8*S/100)
for r in (16,32): d.arc([(52-r)*S/100,(50-r)*S/100,(52+r)*S/100,(50+r)*S/100],-52,52,fill=255,width=w)
I['AUD']=im
im,d=new(); R(d,6,16,46,36,7); R(d,6,26,94,86,8); d.line(P((8,40),(92,40)),fill=0,width=int(4*S/100)); I['DATA']=im
im,d=new(); E(d,50,50,46); E(d,50,27,8,0); R(d,43,42,57,78,6,0); I['ABT']=im
im,d=new(); E(d,28,56,22); E(d,52,42,27); E(d,75,58,20); R(d,26,52,76,78,6); d.polygon(P((50,34),(70,56),(58,56),(58,72),(42,72),(42,56),(30,56)),fill=0); I['UPD']=im
with open('runtime/common/launcher_icons.h','w') as f:
    for n,im in I.items():
        a=im.resize((128,128),Image.LANCZOS).tobytes()
        f.write('static const unsigned char IC_%s[16384]={%s};\n'%(n,','.join(map(str,a))))
