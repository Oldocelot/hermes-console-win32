/* ============================================================================
 * avatar_cast.h — six original signal-crew characters for the Hermes avatar rig.
 * Independently designed for this project (see docs/AVATARS.md). Pure Win32
 * GDI vector drawing, C99, unity-build friendly
 * (all static). Owned by the avatar-cast agent. Include after <windows.h>.
 * ==========================================================================*/
#ifndef HERMES_AVATAR_CAST_H
#define HERMES_AVATAR_CAST_H

/* ---- avatar contract (fixed, do not alter) ---- */
#ifndef HERMES_AVATAR_CONTRACT
#define HERMES_AVATAR_CONTRACT
typedef enum {
    AVX_SLEEP,
    AVX_IDLE,
    AVX_THINK,
    AVX_TALK,
    AVX_HAPPY,
    AVX_ERROR,
    AVX_SAD,
    AVX_LAUGH,
    AVX_SURPRISED,
    AVX_ANGRY
} AvatarExpression;
typedef struct {
    float blink;        /* 0 = eyes open .. 1 = closed          */
    float mouth;        /* 0 = closed .. 1 = wide open (flap)    */
    float browRaise;    /* -1 = angry knit .. +1 = raised        */
    float pupilX;       /* -1 .. 1 look left/right               */
    float pupilY;       /* -1 .. 1 look up/down                  */
    int   expression;   /* AvatarExpression                      */
    unsigned frame;     /* animation clock                       */
} AvatarPose;
typedef struct {
    const char *name;   /* original character name               */
    const char *role;   /* one-line archetype                    */
    COLORREF skin, hair, accent, eye;
    void (*draw)(HDC dc, RECT rc, const AvatarPose *pose);
} AvatarDef;
#define AVATAR_COUNT 6
#endif /* HERMES_AVATAR_CONTRACT */

/* ========================================================================
 * Low-level GDI primitives — create, select, draw, restore, delete.
 * ======================================================================*/
static void av_fill_ellipse(HDC dc, int l, int t, int r, int b,
                            COLORREF fill, COLORREF line, int lw)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN   pn = CreatePen(PS_SOLID, lw, line);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pn);
    Ellipse(dc, l, t, r, b);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pn);
}

static void av_fill_rect(HDC dc, int l, int t, int r, int b, COLORREF fill)
{
    RECT rr; HBRUSH br = CreateSolidBrush(fill);
    rr.left = l; rr.top = t; rr.right = r; rr.bottom = b;
    FillRect(dc, &rr, br);
    DeleteObject(br);
}

static void av_fill_rrect(HDC dc, int l, int t, int r, int b, int rad,
                          COLORREF fill, COLORREF line, int lw)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN   pn = CreatePen(PS_SOLID, lw, line);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pn);
    RoundRect(dc, l, t, r, b, rad, rad);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pn);
}

static void av_fill_poly(HDC dc, const POINT *pts, int n,
                         COLORREF fill, COLORREF line, int lw)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN   pn = CreatePen(PS_SOLID, lw, line);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pn);
    Polygon(dc, pts, n);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pn);
}

static void av_line(HDC dc, int x1, int y1, int x2, int y2, COLORREF c, int w)
{
    HPEN pn = CreatePen(PS_SOLID, w, c);
    HGDIOBJ op = SelectObject(dc, pn);
    MoveToEx(dc, x1, y1, NULL);
    LineTo(dc, x2, y2);
    SelectObject(dc, op);
    DeleteObject(pn);
}

/* Shallow parabola through (x1,ymid-d)..(mid,ymid+d)..(x2,ymid-d).
 * d > 0 bows downward (smile), d < 0 bows upward (frown/crescent). */
static void av_curve(HDC dc, int x1, int x2, int ymid, int d, COLORREF c, int w)
{
    POINT p[5];
    int i, span = x2 - x1;
    HPEN pn = CreatePen(PS_SOLID, w, c);
    HGDIOBJ op = SelectObject(dc, pn);
    for (i = 0; i < 5; i++) {
        float t = (float)i / 4.0f;        /* 0..1 */
        float u = 2.0f * t - 1.0f;        /* -1..1 */
        p[i].x = x1 + (int)(span * t);
        p[i].y = ymid + d - (int)((float)(2 * d) * u * u);
    }
    Polyline(dc, p, 5);
    SelectObject(dc, op);
    DeleteObject(pn);
}

/* ========================================================================
 * Shared rig: eye + mouth. All characters lean on these two.
 * ======================================================================*/

/* Draws one eye: white base, iris, pupil (offset by pupilX/Y), upper lid
 * that covers 'blink' fraction (lid = character skin/helmet color), and a
 * brow line tilted by browRaise. innerDir = +1 when the inner corner of
 * the eye is toward +x (i.e. the viewer-left eye), -1 for the other side.
 * browExtra adds a per-character asymmetric bias. */
static void av_eye(HDC dc, int cx, int cy, int w, int h, const AvatarPose *pose,
                   COLORREF iris, COLORREF lid, COLORREF browCol,
                   int innerDir, float browExtra)
{
    float blink = pose->blink;
    float brow  = pose->browRaise + browExtra;
    int   lw    = (h > 22) ? 2 : 1;

    if (pose->expression == AVX_ERROR) {          /* wide-eyed alarm */
        blink = 0.0f; brow = -1.0f; h += h / 4;
    } else if (pose->expression == AVX_SURPRISED) { /* wide-eyed surprised */
        blink = 0.0f; brow = 1.0f; h += h / 4;
    } else if (pose->expression == AVX_ANGRY) {     /* tight sharp scowl */
        if (blink < 0.2f) blink = 0.2f;
        brow = -1.0f;
    } else if (pose->expression == AVX_SAD) {       /* droopy eyes */
        if (blink < 0.25f) blink = 0.25f;
        brow = -0.6f;
    } else if (pose->expression == AVX_LAUGH) {     /* curved squint */
        if (blink < 0.45f) blink = 0.45f;
        brow = 0.8f;
    }

    if (pose->expression == AVX_SLEEP) blink = 1.0f;
    if (brow >  1.0f) brow =  1.0f;
    if (brow < -1.0f) brow = -1.0f;

    /* base + iris + pupil */
    av_fill_ellipse(dc, cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2,
                    RGB(245, 245, 245), RGB(30, 30, 30), 1);
    if (blink < 0.95f) {
        int px = cx + (int)(pose->pupilX * (float)w * 0.25f);
        int py = cy + (int)(pose->pupilY * (float)h * 0.25f);
        int ir = (w * 3) / 10; if (ir < 2) ir = 2;
        if (pose->expression == AVX_SURPRISED) {
            ir = (w * 4) / 10;                     /* enlarged pupil/iris for SURPRISED */
        }
        int pr = ir / 2;       if (pr < 1) pr = 1;
        av_fill_ellipse(dc, px - ir, py - ir, px + ir, py + ir, iris, iris, 1);
        av_fill_ellipse(dc, px - pr, py - pr, px + pr, py + pr,
                        RGB(15, 15, 15), RGB(15, 15, 15), 1);
    }
    /* upper lid slides down over the eye */
    if (blink > 0.02f) {
        int cover = (int)(blink * (float)(h + 2));
        av_fill_rect(dc, cx - w / 2 - 1, cy - h / 2 - 1,
                     cx + w / 2 + 1, cy - h / 2 - 1 + cover, lid);
        av_line(dc, cx - w / 2, cy - h / 2 - 1 + cover,
                cx + w / 2, cy - h / 2 - 1 + cover, RGB(30, 30, 30), 1);
    }
    /* brow: raises with brow>0; inner end dives when brow<0 (angry knit) or rises for SAD */
    {
        int by = cy - h / 2 - (h * 2) / 5 - (int)(brow * (float)h * 0.30f);
        int inY = by;
        if (pose->expression == AVX_SAD) {
            inY = by - (int)(0.45f * (float)h);     /* inner brows raised up for SAD */
        } else if (brow < 0.0f) {
            inY = by + (int)(-brow * (float)h * 0.55f); /* sharp V-shaped knit */
        }
        int outX = cx - innerDir * (w / 2);
        int inX  = cx + innerDir * (w / 2);
        av_line(dc, outX, by, inX, inY, browCol, lw);
    }
}

/* Shared mouth: closed line / talking flap ellipse / happy smile / error 'o'. */
static void av_mouth(HDC dc, int cx, int cy, int w, const AvatarPose *pose,
                     COLORREF lip, COLORREF cavity)
{
    if (pose->expression == AVX_ERROR || pose->expression == AVX_SURPRISED) {          /* open 'O' mouth */
        int r = (pose->expression == AVX_SURPRISED) ? (w * 3) / 8 : w / 5;
        if (r < 3) r = 3;
        av_fill_ellipse(dc, cx - r, cy - r, cx + r, cy + r, cavity, lip, 1);
        return;
    }
    if (pose->expression == AVX_LAUGH) {                         /* wide mouth open with bounce animation */
        int mh = (int)(pose->mouth * (float)w * 0.75f); if (mh < 6) mh = 6;
        av_fill_ellipse(dc, cx - w / 2, cy - mh / 4, cx + w / 2, cy + (mh * 3) / 4, cavity, lip, 2);
        /* upper teeth line for laugh */
        av_line(dc, cx - w / 3, cy, cx + w / 3, cy, RGB(245, 245, 240), 2);
        return;
    }
    if (pose->expression == AVX_SAD || pose->mouth < -0.1f) {    /* mouth curved down for SAD */
        av_curve(dc, cx - w / 2, cx + w / 2, cy + 2, -(w / 4 + 1), lip, 2);
        return;
    }
    if (pose->expression == AVX_ANGRY) {                         /* clenched teeth / thin line mouth */
        av_line(dc, cx - w / 2, cy, cx + w / 2, cy, lip, 2);
        av_line(dc, cx - w / 3, cy - 2, cx + w / 3, cy - 2, RGB(220, 220, 220), 1);
        av_line(dc, cx - w / 3, cy + 2, cx + w / 3, cy + 2, RGB(220, 220, 220), 1);
        return;
    }
    if (pose->mouth > 0.08f) {                    /* talk flap */
        int mh = (int)(pose->mouth * (float)w * 0.60f); if (mh < 3) mh = 3;
        av_fill_ellipse(dc, cx - w / 2, cy - mh / 2, cx + w / 2, cy + mh / 2,
                        cavity, lip, 1);
        return;
    }
    if (pose->expression == AVX_HAPPY) {          /* upward smile */
        av_curve(dc, cx - w / 2, cx + w / 2, cy, w / 5 + 1, lip, 2);
        return;
    }
    av_line(dc, cx - w / 2, cy, cx + w / 2, cy, lip, 2);
}

/* ========================================================================
 * Original Signal Crew. Each silhouette uses a distinct construction language:
 * faceted mask, halo synth, botanical archivist, industrial mechanic, courier
 * shell, and circular terminal familiar. No external art assets are used.
 * ======================================================================*/

/* 1. VANTA — SIGNAL WARDEN: faceted obsidian mask and waveform visor. */
static void av_draw_vanta(HDC dc, RECT rc, const AvatarPose *pose)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    int s = (w < h) ? w : h, cx = rc.left + w / 2;
    int cy = rc.top + (h * 43) / 100, r = (s * 28) / 100;
    int sy = rc.top + (h * 78) / 100, i;
    COLORREF shell = RGB(24, 34, 32), edge = RGB(45, 85, 65);
    COLORREF glow = (pose->expression == AVX_ERROR) ? RGB(255,64,64) : RGB(57,255,136);
    POINT p[6];

    /* Angular mantle with a narrow luminous center seam. */
    p[0].x=cx-s*46/100; p[0].y=rc.bottom;
    p[1].x=cx-s*34/100; p[1].y=sy;
    p[2].x=cx-s*10/100; p[2].y=sy-s/18;
    p[3].x=cx+s*10/100; p[3].y=sy-s/18;
    p[4].x=cx+s*34/100; p[4].y=sy;
    p[5].x=cx+s*46/100; p[5].y=rc.bottom;
    av_fill_poly(dc,p,6,RGB(13,27,21),edge,2);
    av_line(dc,cx,sy-s/20,cx,rc.bottom,glow,2);

    /* Receiver fins and six-sided mask. */
    p[0].x=cx-r-r/3; p[0].y=cy-r/2; p[1].x=cx-r-r/2; p[1].y=cy-r;
    p[2].x=cx-r; p[2].y=cy-r*3/4; av_fill_poly(dc,p,3,edge,glow,1);
    p[0].x=cx+r+r/3; p[0].y=cy-r/2; p[1].x=cx+r+r/2; p[1].y=cy-r;
    p[2].x=cx+r; p[2].y=cy-r*3/4; av_fill_poly(dc,p,3,edge,glow,1);
    p[0].x=cx-r; p[0].y=cy-r*3/4; p[1].x=cx-r*4/5; p[1].y=cy+r*4/5;
    p[2].x=cx; p[2].y=cy+r*6/5; p[3].x=cx+r*4/5; p[3].y=cy+r*4/5;
    p[4].x=cx+r; p[4].y=cy-r*3/4; p[5].x=cx; p[5].y=cy-r*6/5;
    av_fill_poly(dc,p,6,shell,edge,2);
    av_line(dc,cx,cy-r*6/5,cx,cy+r*6/5,RGB(34,58,48),1);

    /* Phosphor waveform conveys gaze and speech without human facial features. */
    av_fill_rrect(dc,cx-r*4/5,cy-r/3,cx+r*4/5,cy+r/4,r/5,RGB(3,18,11),edge,2);
    for(i=0;i<7;i++) {
        int x1=cx-r*3/4+i*(r*3/2)/7, x2=cx-r*3/4+(i+1)*(r*3/2)/7;
        int amp=(i==3)?r/5:((i&1)?r/10:-r/10);
        if(pose->expression==AVX_TALK) amp += (int)(pose->mouth*r/5);
        av_line(dc,x1,cy,x2,cy+amp,glow,(pose->expression==AVX_ERROR)?2:1);
    }
    if(pose->expression==AVX_HAPPY)
        av_fill_ellipse(dc,cx-r/10,cy+r/2,cx+r/10,cy+r*7/10,glow,glow,1);
}

/* 2. IONA — RELAY ORACLE: porcelain synth with detached orbiting halo nodes. */
static void av_draw_iona(HDC dc, RECT rc, const AvatarPose *pose)
{
    int w=rc.right-rc.left,h=rc.bottom-rc.top,s=(w<h)?w:h;
    int cx=rc.left+w/2,cy=rc.top+h*44/100,r=s*25/100,sy=rc.top+h*79/100;
    int phase=(int)(pose->frame%48u), shift=(phase<24?phase:48-phase)/6;
    COLORREF porcelain=RGB(205,225,218), silver=RGB(115,135,132);
    COLORREF cyan=RGB(55,205,190), amber=RGB(255,176,32), node;
    POINT p[4];
    node=(pose->expression==AVX_THINK)?amber:cyan;

    /* Split relay collar and long neck conductor. */
    p[0].x=cx-s*40/100;p[0].y=rc.bottom;p[1].x=cx-s*25/100;p[1].y=sy;
    p[2].x=cx-s/20;p[2].y=sy+s/10;p[3].x=cx-s/12;p[3].y=rc.bottom;
    av_fill_poly(dc,p,4,RGB(30,52,48),silver,2);
    p[0].x=cx+s*40/100;p[0].y=rc.bottom;p[1].x=cx+s*25/100;p[1].y=sy;
    p[2].x=cx+s/20;p[2].y=sy+s/10;p[3].x=cx+s/12;p[3].y=rc.bottom;
    av_fill_poly(dc,p,4,RGB(30,52,48),silver,2);
    av_fill_rect(dc,cx-r/5,cy+r,cx+r/5,sy,porcelain);

    /* Detached halo: three nodes never touch the head. */
    av_curve(dc,cx-r*6/5,cx+r*6/5,cy-r*11/10,-r/5,cyan,1);
    av_fill_ellipse(dc,cx-r-shift-4,cy-r*6/5-4,cx-r-shift+4,cy-r*6/5+4,node,node,1);
    av_fill_ellipse(dc,cx-4,cy-r*7/5-4,cx+4,cy-r*7/5+4,node,node,1);
    av_fill_ellipse(dc,cx+r+shift-4,cy-r*6/5-4,cx+r+shift+4,cy-r*6/5+4,node,node,1);

    av_fill_ellipse(dc,cx-r,cy-r,cx+r,cy+r*6/5,porcelain,silver,2);
    /* Asymmetric metallic forelock with an unmistakably synthetic seam. */
    p[0].x=cx-r;p[0].y=cy-r/2;p[1].x=cx-r*2/5;p[1].y=cy-r;
    p[2].x=cx+r/5;p[2].y=cy-r*5/4;p[3].x=cx-r/8;p[3].y=cy+r/8;
    av_fill_poly(dc,p,4,silver,RGB(75,95,92),1);
    av_line(dc,cx+r*3/5,cy-r*3/4,cx+r*3/5,cy+r*3/4,cyan,1);
    av_eye(dc,cx-r*2/5,cy,r/2,r*2/5,pose,cyan,porcelain,silver,+1,0.1f);
    av_eye(dc,cx+r*2/5,cy,r/2,r*2/5,pose,cyan,porcelain,silver,-1,0.1f);
    av_mouth(dc,cx,cy+r*7/10,r/2,pose,RGB(70,105,98),RGB(20,45,40));
    av_fill_rect(dc,cx-r*3/4,cy+r/2,cx-r*3/4+2,cy+r/2+2,cyan);
    av_fill_rect(dc,cx+r*3/4-2,cy+r/3,cx+r*3/4,cy+r/3+2,cyan);
}

/* 3. MOSS — ARCHIVE TENDER: botanical synth with round data lenses. */
static void av_draw_moss(HDC dc, RECT rc, const AvatarPose *pose)
{
    int w=rc.right-rc.left,h=rc.bottom-rc.top,s=(w<h)?w:h;
    int cx=rc.left+w/2,cy=rc.top+h*45/100,r=s*25/100,sy=rc.top+h*78/100;
    COLORREF sage=RGB(125,165,120),dark=RGB(55,82,58),amber=RGB(230,165,55);
    POINT p[5];
    /* Layered archive collar resembles stacked index cards, not clothing. */
    av_fill_rrect(dc,cx-s*40/100,sy,cx+s*40/100,rc.bottom+s/12,s/10,
                  RGB(72,55,38),RGB(120,92,58),2);
    av_fill_rect(dc,cx-s*32/100,sy+s/12,cx+s*32/100,sy+s/8,amber);
    av_fill_rect(dc,cx-r/4,cy+r,cx+r/4,sy,sage);
    av_fill_ellipse(dc,cx-r,cy-r,cx+r,cy+r*6/5,sage,dark,2);

    /* Copper stalk and two geometric leaf receivers. */
    av_line(dc,cx,cy-r,cx,cy-r*7/5,RGB(160,100,45),3);
    p[0].x=cx;p[0].y=cy-r*6/5;p[1].x=cx-r*3/5;p[1].y=cy-r*8/5;
    p[2].x=cx-r/8;p[2].y=cy-r*9/5;p[3].x=cx+r/8;p[3].y=cy-r*7/5;
    av_fill_poly(dc,p,4,RGB(70,150,80),dark,1);
    p[0].x=cx;p[0].y=cy-r*7/5;p[1].x=cx+r*3/5;p[1].y=cy-r*8/5;
    p[2].x=cx+r/5;p[2].y=cy-r*19/10;p[3].x=cx-r/12;p[3].y=cy-r*8/5;
    av_fill_poly(dc,p,4,RGB(90,180,95),dark,1);

    /* Amber circular data lenses and bridge. */
    av_fill_ellipse(dc,cx-r*4/5,cy-r/3,cx-r/10,cy+r*2/5,RGB(22,35,25),amber,3);
    av_fill_ellipse(dc,cx+r/10,cy-r/3,cx+r*4/5,cy+r*2/5,RGB(22,35,25),amber,3);
    av_line(dc,cx-r/10,cy,cx+r/10,cy,amber,2);
    av_eye(dc,cx-r*9/20,cy,r*2/5,r/3,pose,RGB(120,235,130),RGB(22,35,25),dark,+1,0.2f);
    av_eye(dc,cx+r*9/20,cy,r*2/5,r/3,pose,RGB(120,235,130),RGB(22,35,25),dark,-1,0.2f);
    av_mouth(dc,cx,cy+r*3/4,r*3/5,pose,dark,RGB(35,55,38));
    if(pose->expression==AVX_HAPPY) {
        int gy=cy-r*21/10;
        av_line(dc,cx+r,gy,cx+r,gy-r/3,RGB(57,255,136),2);
        av_fill_ellipse(dc,cx+r-4,gy-r/3-4,cx+r+4,gy-r/3+4,RGB(57,255,136),dark,1);
    }
}

/* 4. RIVET — HULL MECHANIC: segmented work shell, optics and jaw meter. */
static void av_draw_rivet(HDC dc, RECT rc, const AvatarPose *pose)
{
    int w=rc.right-rc.left,h=rc.bottom-rc.top,s=(w<h)?w:h;
    int cx=rc.left+w/2,cy=rc.top+h*44/100,r=s*26/100,sy=rc.top+h*78/100,i;
    COLORREF skin=RGB(126,84,68),orange=RGB(225,115,35),steel=RGB(70,82,86),cyan=RGB(65,225,220);
    POINT p[5];
    av_fill_rrect(dc,cx-s*42/100,sy,cx+s*42/100,rc.bottom+s/10,s/8,
                  RGB(42,54,58),steel,2);
    /* Asymmetric utility collar. */
    av_fill_rrect(dc,cx-s*38/100,sy-s/16,cx-s/8,sy+s/8,s/12,orange,steel,2);
    av_fill_rect(dc,cx-r/4,cy+r,cx+r/4,sy,skin);
    av_fill_ellipse(dc,cx-r,cy-r,cx+r,cy+r*6/5,skin,steel,2);

    /* Segmented cap: flat industrial panels and a rear cable socket. */
    p[0].x=cx-r;p[0].y=cy-r/2;p[1].x=cx-r*3/4;p[1].y=cy-r;
    p[2].x=cx-r/5;p[2].y=cy-r*6/5;p[3].x=cx+r*4/5;p[3].y=cy-r;
    p[4].x=cx+r;p[4].y=cy-r/3; av_fill_poly(dc,p,5,orange,RGB(130,65,25),2);
    av_line(dc,cx-r/5,cy-r*6/5,cx,cy-r/3,RGB(130,65,25),2);
    av_fill_rect(dc,cx+r,cy-r*3/5,cx+r*6/5,cy-r/4,steel);

    /* Flip-up rectangular optics. */
    av_fill_rrect(dc,cx-r*9/10,cy-r/3,cx-r/10,cy+r/4,r/8,RGB(10,35,38),cyan,2);
    av_fill_rrect(dc,cx+r/10,cy-r/3,cx+r*9/10,cy+r/4,r/8,RGB(10,35,38),cyan,2);
    av_line(dc,cx-r/10,cy-r/20,cx+r/10,cy-r/20,cyan,2);
    av_eye(dc,cx-r/2,cy-r/20,r*2/5,r/3,pose,cyan,RGB(10,35,38),steel,+1,-0.1f);
    av_eye(dc,cx+r/2,cy-r/20,r*2/5,r/3,pose,cyan,RGB(10,35,38),steel,-1,-0.1f);

    /* Steel jaw brace with five audio-meter slots. */
    av_fill_rrect(dc,cx-r*3/4,cy+r/2,cx+r*3/4,cy+r*11/10,r/5,steel,RGB(35,45,48),2);
    for(i=0;i<5;i++) {
        int lit=(pose->expression==AVX_TALK && pose->mouth>(float)i/5.0f);
        av_fill_rect(dc,cx-r/2+i*r/4,cy+r*3/4,cx-r/2+i*r/4+r/10,
                     cy+r*9/10,lit?cyan:RGB(25,42,44));
    }
}

/* 5. PULSE — GRID COURIER: signal crest, cheek traces and split collar. */
static void av_draw_pulse(HDC dc, RECT rc, const AvatarPose *pose)
{
    int w=rc.right-rc.left,h=rc.bottom-rc.top,s=(w<h)?w:h;
    int cx=rc.left+w/2,cy=rc.top+h*45/100,r=s*25/100,sy=rc.top+h*78/100,i;
    COLORREF violet=RGB(122,92,155),cyan=RGB(45,210,220),mag=RGB(235,65,150);
    POINT p[6];
    /* Split high collar with center gap. */
    p[0].x=cx-s*44/100;p[0].y=rc.bottom;p[1].x=cx-s*28/100;p[1].y=sy-s/8;
    p[2].x=cx-s/16;p[2].y=sy+s/12;p[3].x=cx-s/10;p[3].y=rc.bottom;
    av_fill_poly(dc,p,4,RGB(48,30,68),mag,2);
    p[0].x=cx+s*44/100;p[0].y=rc.bottom;p[1].x=cx+s*28/100;p[1].y=sy-s/8;
    p[2].x=cx+s/16;p[2].y=sy+s/12;p[3].x=cx+s/10;p[3].y=rc.bottom;
    av_fill_poly(dc,p,4,RGB(48,30,68),cyan,2);
    av_fill_rect(dc,cx-r/4,cy+r,cx+r/4,sy,violet);
    av_fill_ellipse(dc,cx-r,cy-r,cx+r,cy+r*6/5,violet,RGB(60,38,75),2);

    /* Cyan telemetry crest: five independent bars, not hair. */
    for(i=-2;i<=2;i++) {
        int bh=r*(8-((i<0?-i:i)*2))/10;
        av_fill_rrect(dc,cx+i*r/3-r/10,cy-r-bh,cx+i*r/3+r/10,cy-r/2,r/10,
                      cyan,RGB(20,100,105),1);
    }
    av_eye(dc,cx-r*2/5,cy,r/2,r*2/5,pose,RGB(80,255,210),violet,RGB(60,38,75),+1,0.0f);
    av_eye(dc,cx+r*2/5,cy,r/2,r*2/5,pose,RGB(80,255,210),violet,RGB(60,38,75),-1,0.0f);
    /* Printed-circuit cheek traces. */
    av_line(dc,cx-r*4/5,cy+r/3,cx-r/2,cy+r/2,mag,2);
    av_line(dc,cx-r/2,cy+r/2,cx-r/3,cy+r/2,mag,2);
    av_line(dc,cx+r*4/5,cy+r/3,cx+r/2,cy+r/2,cyan,2);
    av_line(dc,cx+r/2,cy+r/2,cx+r/3,cy+r/2,cyan,2);
    av_mouth(dc,cx,cy+r*3/4,r*3/5,pose,RGB(62,35,70),RGB(30,18,38));
    if(pose->expression==AVX_HAPPY) {
        int sx=cx-r+(int)((pose->frame%24u)*(2*r)/24u), yy=cy-r*17/10;
        av_fill_rect(dc,sx-3,yy-3,sx+3,yy+3,RGB(57,255,136));
    }
}

/* 6. ORBIT — SIGNAL FAMILIAR: circular terminal chassis and square display. */
static void av_draw_orbit(HDC dc, RECT rc, const AvatarPose *pose)
{
    int w=rc.right-rc.left,h=rc.bottom-rc.top,s=(w<h)?w:h;
    int cx=rc.left+w/2,cy=rc.top+h*45/100,r=s*31/100,sy=rc.top+h*80/100,i;
    COLORREF shell=RGB(62,78,72),edge=RGB(105,135,118),green=RGB(57,255,136);
    COLORREF screen=RGB(5,24,13);
    /* Floating shadow and cable tabs establish a non-animal silhouette. */
    av_fill_ellipse(dc,cx-s/3,sy+s/12,cx+s/3,sy+s/6,RGB(8,20,12),RGB(8,20,12),1);
    av_curve(dc,cx-r,cx-r/3,cy+r/2,r/3,edge,4);
    av_curve(dc,cx+r/3,cx+r,cy+r/2,r/3,edge,4);
    av_fill_ellipse(dc,cx-r,cy-r,cx+r,cy+r,shell,edge,3);
    av_fill_ellipse(dc,cx-r*4/5,cy-r*4/5,cx+r*4/5,cy+r*4/5,RGB(28,42,38),RGB(38,105,68),2);

    /* Three antenna beads on independent stalks. */
    for(i=-1;i<=1;i++) {
        int ax=cx+i*r/2, ay=cy-r-(i==0?r/2:r/4);
        av_line(dc,cx+i*r/3,cy-r*4/5,ax,ay,edge,2);
        av_fill_ellipse(dc,ax-5,ay-5,ax+5,ay+5,
                        (pose->expression==AVX_THINK)?RGB(255,176,32):green,edge,1);
    }
    /* Square CRT display hosts minimal rig features. */
    av_fill_rrect(dc,cx-r*3/5,cy-r/2,cx+r*3/5,cy+r/2,r/6,screen,green,2);
    av_eye(dc,cx-r/3,cy-r/10,r/3,r/4,pose,green,screen,green,+1,0.0f);
    av_eye(dc,cx+r/3,cy-r/10,r/3,r/4,pose,green,screen,green,-1,0.0f);
    av_mouth(dc,cx,cy+r/4,r/2,pose,green,RGB(10,55,28));
    /* Power/status port. */
    av_fill_ellipse(dc,cx-r/8,cy+r*13/20,cx+r/8,cy+r*9/10,
                    (pose->expression==AVX_ERROR)?RGB(255,64,64):green,screen,1);
    if(pose->expression==AVX_SLEEP) {
        int dx=(int)((pose->frame/6u)%10u);
        av_line(dc,cx+r,cy-r,cx+r+dx,cy-r-dx,RGB(28,110,58),2);
        av_line(dc,cx+r+dx,cy-r-dx,cx+r+dx+6,cy-r-dx,RGB(28,110,58),2);
    }
}

/* The cast roster — any agent can wear any face. */
static const AvatarDef AVATAR_CAST[AVATAR_COUNT] = {
    { "VANTA", "SIGNAL WARDEN",  RGB(24,34,32),   RGB(24,34,32),   RGB(57,255,136), RGB(57,255,136), av_draw_vanta },
    { "IONA",  "RELAY ORACLE",   RGB(205,225,218),RGB(115,135,132),RGB(55,205,190), RGB(55,205,190), av_draw_iona  },
    { "MOSS",  "ARCHIVE TENDER", RGB(125,165,120),RGB(70,150,80),  RGB(230,165,55), RGB(120,235,130),av_draw_moss  },
    { "RIVET", "HULL MECHANIC",  RGB(126,84,68),  RGB(225,115,35), RGB(65,225,220), RGB(65,225,220), av_draw_rivet },
    { "PULSE", "GRID COURIER",   RGB(122,92,155), RGB(45,210,220), RGB(235,65,150), RGB(80,255,210), av_draw_pulse },
    { "ORBIT", "SIGNAL FAMILIAR",RGB(62,78,72),   RGB(105,135,118),RGB(57,255,136), RGB(57,255,136), av_draw_orbit }
};

#endif /* HERMES_AVATAR_CAST_H */
