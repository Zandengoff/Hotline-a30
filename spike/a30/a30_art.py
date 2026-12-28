"""a30_art.py -- Miyoo A30 prompt art: the extra font characters the prompts use, and the title logo in English.

Adapted from upstream/hotline-psp/tools/psp_art.py (same character codes, same FONTS
table, same font()/icons()/logo()/sprite() API and metrics -- glyph cells stay as
high as the font, rows are appended below the original atlas like the PSP's).
Only the prompt bitmaps differ, for the A30's buttons (G3, A30-PORT-PLAN.md Phase 3):

    char  PSP glyph           A30 glyph
    \\1    Cross (x)           round badge with the letter A cut out   (A = menu confirm)
    \\2    Circle (o)          round badge with the letter B cut out   (B = menu back)
    \\3    Square              round badge with the letter X cut out
    \\4    Triangle            round badge with the letter Y cut out
    \\5    L shoulder          shoulder button reading L1
    \\6    R shoulder          shoulder button reading R1
    \\7    D-pad up arrow      D-pad up arrow (same generic pad+arrow bitmap)
    \\x08  D-pad down          same
    \\x0e  D-pad left          same
    \\x0f  stick (circle)      stick: dim ring with a bright cap (same generic bitmap)
    \\x10  D-pad cross         D-pad cross (same generic bitmap)
    \\x11  stick + up          stick with the bright arrow (same generic bitmap)
    \\x12  stick + down        same
    \\x13  stick + left        same

The prompt glyphs keep the menu-context names: Cross/A, Circle/B, Square/X,
Triangle/Y. a30_input.cpp reports face buttons in the AIM layout (physical
position: X up=Triangle, Y left=Square, A right=Circle, B down=Cross), and
spike/a30/controls.h swaps the pairs back for menus/talk/pause so A=Cross
(confirm) and B=Circle (back) there, while aiming uses physical directions.

usage (preview, 4x):  a30_art.py <gmx project> <out.png>      (needs numpy + PIL)
"""
try:
    import numpy as np
    from PIL import Image,ImageDraw
except ImportError:pass                                                   # the exporter only needs the character codes
CROSS,CIRCLE,SQUARE,TRIANGLE,L,R,UP,DOWN,LEFT,NUB,PAD,NUP,NDOWN,NLEFT='\1\2\3\4\5\6\7\x08\x0e\x0f\x10\x11\x12\x13'     # character codes the game's text never uses
FONTS={'fntScore':(13,11,15,1),'fntScoreUpdate':(13,11,15,1),'fntMenu':(17,15,20,1)}                              # round button size, shoulder button height, bottom row, gap

# ---- face buttons: round badge, letter cut out (transparent), like the PSP shapes were cut out of their discs.
# Small set: 5x7 for the 13 px buttons (fntScore, fntScoreUpdate). Large set: 7x9 for the 17 px buttons (fntMenu).
LET_S={
    CROSS:    ['.###.','#...#','#...#','#####','#...#','#...#','#...#'],       # A  (Cross: A in menus; down aim is physically B on A30)
    CIRCLE:   ['####.','#...#','#...#','####.','#...#','#...#','####.'],       # B  (Circle: B in menus)
    SQUARE:   ['#...#','#...#','.#.#.','..#..','.#.#.','#...#','#...#'],       # X
    TRIANGLE: ['#...#','#...#','.#.#.','..#..','..#..','..#..','..#..'],       # Y
}
LET_L={
    CROSS:    ['..###..','..#.#..','.#...#.','.#...#.','#.....#','#######','#.....#','#.....#','#.....#'],   # A
    CIRCLE:   ['######.','#.....#','#.....#','#.....#','######.','#.....#','#.....#','#.....#','######.'],   # B
    SQUARE:   ['#.....#','#.....#','.#...#.','..#.#..','...#...','..#.#..','.#...#.','#.....#','#.....#'],   # X
    TRIANGLE: ['#.....#','#.....#','.#...#.','..#.#..','...#...','...#...','...#...','...#...','...#...'],   # Y
}
L_PIX=['#....','#....','#....','#....','#####']      # 5x5 'L' and '1' for the shoulder buttons (scaled to the shoulder height like the PSP's L/R)
R_PIX=['####.','#...#','####.','#..#.','#...#']
ONE  =['.#.','##.','.#.','.#.','###']

def badge(n,kind):
    """A round button n x n with the letter for this face button cut out (alpha 0)."""
    a=np.zeros((n,n),bool);c=(n-1)/2;y,x=np.mgrid[:n,:n];a[(x-c)**2+(y-c)**2<=(n/2)**2-.3]=1
    g=np.array([[c=='#' for c in r] for r in (LET_L if n>=16 else LET_S)[kind]])
    lh,lw=g.shape;oy=(n-lh)//2;ox=(n-lw)//2
    a[oy:oy+lh,ox:ox+lw]&=~g
    return a

def shoulder(h,k):
    """Rounded-top shoulder button, h tall, reading L1 or R1 (white body, text cut out)."""
    g=np.zeros((5,9),bool);g[:,:5]=np.array([[c=='#' for c in r] for r in (L_PIX if k==L else R_PIX)]);g[:,6:]=np.array([[c=='#' for c in r] for r in ONE])
    m=h-5;ys=(np.arange(m)*5/m).astype(int);g=g[ys]
    if h>=13:g=np.repeat(g,2,1)                                                                          # the bigger font doubles the 5x5 letters (as the PSP's shoulder did)
    w=g.shape[1]+8;a=np.ones((h,w),bool);o=(h-m)//2;a[o:o+m,4:4+g.shape[1]]&=~g
    cut=3 if h<13 else 4                                                                                 # outer top corner is round
    for i in range(cut):
        n=cut-i
        if k==L:a[i,:n]=0
        else:a[i,w-n:]=0
    a[0,-1 if k==L else 0]=a[-1,0]=a[-1,-1]=0
    return a

# ---- generic D-pad and stick icons (not PSP-specific: a dim plus-shaped pad or round stick with the bright pressed direction)
def cross(n,k):
    t=n//3|1;s=(n-t)//2;y,x=np.mgrid[:n,:n];v=(x>=s)&(x<s+t);h=(y>=s)&(y<s+t);a=np.where(v|h,95,0).astype(np.uint8)       # the whole pad is dim, the pressed direction is a bright arrow
    if k==PAD:return np.where(a>0,255,0).astype(np.uint8)
    c=n//2;b=np.zeros((n,n),bool)                                                                         # the arrow: a head a little wider than the arm, and a short shaft
    for i in range(s+1):b[i,c-i:c+i+1]=1
    b[s+1:c+2,c-t//4:c+t//4+1]=1
    a[{UP:b,DOWN:b[::-1],LEFT:b.T}[k]]=255;return a

def nub(n,k):
    c=(n-1)/2;y,x=np.mgrid[:n,:n];d=(x-c)**2+(y-c)**2;a=np.where(d<=(n/2)**2-.3,95,0).astype(np.uint8)                  # the stick: a dim round with a bright cap; pushed: with the arrow of the D-pad
    if k==NUB:a[d<=(n/2-2.6)**2]=255;return a
    return np.maximum(a,np.where(cross(n,{NUP:UP,NDOWN:DOWN,NLEFT:LEFT}[k])==255,255,0).astype(np.uint8))

def icons(font):
    n,h,bottom,gap=FONTS[font]
    for k in(CROSS,CIRCLE,SQUARE,TRIANGLE):yield k,badge(n,k),bottom-n
    for k in(L,R):yield k,shoulder(h,k),bottom-h-(n-h)//2
    for k in(UP,DOWN,LEFT,PAD):yield k,cross(n,k),bottom-n
    for k in(NUB,NUP,NDOWN,NLEFT):yield k,nub(n,k),bottom-n

def font(name,a,glyphs):
    """a: RGBA atlas, glyphs: list of (character,x,y,w,h,shift,offset). Adds rows of buttons below the atlas; glyphs stay as high as the font, so no text moves."""
    if name not in FONTS:return a,glyphs
    H=max(g[4] for g in glyphs);W=a.shape[1];bg=np.zeros((H+2,W,4),np.uint8);bg[...,:3]=a[0,0,:3];out=list(glyphs);rows=[];x=W
    for k,m,top in icons(name):
        h,w=m.shape;assert top>=0 and top+h<=H and w+4<W,(name,ord(k),top,h,H)
        if x+w>=W:rows.append(bg.copy());x=2                                                     # the next row
        row=rows[-1];row[1+top:1+top+h,x:x+w,3]=m if m.dtype==np.uint8 else m*255;row[1+top:1+top+h,x:x+w,:3]=255;out.append((ord(k),x,a.shape[0]+(len(rows)-1)*(H+2)+1,w,H,w+2,1));x+=w+2
    return np.concatenate([a]+rows),out
# ---- the logo: HOTLINE MIAMI in the shapes of the Russian one: thin stems (9), heavy horizontals (14), slanted feet reaching down
def logo(w=400,h=78):
    S=8;im=Image.new('L',(w*S,h*S));d=ImageDraw.Draw(im);T,B,s,b=13,62,9,14
    P=lambda p,c=255:d.polygon([(x*S,y*S) for x,y in p],fill=c);Q=lambda x0,y0,x1,y1:P([(x0,y0),(x1,y0),(x1,y1),(x0,y1)])
    def H(x,w):Q(x,T,x+s,B);Q(x+w-s,T,x+w,B);Q(x,30,x+w,43)
    def O(x,w):d.ellipse([x*S,(T-1)*S,(x+w)*S,(B+1)*S],fill=255);d.ellipse([(x+s)*S,(T+12)*S,(x+w-s)*S,(B-12)*S],fill=0)
    def Tt(x,w):c=x+w/2;Q(x,T,x+w,T+b);P([(c-s/2,T),(c+s/2,T),(c+s/2,77),(c-s/2,73)])
    def Ll(x,w):Q(x,T,x+s,B);Q(x,B-b,x+w,B)
    def I(x,w):Q(x,T,x+w,B)
    def N(x,w):Q(x,T,x+s,B);Q(x+w-s,T,x+w,B);P([(x,T),(x+s+1,T),(x+w,B),(x+w-s-1,B)])
    def E(x,w):Q(x,T,x+s,B);Q(x,T,x+w,T+12);Q(x,31,x+w-3,43);Q(x,B-12,x+w,B)
    def M(x,w,feet=(0,0,0,0)):
        c=x+w/2;f=feet;P([(x,T),(x+s,T),(x+s,B+f[1]),(x,B+f[0])]);P([(x+w-s,T),(x+w,T),(x+w,B+f[3]),(x+w-s,B+f[2])]);P([(x,T),(x+s+2,T),(c,36),(x+w-s-2,T),(x+w,T),(c+4,54),(c-4,54)])
    def A(x,w):
        P([(x+w/2-8,T),(x+w/2+8,T),(x+w,B),(x+w-s-.5,B),(x+w-s-2.5,52),(x+s+2.5,52),(x+s+.5,B),(x,B)]);c=x+w/2;P([(c-1,T+13),(c+1,T+13),(c+4,41),(c-4,41)],0)
    x=24
    for f,w_,g in((H,30,3),(O,31,2),(Tt,28,2),(Ll,23,3),(I,s+1,3),(N,31,3),(E,24,16),(M,39,3),(I,s+1,2),(A,34,2),(lambda x,w:M(x,w,(15,11,8,4)),39,3),(I,s+1,0)):f(x,w_);x+=w_+g
    a=np.array(im.resize((w,h),Image.BOX))>127;o=np.zeros((h,w,4),np.uint8);o[a]=255;return o
def sprite(name,frames):
    """the title: big letters in frame 0 (and 3); the small text of frames 1 and 2 said the same in Russian and English"""
    if name!='sprTitle':return frames
    h,w=frames[0].shape[:2];e=np.zeros_like(frames[0]);l=logo(w,h);return[l,e,e.copy(),l.copy()][:len(frames)]

# ---- preview: every glyph at 8x (two rows) plus sample phrases at 4x, for eyeballing by the coordinator
_PHRASES={'fntScore':[
    'PRESS '+CROSS+CIRCLE+SQUARE+TRIANGLE,
    L+' '+R+'  '+UP+DOWN+LEFT+'  '+PAD,
    NUB+PAD+NUP+NDOWN+NLEFT,
    'TAP '+L+' TO TAKE WEAPON',
    R+' OR '+DOWN+' FOR GROUND KILLS',
    CROSS+' TO RESTART!',
    'HOLD '+L+' TO LOOK',
    CROSS+' AIM ASSIST ON    '+CIRCLE+' BACK'],
  'fntMenu':[
    'PRESS '+CROSS+CIRCLE+SQUARE+TRIANGLE,
    L+' '+R+'  '+UP+DOWN+LEFT,
    NUB+PAD+NUP+NDOWN+NLEFT,
    'TAP '+L+' TO TAKE',
    'WEAPON   '+R+' OR '+DOWN,
    CROSS+' TO RESTART!',
    'HOLD '+L+' TO LOOK',
    CROSS+' AIM ASSIST ON',
    CIRCLE+' BACK']}
def _paste(im,a,m,t,x,y,sc):
    for c in t:
        if ord(c) not in m:continue
        _,gx,gy,gw,gh,sh,of=m[ord(c)];b=Image.fromarray(a[gy:gy+gh,gx:gx+gw]);b=b.resize((gw*sc,gh*sc),0);im.paste(b,(x+of*sc,y),b);x+=sh*sc
    return x
def preview(gmx,out):
    im=Image.new("RGB",(1200,4200),(36,36,56));y=8
    q=Image.fromarray(logo()).resize((720,140),Image.BOX);im.paste(q,(240,y),q);y+=150
    for n in FONTS:
        import xml.etree.ElementTree as E
        r=E.parse(f'{gmx}/fonts/{n}.font.gmx').getroot();a0=np.array(Image.open(f'{gmx}/fonts/'+r.findtext('image')).convert('RGBA'));g0=[tuple(int(x.get(k)) for k in('character','x','y','w','h','shift','offset')) for x in r.iter('glyph')]
        a,g=font(n,a0,g0);m={x[0]:x for x in g}
        for row in ((CROSS,CIRCLE,SQUARE,TRIANGLE,L,R),(UP,DOWN,LEFT,NUB,PAD,NUP,NDOWN,NLEFT)):
            _paste(im,a,m,row,8,y,8);y+=(m[ord(row[0])][4]*8)+8
        y+=8
        for t in _PHRASES.get(n,_PHRASES['fntScore']):
            _paste(im,a,m,t,8,y,4);y+=m[ord(CROSS)][4]*4+10
        y+=18
    im=im.crop((0,0,1200,y));im.save(out)
    return out
if __name__=='__main__':
    import sys
    gmx,out=sys.argv[1],sys.argv[2];preview(gmx,out);print('wrote',out)
