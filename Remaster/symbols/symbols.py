#!/usr/bin/env python3
# Creates the symbols of the remaster as SVG from plain geometry (circles, ellipses, lines, splines).
# Measures in own units, y downwards. Usage: symbols.py <target folder>
import sys,math,os,json
import numpy as np
from scipy.interpolate import CubicSpline
from shapely.geometry import Polygon,Point,LineString,box
from shapely.ops import unary_union
from shapely.affinity import rotate,scale,translate
U=unary_union
def disc(x,y,r): return Point(x,y).buffer(r,quad_segs=48)
def ring(x,y,a,b): return disc(x,y,a)-disc(x,y,b)
def ell(a,b): return scale(disc(0,0,1),a,b,origin=(0,0))
def poly(*p): return Polygon(p)
def line(p,w,cap=2): return LineString(p).buffer(w/2,cap_style=cap,join_style=2,mitre_limit=10)
def rnd(g,r): return g.buffer(-r).buffer(2*r,quad_segs=16).buffer(-r)          # round inner and outer corners
def rout(g,r): return g.buffer(-r).buffer(r,quad_segs=16)                      # outer corners only
def flip(g,x=0): return scale(g,-1,1,origin=(x,0))
def polar(r,a): return r*math.sin(math.radians(a)),-r*math.cos(math.radians(a))
def spline(p,n=60,by=1):
    p=np.array(p,float);t=np.r_[0,np.cumsum(np.hypot(*np.diff(p,axis=0).T))];s=np.linspace(0,t[-1],n)
    return list(zip(CubicSpline(t,p[:,0])(s),CubicSpline(t,p[:,1])(s)))

def science():
    # eight loops; each lies clockwise above the next, hub with three balls
    band=ell(30,116)-ell(22,89);R=band&box(0,-200,200,0);L=band&box(-200,-200,0,0);gap=2.6
    out=[]
    for k in range(8):
        over=rotate(R,45*(k-1),origin=(0,0))      # the right half of the previous one lies above the left half
        out.append(rotate(R,45*k,origin=(0,0)));out.append(rotate(L,45*k,origin=(0,0))-over.buffer(gap))
    g=U(out)-disc(0,0,46)
    return U([g,disc(0,0,41.6)-U([disc(*polar(19,a),15.3) for a in(0,120,240)])])
def engineering():
    def octa(r): return poly(*[polar(r,45*k) for k in range(8)])
    rim=octa(110)-octa(95.5)-U([line([(0,0),polar(150,a)],9) for a in(45,135,225,315)])
    rays=U([disc(0,0,27)]+[line([(0,0),polar(75 if k%2==0 else 68,22.5*k)],9.4 if k%4==0 else 8.4) for k in range(16)])
    return U([rim,octa(88.5)-rays])
def services():
    A,B,C=(0,-98),(-119.5,91.5),(119.5,91.5);T=poly(A,B,C);t,g=27.5,7.4
    def inside(p,q,d):                                       # half plane at distance d inwards
        n=np.array([-(q[1]-p[1]),q[0]-p[0]],float);n/=np.hypot(*n);c=np.array([0,28.]);n=n if (c-np.array(p))@n>0 else -n
        u=(np.array(q)-p)/np.hypot(*(np.array(q)-p));a=np.array(p)-u*999+n*d;b=np.array(p)+u*999+n*d
        return Polygon([a,b,b+n*2000,a+n*2000])
    l,r,b=(A,B),(A,C),(B,C);strip=lambda s:inside(*s,t)-inside(*s,t+g)
    cut=U([strip(l)&inside(*b,t),strip(r)&inside(*l,t),strip(b)&inside(*r,t)])
    core=lambda d:T&inside(*l,d)&inside(*r,d)&inside(*b,d)
    return U([rout(x,2.6) for x in (T-core(t+g)-cut).geoms]+[rout(core(t+g),1.8)-rout(core(t+g+15),1)])
def communications():
    hw,hh,R=113,100.5,372
    s=box(-hw,-hh,hw,hh)&disc(0,R-hh,R)&disc(0,hh-R,R);s=rout(s,42)
    w=[]
    for k in range(4):
        x=np.linspace(-hw-5,hw+5,240);w.append(line(list(zip(x,47.5*-np.cos(2*np.pi*(x-(-67.3+22.4*(k-1)))/134.4))),3.4,1))
    return s-U(w)
def communications_wave():       # game version (comm.pcx, comicon1.flc): outline of the screen with one wave
    hw,hh=113,92;s=rout(box(-hw,-hh,hw,hh)&disc(0,420-hh,420)&disc(0,hh-420,420),30)
    w=spline([((x-12.5)*9.4,(y-10.2)*9.2) for x,y in((2.6,15),(4.4,14.2),(6.2,8.2),(8.5,5.6),(10.6,8.2),(12.2,13),(14.2,15),(16.1,13),(17.4,8),(18.9,5.9),(20.6,8),(21.8,12))])
    return U([s-s.buffer(-9),LineString(w).buffer(4.5)])
def figure():
    h=[(0,24),(14,24),(20,27),(23,34),(23,45),(19,72),(17,90),(21,98),(62,120),(72,165),(84,215),(95,248),(93,264),(84,310),(77,316),(72,303),(64,262),(60,240),(55,234),(52,245),(53,300),(54,345),(55,370),(57,400),(60,440),(61,490),(60,522),(52,543),(44,545),(37,522),(34,490),(31,460),(23,400),(10,358),(0,352)]
    g=Polygon(h+[(-x,y) for x,y in h[::-1]]);g=rnd(g,2.5)
    return g-U([box(-200,y-w,200,y+w) for y,w in((166,2),(211,4),(252,4),(288,5),(322,6),(352,7),(382,7.5),(414,9.5),(451,12),(487,15),(524,15))])
def arrow2(): return [(0,-146),(126,-62),(69,-62),(69,62),(126,62),(0,146),(-126,62),(-69,62),(-69,-62),(-126,-62)]
def transporter_outline():
    a=Polygon(arrow2());f=scale(translate(figure(),0,-285),1/2.464,1/2.464,origin=(0,0))
    return U([a-a.buffer(-2.8,join_style=2),translate(f,0,0)])
def transporter():
    # game version: filled double arrow, figure cut out
    f=scale(translate(figure(),0,-285),1/2.464,1/2.464,origin=(0,0))
    return Polygon(arrow2())-f
def weapons():
    g=[ring(0,0,91,87.5),ring(0,0,80.7,79.7)-box(-200,0,0,200)-box(0,0,200,200)]
    slits=U([box(-99,-y-1.5,99,-y+1.5) for y in(48.5,38.5,31.8,27.6)])
    g+=[(disc(0,0,51.7)&box(-99,-99,99,0))-slits,ring(0,0,80.7,51.7)&box(-99,0,0,99)]
    g+=[ring(0,0,80.7,51.7)&U([box(3+7*k,0,6.6+7*k,99) for k in range(12)])]
    return U(g+[box(-118,-1.6,-87,1.6),box(80,-1.6,118,1.6),box(-1.6,-119,1.6,-50),box(-1.6,0,1.6,119)])
def turbolift():
    up=poly((-5,-180),(-34,-162),(-21,-162),(-21,-136),(-5,-136));side=poly((-174,-7),(-151,-33),(-151,-22),(-126,-22),(-126,-7))
    q=[rnd(box(-67,-122,67,122),7),box(-110,-136,-78,136),box(78,-136,110,136),up,flip(up),scale(up,1,-1,origin=(0,0)),scale(up,-1,-1,origin=(0,0)),side,flip(side),scale(side,1,-1,origin=(0,0)),scale(side,-1,-1,origin=(0,0))]
    return U(q)
# --- emblem of Starfleet (measures of the command template, origin = centre of the circle)
CX,CY=494.1,465.6
def at(p): return [(x-CX,y-CY) for x,y in p]
def delta_outer():
    l=at([(500,312.4),(487,330),(467.7,360),(452.3,390),(438.8,420),(428.3,450),(419.4,480),(412.1,510),(406.4,540),(402,570),(398.8,600),(397.8,612)])
    r=at([(500,312.4),(509,330),(524.3,360),(536.3,390),(547.3,420),(556.7,450),(565.1,480),(572.6,510),(578.3,540),(583,570),(587,600),(588,607)])
    a=at([(397.8,612),(409.3,600),(434,570),(462.4,540),(479.1,525),(500.6,510)]);b=at([(500.6,510),(512,503.6),(523.5,500.9),(533,503.2),(540.8,510)]);c=at([(540.8,510),(550.5,525),(565.5,555),(578.5,585),(588,607)])
    return Polygon(spline(l)+spline(a+b[1:]+c[1:],160)[1:-1]+spline(r)[::-1][:-1]).buffer(0)
def delta_inner():
    l=at([(498.2,321),(492.1,330),(472.2,360),(456.8,390),(443.4,420),(433.2,450),(424.7,480),(417.4,510),(411.8,540),(408.7,570),(407.6,581)])
    r=at([(498.2,321),(501.4,330),(516.4,360),(528.6,390),(539.5,420),(548.5,450),(556.6,480),(563.7,510),(569.6,541)])
    a=at([(407.6,581),(416.6,570),(446.6,540),(463.7,525),(484.3,510),(506,497),(523.7,492.6),(538,496.4),(551.3,510),(561.4,526),(569.6,541)])
    return Polygon(spline(l)+spline(a,160)[1:-1]+spline(r)[::-1][:-1]).buffer(0)
def star(): return Polygon(at([((x-1603)/2.533+370,(y-772)/2.533+310) for x,y in((1926,885),(1955,1080),(2014,1094),(1963,1122),(1971,1187),(1927,1135),(1884,1187),(1891,1122),(1837,1099),(1898,1080))]))
def command():
    o=delta_outer();return U([disc(0,0,109.8)-o,ring(0,0,117.7,113.4)-o,delta_inner()-star(),o-o.buffer(-1.1)])
def pointer():
    # pointer: ring and outline of the delta as bands of equal width (game template po32000)
    o=delta_outer();c=o-o.buffer(-15,join_style=2,mitre_limit=3);return U([c,ring(0,0,122,103)-o])
def pointer_plate():       # everything inside the outer contours, as a dark ground of the pointer
    return U([delta_outer(),disc(0,0,122)]).buffer(-3)
def insignia():
    # title picture: wide ring, delta in front, star raised
    o=delta_outer();return U([ring(0,0,136,117)-o.buffer(2.2),o-star()])
def wreath():
    def q(a,b,c,n=18):
        t=np.linspace(0,1,n);return [tuple((1-u)**2*np.array(a)+2*u*(1-u)*np.array(b)+u*u*np.array(c)) for u in t]
    out=[]
    for tip,o1,base,i1,inn,n1,notch,n2 in (
     ((163,80),(98,130),(126,206),(178,192),(196,138),(168,140),(150,146),(150,110)),((107,135),(54,196),(95,281),(140,262),(156,220),(128,222),(110,220),(104,176)),
     ((50,201),(26,292),(97,358),(134,334),(132,290),(110,300),(88,300),(60,258)),((13,285),(8,392),(99,438),(128,410),(124,363),(108,380),(88,377),(36,345)),
     ((9,391),(20,494),(115,524),(136,496),(131,444),(118,470),(98,468),(36,440)),((20,484),(52,588),(160,604),(168,556),(152,501),(146,545),(124,549),(60,532)),
     ((90,612),(136,662),(207,667),(216,614),(191,563),(190,610),(172,626),(132,622)),((155,677),(204,720),(270,716),(276,662),(239,618),(242,664),(222,680),(188,680))):
        out.append(Polygon(q(tip,o1,base)+q(base,i1,inn)[1:]+q(inn,n1,notch)[1:]+q(notch,n2,tip)[1:-1]).buffer(0))
    out.append(Polygon(q((222,33),(176,70),(167,126))+q((167,126),(262,118),(278,27))[1:]+q((278,27),(258,48),(236,53))[1:]+[(222,33)]).buffer(0))
    out.append(Polygon(q((286,686),(330,712),(380,706))+q((380,706),(452,716),(468,772))[1:]+q((468,772),(436,776),(412,792))[1:]+q((412,792),(396,764),(364,757))[1:]+q((364,757),(400,762),(438,750))[1:]+q((438,750),(384,736),(280,732))[1:]+q((280,732),(300,712),(286,686))[1:-1]).buffer(0))
    l=translate(U(out),-502,-355);return [l,flip(l)]
def book():      # library (only in the game, library.pcx): card with notches, in it a sign in a dark field
    f=lambda *p:[((x-8.5)*5,(y-13.5)*5) for x,y in p]
    card=rnd(box(-37.5,-57.5,37.5,55)-box(17.5,-60,27.5,-52.5)-box(-40,-52.5,-32.5,-47.5)-box(-40,50,-32.5,57),1)
    sign=[line(f((5.5,7),(5.5,18.4),(7.6,18.4)),4.2),line(f((7.5,9.5),(10.6,9.5),(12,10.8),(10.4,13),(7.5,13),(7.5,16)),4.2),line(f((9.2,13),(12.2,17.2)),4.2),line(f((7.5,18.4),(11.4,18.4)),4.2)]
    return U([card-box(*f((3,7))[0],*f((14,20))[0]),*[x&box(*f((3,7))[0],*f((14,20))[0]) for x in sign]])
def constitution():  # chase view: Constitution class from above, bow at the top
    hull=rout(poly((-9,-10),(9,-10),(12,30),(9,70),(5,80),(-5,80),(-9,70),(-12,30)),3)
    pod=rout(poly((36,8),(50,8),(51,30),(49,112),(38,112),(35,30)),4);arm=poly((8,40),(38,58),(38,70),(8,56))
    dish=disc(0,-54,52);body=U([hull,arm,flip(arm)])-dish.buffer(3.5)
    return U([dish-ring(0,-54,40,36.5)-ring(0,-54,14,10.5),body-U([pod,flip(pod)]).buffer(2.5),pod,flip(pod)])
def planet():    # navigation (only in the game)
    r=rotate(ell(100,17)-ell(80,10.5),-14,origin=(0,0));r2=rotate(ell(73,8.5)-ell(58,5.5),-14,origin=(0,0))
    b=disc(0,0,30);back=rotate(box(-150,-60,150,0),-14,origin=(0,0));rr=U([r,r2]);front=(r-back)
    return U([b-front.buffer(2.6),rr-back,(rr&back)-b.buffer(2.6)])
def viewer():    # full screen (fulscrn.pcx): screen with three fields and a mark
    q=lambda x,y:box(x,y,x+5,y+5)-box(x+1.1,y+1.1,x+3.9,y+3.9)
    c=disc(18.5,5.5,3.1);g=U([box(1,1,24,24)-box(2.1,2.1,22.9,22.9),q(3,3),q(3,17),q(17,17),c-disc(18.5,5.5,2.1),disc(18.5,5.5,.9)])
    return translate(scale(g,9.6,9.6,origin=(0,0)),-120,-120)
def log():       # captain's log (caplog.pcx): desk with screen and fields
    g=rnd(box(0,4,26,21),1.2)-U([rnd(box(2.6,5.8,13.2,18.6),.4),rnd(box(17.6,5.8,22.6,9.6),1),rnd(box(17.6,11.2,22.6,14.6),1),rnd(box(15.8,16.8,22.6,18.8),.4)])
    return translate(scale(g,9,9,origin=(0,0)),-117,-112.5)
def cross():     # Zielkreuz (cross.pcx)
    return translate(U([box(8,0,9,6),box(8,11,9,17),box(0,8,6,9),box(11,8,17,9),box(8,8,9,9)]),-8.5,-8.5)
def badge(hw,hh,r):      # frame of the department signs; origin = centre of the symbol as with the command sign
    return translate(rout(box(-hw,-hh,hw,hh)&disc(0,420-hh,420)&disc(0,hh-420,420),r),0,13.4)
def badge_plate(): return badge(153.2,203.5,42)
def badge_line(): return badge(143.1,192.2,33)-badge(137.9,187,28)
# Emblem of the film era for the main menu: star map and laurel. After "Starfleet Headquarters emblem, 2285.svg" by Yaroze86, Memory Alpha,
# CC BY-SA 4.0 (https://memory-alpha.fandom.com/wiki/File:Starfleet_Headquarters_emblem,_2285.svg), and the flag in the game; changed:
# without outer ring and grey ground, newly constructed (the letters too), hoop and embossing added
def bow(x,y,rx,ry,a,b,n=16): return [(x+rx*math.cos(math.radians(a+(b-a)*k/n)),y+ry*math.sin(math.radians(a+(b-a)*k/n))) for k in range(n+1)]
STROKES={   # width, line strokes; height 1, y downwards (centre lines)
 'S':(.6,[[*bow(.3,.25,.26,.25,-20,-180),*bow(.3,.25,.26,.24,180,115,8),*bow(.31,.75,.29,.26,-65,0,8),*bow(.31,.75,.29,.25,0,165)]]),
 'T':(.7,[[(0,0),(.7,0)],[(.35,0),(.35,1.08)]]),'A':(.78,[[(-.03,1.08),(.39,-.02),(.81,1.08)],[(.13,.67),(.65,.67)]]),
 'R':(.68,[[(0,1.08),(0,0),(.38,0),*bow(.38,.26,.25,.26,-90,90),(0,.52)],[(.36,.52),(.7,1.08)]]),
 'F':(.56,[[(.58,0),(0,0),(0,1.08)],[(0,.5),(.5,.5)]]),'L':(.52,[[(0,-.08),(0,1),(.54,1)]]),
 'E':(.6,[[(.61,0),(0,0),(0,1),(.63,1)],[(0,.48),(.57,.48)]]),'H':(.68,[[(0,-.08),(0,1.08)],[(.68,-.08),(.68,1.08)],[(0,.48),(.68,.48)]]),
 'D':(.7,[[(0,0),(.27,0),*bow(.27,.5,.43,.5,-90,90),(0,1),(0,-.08)]]),'Q':(.88,[bow(.44,.5,.44,.5,0,360,40),[(.54,.74),(.9,1.1)]]),
 'U':(.68,[[(0,-.08),*bow(.34,.64,.34,.36,180,0),(.68,-.08)]])}
def arc_text(t,r,h,a,b,w):     # text readable at the top of the circle: base at r, centres of the first and last letter at the angles a and b (0 = top)
    adv=[STROKES[c][0]*h+.36*h for c in t];pos=[0]
    for i in range(1,len(t)): pos.append(pos[-1]+(adv[i-1]+adv[i])/2)
    out=[]
    for c,x in zip(t,pos):
        wd,st=STROKES[c];k=h-w                                   # h including stroke width
        g=U([line([(px*k,py*k) for px,py in l],w) for l in st])&box(-h,-w/2,2*h,k+w/2)
        out.append(rotate(translate(g,-wd*k/2,-r-h+w/2),a+(b-a)*x/pos[-1],origin=(0,0)))
    return U(out)
def seal_branches():
    def chain(*p):             # corner (x, y) or arc (cx, cy, x, y)
        o=[p[0]]
        for q in p[1:]:
            if len(q)==2: o.append(q);continue
            a=o[-1];o+=[tuple((1-t)**2*a[i]+2*t*(1-t)*q[i]+t*t*q[i+2] for i in (0,1)) for t in np.linspace(0,1,15)[1:]]
        return Polygon([((x-903)*.2329,(y-202)*.2329) for x,y in o]).buffer(0)
    l=[chain((44,65),(62,165,113,230),(172,176),(138,280,140,370),(110,412),(50,340,26,240),(65,268),(40,180,44,65)),
       chain((60,393),(130,478),(188,376),(200,520,302,712),(160,660,78,530),(122,541),(70,460,60,393)),
       chain((322,622),(360,715,449,822),(445,752),(527,838),(525,920,597,992),(420,945,285,836),(392,853),(260,790,180,690),(336,752),(318,700,322,622))]
    m=chain((570,848),(620,900,718,935),(692,852),(780,950,903,976),(903,1030),(810,1055,752,1145),(683,1129),(740,1060,858,1020),(760,1035,643,1038),(672,1014),(590,950,570,848))
    return U([*l,*[flip(x) for x in l],U([m,flip(m)]).buffer(.05)])
def seal():
    grid=U([ring(0,0,95.6,89.4),ring(0,0,56,50)]+[rotate(box(-2.2,-140,2.2,140),a,origin=(0,0)) for a in (0,45,90,135)])
    dots=U([disc(x*1.0466,y*1.0466,r*1.0466) for x,y,r in ((-95,-62,12),(16,-71,12),(95,-59,12),(-65,-37,6.5),(56,-42,6.5),(-77,-11,5.5),(33,-15,6),(-70,13,6.5),(-28,9,5.5),(10,32,5.5),(60,26,6.5),(-101,46,7),(-28,59,6.5),(47,93,12),(-26,107,6.5),(-24,-108,5.5))])
    b=seal_branches()
    return [('seal_disc',disc(0,0,134.4)),('seal_chart',U([grid,dots])&disc(0,0,134.4)),('seal_ring',ring(0,0,148,134)),('seal_laurel',b),('seal_relief',b.buffer(-2.2)),
            ('seal_text',U([arc_text('STARFLEET',177,21.5,-68.3,-17.6,3.9),arc_text('HEADQUARTERS',177,21.5,-6.9,68.4,3.9)]))]
# Academy badge (mainicon.flc): bridge, rays and arrow (academy_patch.json) from "Starfleet Academy logo" by Yaroze86, Memory Alpha,
# CC BY-SA 4.0; frame newly constructed, lettering set in SFA Michroma. Origin = axis of rotation, width 389
def set_text(t,a,x0,x1,y0,y1,font='sfa-michroma/sfa-michroma-bold'):   # line between x0 and x1, capitals from y0 to y1, then rotated by a degrees (clockwise)
    from fontTools.ttLib import TTFont
    from fontTools.pens.recordingPen import DecomposingRecordingPen
    f=TTFont(os.path.join(os.path.dirname(os.path.abspath(__file__)),f'../fonts/{font}.ttf'));gs=f.getGlyphSet();cm=f.getBestCmap()
    out=[];x=0
    for c in t:
        n=cm[ord(c)];q=DecomposingRecordingPen(gs);gs[n].draw(q);g=Polygon();cur=[]
        for op,ar in q.value:
            if op=='moveTo': cur=[ar[0]]
            elif op=='lineTo': cur.append(ar[0])
            elif op=='qCurveTo':
                pts=list(ar)
                for k in range(len(pts)-1):
                    e=pts[k+1] if k==len(pts)-2 else ((pts[k][0]+pts[k+1][0])/2,(pts[k][1]+pts[k+1][1])/2);a0=cur[-1]
                    cur+=[tuple((1-u)**2*a0[j]+2*u*(1-u)*pts[k][j]+u*u*e[j] for j in (0,1)) for u in (.25,.5,.75,1)]
            elif op=='curveTo':
                a0=cur[-1];b0,c0,d0=ar
                cur+=[tuple((1-u)**3*a0[j]+3*u*(1-u)**2*b0[j]+3*u*u*(1-u)*c0[j]+u**3*d0[j] for j in (0,1)) for u in (.2,.4,.6,.8,1)]
            elif len(cur)>2: g=g.symmetric_difference(Polygon(cur).buffer(0))
        out.append(translate(g,x,0));x+=gs[n].width
    g=U(out);b=g.bounds;cap=getattr(f['OS/2'],'sCapHeight',0) or f['glyf']['E'].yMax
    g=scale(translate(g,-b[0],0),(x1-x0)/(b[2]-b[0]),-(y1-y0)/cap,origin=(0,0))
    return rotate(translate(g,x0,y1),a,origin=(0,0))
def academy_patch():
    J=json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'academy_patch.json')))
    def part(k):
        g=Polygon()
        for r in J[k]: g=g.symmetric_difference(Polygon(r).buffer(0))
        return g
    tri=lambda d:U([disc(4.5,-113.5,55.5+d),disc(-138.6,121,48+d),disc(147.6,121,48+d)]).convex_hull
    sky=tri(-35.5);text=[set_text('STARFLEET ACADEMY',-60,-174.2,106.6,-98,-83),set_text('EX ASTRIS, SCIENTIA',60,-100.8,178.6,-102,-87),
        set_text('SAN FRANCISCO',0,-139.8,39,142.6,157),disc(50.5,150,3),set_text('MMCLXI',0,62,146,142.6,157)]
    star=translate(scale(pointer(),.17,.17,origin=(0,0)),4.5,-95.5)   # Starfleet sign like the mouse pointer, in place of the arrow of the template
    return [('patch_body',tri(3.5)),('patch_rim',U([tri(3.5)-tri(0),tri(-32)-sky])),('patch_sky',sky),('patch_rays',part('rays')&sky),('patch_sun',part('sun')&sky),
            ('patch_bridge',part('bridge')&sky),('patch_badge',star),('patch_text',U(text))]
PATCH=dict(patch_body='#a92f24',patch_rim='#d0d3d9',patch_sky='#0a86d8',patch_rays='#006cac',patch_sun='#007cc3',patch_bridge='#d0d3d9',patch_badge='#fff',patch_text='#d0d3d9')
# title in the main menu (mainmenu.gfx, 367 x 336) in the font of the template, Final Frontier; scale 2.5 per point, origin top left
def academy_title(): return scale(set_text('RAUMFLOTTENAKADEMIE',0,13.4,354.5,40.5,57.8,'final-frontier/final-frontier'),2.5,2.5,origin=(0,0))
def academy_title_en(): return scale(U([set_text('STARFLEET',0,14,187,38.5,57.8,'final-frontier/final-frontier'),set_text('ACADEMY',0,212,354,38.5,57.8,'final-frontier/final-frontier')]),2.5,2.5,origin=(0,0))   # English game data
# lines of the loading picture (logo.gfx, 640 x 480) in the same font; scale 2.5 per point, origin centre of the picture
def loading_text():
    F='final-frontier/final-frontier'
    g=[set_text('WILLKOMMEN IN DER',0,242.6,397.6,95,105,F),set_text('RAUMFLOTTENAKADEMIE',0,145,496.6,116.6,134,F),set_text('SIMULATION WIRD GELADEN . . .',0,184.6,454,354,365,F)]
    return scale(translate(U(g),-320,-240),2.5,2.5,origin=(0,0))
def loading_text_en():
    F='final-frontier/final-frontier'
    g=[set_text('WELCOME TO',0,273,363,94.5,103,F),set_text('STARFLEET ACADEMY',0,147,490,110,130,F),set_text('LOADING SIMULATION . . .',0,200,436,352,365,F)]
    return scale(translate(U(g),-320,-240),2.5,2.5,origin=(0,0))
def objectives_text(): return scale(translate(set_text('RECEIVING MISSION OBJECTIVES FROM STARFLEET COMMAND ...',0,56.6,584,354,365,'final-frontier/final-frontier'),-320,-240),2.5,2.5,origin=(0,0))   # logo2.gfx (Mission 29)
def path(g):
    s=[]
    for p in (g.geoms if hasattr(g,'geoms') else [g]):
        if p.area<.3: continue
        for c in [p.exterior,*p.interiors]:
            c=c.simplify(.03);s.append('M'+'L'.join(f'{x:.2f} {y:.2f}' for x,y in list(c.coords)[:-1])+'Z')
    return ''.join(s)
def svg(body,bb,m=6):
    x,y,X,Y=bb;return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{x-m:.1f} {y-m:.1f} {X-x+2*m:.1f} {Y-y+2*m:.1f}">{body}</svg>\n'
NAMES='science engineering services communications communications_wave transporter transporter_outline weapons turbolift command pointer insignia book planet viewer log badge_plate badge_line'.split()
def fed_stars(png,crop):   # star positions from the game template (liblogo.gfx, 230 x 180): circles and four-pointed stars
    from PIL import Image
    from scipy.ndimage import label
    im=np.asarray(Image.open(png).convert('RGB').crop(tuple(map(int,crop.split(','))))).astype(float);k=1000/im.shape[1]
    v=im[...,:2].min(2);yy,xx=np.mgrid[:v.shape[0],:v.shape[1]];v=np.where(np.hypot((xx+.5)*k-502,(yy+.5)*k-355)<290,v,0)
    lab,cnt=label(v>75);st=[]
    for i in range(1,cnt+1):
        m=lab==i;w=v*m;t=w.sum();x,y=((xx+.5)*w).sum()/t*k-502,((yy+.5)*w).sum()/t*k-355;h=np.ptp(np.where(m)[1])+1
        if h<6: st.append(Point(x,y).buffer(min(9.5,2.2+1.05*math.sqrt(t/255)*k/2.4),quad_segs=6));continue
        r=h*k/2;e=r*.1;st.append(translate(poly(*[polar(r if a%90==0 else e*1.4,a) for a in range(0,360,45)]),x,y))
    return U(st)
def inc(shapes):           # outlines for Remaster/game/symbol_renderer.cpp: outer edges and holes in opposite directions, unit 1/32
    from shapely.geometry.polygon import orient
    o=['// Generated by Remaster/symbols/symbols.py --inc, do not edit by hand\n']
    for n,g in shapes:
        q=[]
        for p in (g.geoms if hasattr(g,'geoms') else [g]):
            if p.area<.3: continue
            for c in [orient(p).exterior,*orient(p).interiors]:
                l=list(c.simplify(.06).coords)[:-1];q.append(len(l));q+=[round(v*32) for xy in l for v in xy]
        o.append(f'const short k_{n}[] = {{{",".join(map(str,q))}}};\n')
    o.append('const Outline kOutlines[] = {'+', '.join('{"%s", k_%s, std::size(k_%s), %.2ff, %.2ff, %.2ff, %.2ff}'%(n,n,n,*g.bounds) for n,g in shapes)+'};\n')
    return ''.join(o)
if __name__=='__main__' and sys.argv[1]=='--inc':          # symbols.py --inc <target.inc>
    S=[(n,globals()[n]()) for n in 'science engineering services communications_wave weapons turbolift book planet constitution viewer log cross pointer pointer_plate badge_plate badge_line'.split()]
    f=scale(translate(figure(),0,-285),1/2.464,1/2.464,origin=(0,0))
    S+=[('figure',f)]
    S+=seal();S+=[('academy_title',academy_title()),('academy_title_en',academy_title_en()),('loading_text',loading_text()),('loading_text_en',loading_text_en()),('objectives_text',objectives_text())];S+=academy_patch()
    from emblems import emblems;S+=emblems()
    open(sys.argv[2],'w').write(inc(S))
elif __name__=='__main__':
    d=sys.argv[1]
    for n in NAMES:
        g=globals()[n]();open(f'{d}/{n}.svg','w').write(svg(f'<path fill="currentColor" fill-rule="evenodd" d="{path(g)}"/>',g.bounds));print(n,'%.0f %.0f %.0f %.0f'%g.bounds)
    # Federation logo after the game template (liblogo.gfx, 230 x 180): disc of stars, double ring, open laurel
    l,r=wreath();stars=fed_stars(sys.argv[2],sys.argv[3])
    body=f'''<defs><linearGradient id="m" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#8d8d8d"/><stop offset=".22" stop-color="#ececec"/><stop offset=".5" stop-color="#9a9a9a"/><stop offset=".75" stop-color="#5e5e5e"/><stop offset="1" stop-color="#a4a4a4"/></linearGradient><linearGradient id="b" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#d2d2d2"/><stop offset=".6" stop-color="#a6a6a6"/><stop offset="1" stop-color="#777"/></linearGradient><radialGradient id="s" cx=".62" cy=".45" r=".7"><stop offset="0" stop-color="#112e6e"/><stop offset=".7" stop-color="#0a2150"/><stop offset="1" stop-color="#071538"/></radialGradient></defs>
<path fill="url(#b)" fill-rule="evenodd" d="{path(l)}{path(r)}"/><circle r="336" fill="none" stroke="url(#m)" stroke-width="25"/><circle r="304" fill="url(#s)" stroke="#a9a9a9" stroke-width="8"/><path fill="#f2f4f8" d="{path(stars)}"/>'''
    open(f'{d}/federation.svg','w').write(svg(body,(-494,-350,494,440)))
    body=''.join(f'<path fill="{c}" fill-rule="evenodd" d="{path(g)}"/>' for (n,g),c in zip(seal(),('#05498f','#dfe3ea','#b9bdc6','#767a84','#d6d9e0','#dfe3ea')))
    open(f'{d}/federation_seal.svg','w').write(svg(body,(-205,-200,205,221)))
    body=''.join(f'<path fill="{PATCH[n]}" fill-rule="evenodd" d="{path(g)}"/>' for n,g in academy_patch())
    open(f'{d}/academy_patch.svg','w').write(svg(body,(-191,-173,200,173)))
