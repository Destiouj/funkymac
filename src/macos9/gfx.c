/* Software PS1 VRAM + 16-bit RGB555 GWorld renderer for FunkyMac (Mac OS 9 PPC).
 *
 * Implements PSn00bFunkin's gfx.h with exact PS1 LIFO painter's order (front-to-back
 * submission replayed back-to-front on Gfx_Flip), 1 MB software VRAM for unmodified
 * .TIM textures & CLUTs, color modulation, semi-transparency, rotation, arbitrary
 * 4-point quads, and 2x CopyBits presentation to the Mac OS 9 window. */
#include "mac_sys.h"
#include "../gfx.h"
#include "../main.h"
#include "../mutil.h"
#include "../stage.h"

#include <stdlib.h>
#include <string.h>

enum {
    kVramW = 1024,
    kVramH = 512,
    kMaxCmds = 1536,
    kMaxTexts = 16
};

typedef enum {
    CMD_RECT = 0,
    CMD_BLIT,
    CMD_QUAD,
    CMD_ARB
} CmdKind;

typedef struct DrawCmd {
    CmdKind kind;
    uint8_t blend; /* 0 = opaque, 1 = blend */
    uint8_t blend_mode;
    uint8_t r, g, b;
    uint16_t tpage, clut;
    RECT src;
    RECT dst;
    POINT p[4];
} DrawCmd;

typedef struct TextCmd {
    int x, y;
    char text[96];
} TextCmd;

uint8_t db = 0;

static uint16_t *g_vram = NULL; /* 1024 x 512 PS1 BGR555 words (1 MB) */
static GWorldPtr g_gw = NULL;
static int g_fb_w = 0;
static int g_fb_h = 0;

static bool g_clear_en = true;
static uint16_t g_clear_rgb555 = 0;

static DrawCmd g_cmds[kMaxCmds];
static int g_cmd_count = 0;

static TextCmd g_texts[kMaxTexts];
static int g_text_count = 0;

static inline uint16_t pack_mac555(uint8_t r5, uint8_t g5, uint8_t b5)
{
    return (uint16_t)(((uint16_t)r5 << 10) | ((uint16_t)g5 << 5) | (uint16_t)b5);
}

static inline uint16_t psx_to_mac555(uint16_t c)
{
    uint16_t r = c & 0x1Fu;
    uint16_t g = (c >> 5) & 0x1Fu;
    uint16_t b = (c >> 10) & 0x1Fu;
    return (uint16_t)((r << 10) | (g << 5) | b);
}

static inline uint16_t modulate_psx555(uint16_t c, uint8_t mr, uint8_t mg, uint8_t mb)
{
    if (mr == 0x80 && mg == 0x80 && mb == 0x80)
        return psx_to_mac555(c);
    unsigned r = ((c & 0x1Fu) * mr) >> 7;
    unsigned g = (((c >> 5) & 0x1Fu) * mg) >> 7;
    unsigned b = (((c >> 10) & 0x1Fu) * mb) >> 7;
    if (r > 31u)
        r = 31u;
    if (g > 31u)
        g = 31u;
    if (b > 31u)
        b = 31u;
    return (uint16_t)((r << 10) | (g << 5) | b);
}

static inline uint16_t blend_mac555(uint16_t dst, uint16_t src, uint8_t mode)
{
    int dr = (dst >> 10) & 31, dg = (dst >> 5) & 31, db_ = dst & 31;
    int sr = (src >> 10) & 31, sg = (src >> 5) & 31, sb = src & 31;
    int rr, rg, rb;
    switch (mode & 3) {
    case 0: /* 0.5*dst + 0.5*src */
        rr = (dr + sr) >> 1;
        rg = (dg + sg) >> 1;
        rb = (db_ + sb) >> 1;
        break;
    case 1: /* dst + src */
        rr = dr + sr;
        rg = dg + sg;
        rb = db_ + sb;
        if (rr > 31) rr = 31;
        if (rg > 31) rg = 31;
        if (rb > 31) rb = 31;
        break;
    case 2: /* dst - src */
        rr = dr - sr;
        rg = dg - sg;
        rb = db_ - sb;
        if (rr < 0) rr = 0;
        if (rg < 0) rg = 0;
        if (rb < 0) rb = 0;
        break;
    default: /* dst + 0.25*src */
        rr = dr + (sr >> 2);
        rg = dg + (sg >> 2);
        rb = db_ + (sb >> 2);
        if (rr > 31) rr = 31;
        if (rg > 31) rg = 31;
        if (rb > 31) rb = 31;
        break;
    }
    return (uint16_t)((rr << 10) | (rg << 5) | rb);
}

static inline uint16_t sample_vram(uint16_t tpage, uint16_t clut, int u, int v)
{
    int bpp = (tpage >> 7) & 3;
    int tx = (tpage & 0xF) * 64;
    int ty = ((tpage >> 4) & 1) * 256;
    int vy = (ty + (v & 255)) & 511;

    if (bpp == 0) { /* 4-bit CLUT */
        int vx = (tx + ((u & 255) >> 2)) & 1023;
        uint16_t w = g_vram[vy * kVramW + vx];
        int idx = (w >> ((u & 3) * 4)) & 0xF;
        int cx = (clut & 0x3F) * 16;
        int cy = (clut >> 6) & 0x1FF;
        return g_vram[cy * kVramW + ((cx + idx) & 1023)];
    } else if (bpp == 1) { /* 8-bit CLUT */
        int vx = (tx + ((u & 255) >> 1)) & 1023;
        uint16_t w = g_vram[vy * kVramW + vx];
        int idx = (w >> ((u & 1) * 8)) & 0xFF;
        int cx = (clut & 0x3F) * 16;
        int cy = (clut >> 6) & 0x1FF;
        return g_vram[cy * kVramW + ((cx + idx) & 1023)];
    } else { /* 16-bit direct */
        int vx = (tx + (u & 255)) & 1023;
        return g_vram[vy * kVramW + vx];
    }
}

static void free_fb(void)
{
    if (g_gw) {
        PixMapHandle pm = GetGWorldPixMap(g_gw);
        if (pm)
            UnlockPixels(pm);
        DisposeGWorld(g_gw);
        g_gw = NULL;
    }
    g_fb_w = 0;
    g_fb_h = 0;
}

static void ensure_fb(int w, int h)
{
    if (g_gw && g_fb_w == w && g_fb_h == h)
        return;
    free_fb();
    Rect r;
    SetRect(&r, 0, 0, (short)w, (short)h);
    QDErr err = NewGWorld(&g_gw, 16, &r, NULL, NULL, useTempMem);
    if (err != noErr || !g_gw)
        err = NewGWorld(&g_gw, 16, &r, NULL, NULL, 0);
    if (err != noErr || !g_gw) {
        snprintf(error_msg, sizeof error_msg, "Could not allocate %dx%d GWorld framebuffer (err %d)", w, h, (int)err);
        ErrorLock();
    }
    PixMapHandle pm = GetGWorldPixMap(g_gw);
    LockPixels(pm);
    g_fb_w = w;
    g_fb_h = h;
}

void Gfx_Init(void)
{
    if (!g_vram) {
        g_vram = (uint16_t *)calloc((size_t)kVramW * (size_t)kVramH, sizeof(uint16_t));
        if (!g_vram) {
            snprintf(error_msg, sizeof error_msg, "Out of memory allocating 1 MB software VRAM");
            ErrorLock();
        }
    }
    int w = stage.prefs.widescreen ? 512 : 320;
    ensure_fb(w, 240);
    g_cmd_count = 0;
    g_text_count = 0;
    db = 0;
}

void Gfx_ScreenSetup(void)
{
    screen.SCREEN_WIDTH = stage.prefs.widescreen ? 512 : 320;
    screen.SCREEN_HEIGHT = 240;
    screen.SCREEN_WIDTH2 = screen.SCREEN_WIDTH >> 1;
    screen.SCREEN_HEIGHT2 = screen.SCREEN_HEIGHT >> 1;

    screen.SCREEN_WIDEADD = 0;
    screen.SCREEN_TALLADD = 0;
    screen.SCREEN_WIDEADD2 = 0;
    screen.SCREEN_TALLADD2 = 0;
    screen.SCREEN_WIDEOADD = 0;
    screen.SCREEN_TALLOADD = 0;
    screen.SCREEN_WIDEOADD2 = 0;
    screen.SCREEN_TALLOADD2 = 0;

    Gfx_Init();
}

void Gfx_Quit(void)
{
    free_fb();
    free(g_vram);
    g_vram = NULL;
}

void Gfx_SetClear(uint8_t r, uint8_t g, uint8_t b)
{
    g_clear_rgb555 = pack_mac555((uint8_t)(r >> 3), (uint8_t)(g >> 3), (uint8_t)(b >> 3));
}

void Gfx_EnableClear(void) { g_clear_en = true; }
void Gfx_DisableClear(void) { g_clear_en = false; }

void Gfx_LoadTex(Gfx_Tex *tex, IO_Data data, Gfx_LoadTex_Flag flag)
{
    if (data == NULL) {
        snprintf(error_msg, sizeof error_msg, "[Gfx_LoadTex] data is NULL");
        ErrorLock();
        return;
    }
    const uint8_t *p = (const uint8_t *)data;
    uint32_t flags = fm_rd32_le(p + 4);
    uint32_t bpp = flags & 3u;
    bool has_clut = (flags & 8u) != 0;
    size_t off = 8;

    if (has_clut) {
        uint32_t cbnum = fm_rd32_le(p + off);
        uint16_t cx = fm_rd16_le(p + off + 4);
        uint16_t cy = fm_rd16_le(p + off + 6);
        uint16_t cw = fm_rd16_le(p + off + 8);
        uint16_t ch = fm_rd16_le(p + off + 10);
        const uint8_t *cp = p + off + 12;

        if (!(flag & GFX_LOADTEX_NOCLUT)) {
            if (tex) {
                tex->tim_crect.x = (int16_t)cx;
                tex->tim_crect.y = (int16_t)cy;
                tex->tim_crect.w = (int16_t)cw;
                tex->tim_crect.h = (int16_t)ch;
                tex->clut = (uint16_t)(((cy & 0x1FFu) << 6) | ((cx >> 4) & 0x3Fu));
            }
            for (int y = 0; y < ch; y++) {
                int vy = (cy + y) & 511;
                for (int x = 0; x < cw; x++) {
                    int vx = (cx + x) & 1023;
                    g_vram[vy * kVramW + vx] = fm_rd16_le(cp);
                    cp += 2;
                }
            }
        }
        off += cbnum;
    }

    {
        uint16_t px = fm_rd16_le(p + off + 4);
        uint16_t py = fm_rd16_le(p + off + 6);
        uint16_t pw = fm_rd16_le(p + off + 8);
        uint16_t ph = fm_rd16_le(p + off + 10);
        const uint8_t *pp = p + off + 12;

        if (!(flag & GFX_LOADTEX_NOTEX)) {
            if (tex) {
                tex->tim_mode = bpp;
                tex->tim_prect.x = (int16_t)px;
                tex->tim_prect.y = (int16_t)py;
                tex->tim_prect.w = (int16_t)pw;
                tex->tim_prect.h = (int16_t)ph;
                tex->tpage = (uint16_t)(((bpp & 3u) << 7) | (((py >> 8) & 1u) << 4) | ((px >> 6) & 0xFu));
                tex->pxshift = (uint8_t)(bpp == 0 ? 2 : (bpp == 1 ? 1 : 0));
            }
            for (int y = 0; y < ph; y++) {
                int vy = (py + y) & 511;
                for (int x = 0; x < pw; x++) {
                    int vx = (px + x) & 1023;
                    g_vram[vy * kVramW + vx] = fm_rd16_le(pp);
                    pp += 2;
                }
            }
        }
    }

    if (flag & GFX_LOADTEX_FREE)
        free(data);
}

static DrawCmd *push_cmd(CmdKind kind)
{
    if (g_cmd_count >= kMaxCmds)
        return NULL;
    DrawCmd *c = &g_cmds[g_cmd_count++];
    memset(c, 0, sizeof *c);
    c->kind = kind;
    return c;
}

void Gfx_DrawText(int x, int y, int z, const char *text)
{
    (void)z;
    if (!text || g_text_count >= kMaxTexts)
        return;
    TextCmd *t = &g_texts[g_text_count++];
    t->x = x;
    t->y = y;
    snprintf(t->text, sizeof t->text, "%s", text);
}

void Gfx_DrawRect(const RECT *rect, uint8_t r, uint8_t g, uint8_t b)
{
    DrawCmd *c = push_cmd(CMD_RECT);
    if (!c || !rect)
        return;
    c->dst = *rect;
    c->r = r;
    c->g = g;
    c->b = b;
}

void Gfx_BlendRect(const RECT *rect, uint8_t r, uint8_t g, uint8_t b, uint8_t mode)
{
    DrawCmd *c = push_cmd(CMD_RECT);
    if (!c || !rect)
        return;
    c->dst = *rect;
    c->r = r;
    c->g = g;
    c->b = b;
    c->blend = 1;
    c->blend_mode = mode;
}

void Gfx_BlitTexCol(Gfx_Tex *tex, const RECT *src, int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b)
{
    DrawCmd *c = push_cmd(CMD_BLIT);
    if (!c || !tex || !src)
        return;
    c->tpage = tex->tpage;
    c->clut = tex->clut;
    c->src = *src;
    c->dst.x = (int16_t)x;
    c->dst.y = (int16_t)y;
    c->dst.w = src->w;
    c->dst.h = src->h;
    c->r = r;
    c->g = g;
    c->b = b;
}

void Gfx_BlitTex(Gfx_Tex *tex, const RECT *src, int32_t x, int32_t y)
{
    Gfx_BlitTexCol(tex, src, x, y, 0x80, 0x80, 0x80);
}

void Gfx_DrawTexCol(Gfx_Tex *tex, const RECT *src, const RECT *dst, uint8_t r, uint8_t g, uint8_t b)
{
    DrawCmd *c = push_cmd(CMD_QUAD);
    if (!c || !tex || !src || !dst)
        return;
    c->tpage = tex->tpage;
    c->clut = tex->clut;
    c->src = *src;
    c->dst = *dst;
    c->r = r;
    c->g = g;
    c->b = b;
}

void Gfx_DrawTex(Gfx_Tex *tex, const RECT *src, const RECT *dst)
{
    Gfx_DrawTexCol(tex, src, dst, 0x80, 0x80, 0x80);
}

void Gfx_BlendTex(Gfx_Tex *tex, const RECT *src, const RECT *dst, uint8_t mode)
{
    DrawCmd *c = push_cmd(CMD_QUAD);
    if (!c || !tex || !src || !dst)
        return;
    c->tpage = tex->tpage;
    c->clut = tex->clut;
    c->src = *src;
    c->dst = *dst;
    c->r = 0x80;
    c->g = 0x80;
    c->b = 0x80;
    c->blend = 1;
    c->blend_mode = mode;
}

static void submit_rotated(Gfx_Tex *tex, const RECT *src, const RECT *dst, uint8_t angle, uint8_t blend, uint8_t mode)
{
    if (!tex || !src || !dst)
        return;
    if (angle == 0) {
        if (blend)
            Gfx_BlendTex(tex, src, dst, mode);
        else
            Gfx_DrawTex(tex, src, dst);
        return;
    }
    int16_t sin_v = MUtil_Sin(angle);
    int16_t cos_v = MUtil_Cos(angle);
    int32_t cx = dst->x + (dst->w >> 1);
    int32_t cy = dst->y + (dst->h >> 1);
    int32_t hw = dst->w >> 1;
    int32_t hh = dst->h >> 1;
    int32_t lx[4] = {-hw, hw, -hw, hw};
    int32_t ly[4] = {-hh, -hh, hh, hh};
    POINT pts[4];
    for (int i = 0; i < 4; i++) {
        pts[i].x = (int16_t)(cx + ((lx[i] * cos_v - ly[i] * sin_v) >> 8));
        pts[i].y = (int16_t)(cy + ((lx[i] * sin_v + ly[i] * cos_v) >> 8));
    }
    if (blend)
        Gfx_BlendTexArb(tex, src, &pts[0], &pts[1], &pts[2], &pts[3], mode);
    else
        Gfx_DrawTexArb(tex, src, &pts[0], &pts[1], &pts[2], &pts[3]);
}

void Gfx_DrawTexRotate(Gfx_Tex *tex, const RECT *src, const RECT *dst, uint8_t angle)
{
    submit_rotated(tex, src, dst, angle, 0, 0);
}

void Gfx_BlendTexRotate(Gfx_Tex *tex, const RECT *src, const RECT *dst, uint8_t angle, uint8_t mode)
{
    submit_rotated(tex, src, dst, angle, 1, mode);
}

void Gfx_DrawTexArbCol(Gfx_Tex *tex, const RECT *src, const POINT *p0, const POINT *p1, const POINT *p2,
                       const POINT *p3, uint8_t r, uint8_t g, uint8_t b)
{
    DrawCmd *c = push_cmd(CMD_ARB);
    if (!c || !tex || !src || !p0 || !p1 || !p2 || !p3)
        return;
    c->tpage = tex->tpage;
    c->clut = tex->clut;
    c->src = *src;
    c->p[0] = *p0;
    c->p[1] = *p1;
    c->p[2] = *p2;
    c->p[3] = *p3;
    c->r = r;
    c->g = g;
    c->b = b;
}

void Gfx_DrawTexArb(Gfx_Tex *tex, const RECT *src, const POINT *p0, const POINT *p1, const POINT *p2, const POINT *p3)
{
    Gfx_DrawTexArbCol(tex, src, p0, p1, p2, p3, 0x80, 0x80, 0x80);
}

void Gfx_BlendTexArb(Gfx_Tex *tex, const RECT *src, const POINT *p0, const POINT *p1, const POINT *p2, const POINT *p3,
                     uint8_t mode)
{
    DrawCmd *c = push_cmd(CMD_ARB);
    if (!c || !tex || !src || !p0 || !p1 || !p2 || !p3)
        return;
    c->tpage = tex->tpage;
    c->clut = tex->clut;
    c->src = *src;
    c->p[0] = *p0;
    c->p[1] = *p1;
    c->p[2] = *p2;
    c->p[3] = *p3;
    c->r = 0x80;
    c->g = 0x80;
    c->b = 0x80;
    c->blend = 1;
    c->blend_mode = mode;
}

/* ---- Software Rasterizers ---- */

static void rast_rect(unsigned char *base, int stride, const DrawCmd *c)
{
    int x0 = c->dst.x, y0 = c->dst.y;
    int x1 = x0 + c->dst.w, y1 = y0 + c->dst.h;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_fb_w) x1 = g_fb_w;
    if (y1 > g_fb_h) y1 = g_fb_h;
    if (x0 >= x1 || y0 >= y1)
        return;
    uint16_t col = pack_mac555((uint8_t)(c->r >> 3), (uint8_t)(c->g >> 3), (uint8_t)(c->b >> 3));
    for (int y = y0; y < y1; y++) {
        uint16_t *row = (uint16_t *)(base + y * stride);
        if (!c->blend) {
            for (int x = x0; x < x1; x++)
                row[x] = col;
        } else {
            for (int x = x0; x < x1; x++)
                row[x] = blend_mac555(row[x], col, c->blend_mode);
        }
    }
}

static void rast_quad(unsigned char *base, int stride, const DrawCmd *c)
{
    int dw = c->dst.w, dh = c->dst.h;
    if (dw == 0 || dh == 0 || c->src.w <= 0 || c->src.h <= 0)
        return;

    int x0 = dw > 0 ? c->dst.x : (c->dst.x + dw);
    int x1 = dw > 0 ? (c->dst.x + dw) : c->dst.x;
    int y0 = dh > 0 ? c->dst.y : (c->dst.y + dh);
    int y1 = dh > 0 ? (c->dst.y + dh) : c->dst.y;

    int cx0 = x0 < 0 ? 0 : x0;
    int cy0 = y0 < 0 ? 0 : y0;
    int cx1 = x1 > g_fb_w ? g_fb_w : x1;
    int cy1 = y1 > g_fb_h ? g_fb_h : y1;
    if (cx0 >= cx1 || cy0 >= cy1)
        return;

    int adw = dw > 0 ? dw : -dw;
    int adh = dh > 0 ? dh : -dh;
    int32_t du = ((int32_t)c->src.w << 16) / adw;
    int32_t dv = ((int32_t)c->src.h << 16) / adh;
    int32_t u_start, v_start;

    if (dw > 0) {
        u_start = ((int32_t)c->src.x << 16) + (cx0 - x0) * du;
    } else {
        du = -du;
        u_start = ((int32_t)(c->src.x + c->src.w) << 16) - 1 + (cx0 - x0) * du;
    }
    if (dh > 0) {
        v_start = ((int32_t)c->src.y << 16) + (cy0 - y0) * dv;
    } else {
        dv = -dv;
        v_start = ((int32_t)(c->src.y + c->src.h) << 16) - 1 + (cy0 - y0) * dv;
    }

    bool neutral = (c->r == 0x80 && c->g == 0x80 && c->b == 0x80);
    int32_t vf = v_start;
    for (int y = cy0; y < cy1; y++, vf += dv) {
        int v = vf >> 16;
        uint16_t *row = (uint16_t *)(base + y * stride);
        int32_t uf = u_start;
        for (int x = cx0; x < cx1; x++, uf += du) {
            uint16_t px = sample_vram(c->tpage, c->clut, uf >> 16, v);
            if (px == 0)
                continue;
            uint16_t mc = neutral ? psx_to_mac555(px) : modulate_psx555(px, c->r, c->g, c->b);
            if (c->blend && (px & 0x8000u || c->blend))
                row[x] = blend_mac555(row[x], mc, c->blend_mode);
            else
                row[x] = mc;
        }
    }
}

static void rast_tri(unsigned char *base, int stride, const DrawCmd *c,
                     int x0, int y0, int u0, int v0,
                     int x1, int y1, int u1, int v1,
                     int x2, int y2, int u2, int v2)
{
    int minx = x0; if (x1 < minx) minx = x1; if (x2 < minx) minx = x2;
    int maxx = x0; if (x1 > maxx) maxx = x1; if (x2 > maxx) maxx = x2;
    int miny = y0; if (y1 < miny) miny = y1; if (y2 < miny) miny = y2;
    int maxy = y0; if (y1 > maxy) maxy = y1; if (y2 > maxy) maxy = y2;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= g_fb_w) maxx = g_fb_w - 1;
    if (maxy >= g_fb_h) maxy = g_fb_h - 1;
    if (minx > maxx || miny > maxy)
        return;

    int32_t area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (area == 0)
        return;
    bool flip = area < 0;
    int32_t abs_area = flip ? -area : area;
    bool neutral = (c->r == 0x80 && c->g == 0x80 && c->b == 0x80);

    for (int y = miny; y <= maxy; y++) {
        uint16_t *row = (uint16_t *)(base + y * stride);
        for (int x = minx; x <= maxx; x++) {
            int32_t w0 = (x1 - x) * (y2 - y) - (y1 - y) * (x2 - x);
            int32_t w1 = (x2 - x) * (y0 - y) - (y2 - y) * (x0 - x);
            int32_t w2 = (x0 - x) * (y1 - y) - (y0 - y) * (x1 - x);
            if (flip) { w0 = -w0; w1 = -w1; w2 = -w2; }
            if (w0 < 0 || w1 < 0 || w2 < 0)
                continue;
            int u = (int)((w0 * u0 + w1 * u1 + w2 * u2) / abs_area);
            int v = (int)((w0 * v0 + w1 * v1 + w2 * v2) / abs_area);
            uint16_t px = sample_vram(c->tpage, c->clut, u, v);
            if (px == 0)
                continue;
            uint16_t mc = neutral ? psx_to_mac555(px) : modulate_psx555(px, c->r, c->g, c->b);
            row[x] = c->blend ? blend_mac555(row[x], mc, c->blend_mode) : mc;
        }
    }
}

static void rast_arb(unsigned char *base, int stride, const DrawCmd *c)
{
    int u0 = c->src.x, v0 = c->src.y;
    int u1 = c->src.x + c->src.w, v1 = c->src.y + c->src.h;
    rast_tri(base, stride, c, c->p[0].x, c->p[0].y, u0, v0, c->p[1].x, c->p[1].y, u1, v0, c->p[2].x, c->p[2].y, u0, v1);
    rast_tri(base, stride, c, c->p[1].x, c->p[1].y, u1, v0, c->p[3].x, c->p[3].y, u1, v1, c->p[2].x, c->p[2].y, u0, v1);
}

void Gfx_Flip(void)
{
    WindowPtr win = Mac9_Window();
    if (!win || !g_gw) {
        g_cmd_count = 0;
        g_text_count = 0;
        return;
    }

    PixMapHandle pm = GetGWorldPixMap(g_gw);
    unsigned char *base = (unsigned char *)GetPixBaseAddr(pm);
    int stride = (**pm).rowBytes & 0x3FFF;

    if (g_clear_en) {
        uint16_t clr = g_clear_rgb555;
        for (int y = 0; y < g_fb_h; y++) {
            uint16_t *row = (uint16_t *)(base + y * stride);
            for (int x = 0; x < g_fb_w; x++)
                row[x] = clr;
        }
    }

    /* Replay PS1 LIFO ordering table back-to-front */
    for (int i = g_cmd_count - 1; i >= 0; i--) {
        const DrawCmd *c = &g_cmds[i];
        switch (c->kind) {
        case CMD_RECT:
            rast_rect(base, stride, c);
            break;
        case CMD_BLIT:
        case CMD_QUAD:
            rast_quad(base, stride, c);
            break;
        case CMD_ARB:
            rast_arb(base, stride, c);
            break;
        }
    }

    /* Present GWorld to Mac OS 9 window (aspect-preserved 2x scale) */
    GrafPtr saved;
    GetPort(&saved);
    SetPort((GrafPtr)win);
    ForeColor(blackColor);
    BackColor(whiteColor);

    Rect wb;
    GetWindowPortBounds(win, &wb);
    Rect src;
    SetRect(&src, 0, 0, (short)g_fb_w, (short)g_fb_h);
    CopyBits(&((GrafPtr)g_gw)->portBits, &((GrafPtr)win)->portBits, &src, &wb, srcCopy, NULL);

    /* Optional debug text overlay (FPS counter) */
    if (g_text_count > 0) {
        TextFont(4); /* Monaco */
        TextSize(9);
        TextFace(0);
        RGBColor fg = {0xFFFF, 0xFFFF, 0xFFFF};
        RGBForeColor(&fg);
        for (int i = 0; i < g_text_count; i++) {
            Str255 ps;
            Mac9_ToPStr(g_texts[i].text, ps);
            MoveTo((short)(g_texts[i].x * 2 + 4), (short)(g_texts[i].y * 2 + 12));
            DrawString(ps);
        }
        ForeColor(blackColor);
    }

    SetPort(saved);

    g_cmd_count = 0;
    g_text_count = 0;
    db ^= 1;
}
