// Town Demo для PSP: маленький городок, герой ходит (стик/крестовина), бег при зажатом X,
// камера вращается на L/R. Вся геометрия строится в коде, внешние файлы не нужны.
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>

PSP_MODULE_INFO("TownDemo", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

#define BW 512
#define SW 480
#define SH 272
#define PI 3.14159265f
#define SKY 0xFFB4CDDC /* тёплая дымка (формат ABGR) */
#define VT (GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D)
#define MAXV 20000

typedef struct { unsigned int c; float x, y, z; } V;
typedef struct { float x, y, z; } P;
typedef struct { float x0, z0, x1, z1; } Box;

static unsigned int __attribute__((aligned(16))) list[262144];
static V __attribute__((aligned(16))) vb[MAXV];
static int nv = 0, nworld = 0, g_swap = 0;
static Box boxes[64];
static int nbox = 0;

enum { SKIN, JACKET, PANTS, HAIR, NPART };
static int cstart[NPART];

/* ---------- выход по кнопке HOME ---------- */
static int exit_cb(int a, int b, void *c) { sceKernelExitGame(); return 0; }
static int cb_thread(SceSize args, void *argp) {
    int id = sceKernelCreateCallback("Exit", exit_cb, NULL);
    sceKernelRegisterExitCallback(id);
    sceKernelSleepThreadCB();
    return 0;
}
static void setup_callbacks(void) {
    int th = sceKernelCreateThread("cb", cb_thread, 0x11, 0xFA0, 0, 0);
    if (th >= 0) sceKernelStartThread(th, 0, 0);
}

/* ---------- построение геометрии ---------- */
static unsigned int rgb(int r, int g, int b) { return 0xFF000000u | (b << 16) | (g << 8) | r; }
static unsigned int shade(unsigned int c, float f) {
    int r = (int)((c & 0xFF) * f), g = (int)(((c >> 8) & 0xFF) * f), b = (int)(((c >> 16) & 0xFF) * f);
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    return rgb(r, g, b);
}
static P p(float x, float y, float z) { P r = {x, y, z}; return r; }
static P q(float a, float y, float b) { return g_swap ? p(b, y, a) : p(a, y, b); }
static void vtx(unsigned int c, P a) {
    if (nv < MAXV) { V *v = &vb[nv++]; v->c = c; v->x = a.x; v->y = a.y; v->z = a.z; }
}
static void tri(unsigned int c, P a, P b, P d) { vtx(c, a); vtx(c, b); vtx(c, d); }
static void quad(unsigned int c, P a, P b, P d, P e) { tri(c, a, b, d); tri(c, a, d, e); }

static void box(float x0, float y0, float z0, float x1, float y1, float z1, unsigned int c) {
    quad(shade(c, 1.0f),  p(x0,y1,z0), p(x1,y1,z0), p(x1,y1,z1), p(x0,y1,z1));
    quad(shade(c, 0.85f), p(x1,y0,z0), p(x1,y1,z0), p(x1,y1,z1), p(x1,y0,z1));
    quad(shade(c, 0.6f),  p(x0,y0,z0), p(x0,y1,z0), p(x0,y1,z1), p(x0,y0,z1));
    quad(shade(c, 0.75f), p(x0,y0,z1), p(x1,y0,z1), p(x1,y1,z1), p(x0,y1,z1));
    quad(shade(c, 0.68f), p(x0,y0,z0), p(x1,y0,z0), p(x1,y1,z0), p(x0,y1,z0));
    quad(shade(c, 0.5f),  p(x0,y0,z0), p(x1,y0,z0), p(x1,y0,z1), p(x0,y0,z1));
}
static void addbox(float x0, float z0, float x1, float z1) {
    if (nbox < 64) { Box b = {x0, z0, x1, z1}; boxes[nbox++] = b; }
}
/* двускатная крыша: a — вдоль конька, b — поперёк */
static void roof(float a0, float a1, float b0, float b1, float yb, float yt, unsigned int c, unsigned int wall) {
    float bm = (b0 + b1) * 0.5f;
    quad(shade(c, 0.95f), q(a0,yb,b0), q(a1,yb,b0), q(a1,yt,bm), q(a0,yt,bm));
    quad(shade(c, 0.7f),  q(a0,yb,b1), q(a1,yb,b1), q(a1,yt,bm), q(a0,yt,bm));
    tri(shade(wall, 0.6f), q(a0,yb,b0), q(a0,yb,b1), q(a0,yt,bm));
    tri(shade(wall, 0.8f), q(a1,yb,b0), q(a1,yb,b1), q(a1,yt,bm));
}
static void pyramid(float cx, float cz, float hw, float yb, float yt, unsigned int c) {
    P a = p(cx-hw,yb,cz-hw), b = p(cx+hw,yb,cz-hw), d = p(cx+hw,yb,cz+hw), e = p(cx-hw,yb,cz+hw), t = p(cx,yt,cz);
    tri(shade(c,0.7f), a,b,t); tri(shade(c,0.85f), b,d,t); tri(shade(c,0.95f), d,e,t); tri(shade(c,0.6f), e,a,t);
}
static void house(float cx, float cz, float w, float d, float h, unsigned int wall, unsigned int rc) {
    float x0 = cx-w/2, x1 = cx+w/2, z0 = cz-d/2, z1 = cz+d/2, o = 0.3f;
    unsigned int win = rgb(40,50,70), door = rgb(70,45,30);
    int i;
    box(x0, 0, z0, x1, h, z1, wall);
    addbox(x0, z0, x1, z1);
    if (w >= d) { g_swap = 0; roof(x0-o, x1+o, z0-o, z1+o, h, h + d*0.45f, rc, wall); }
    else        { g_swap = 1; roof(z0-o, z1+o, x0-o, x1+o, h, h + w*0.45f, rc, wall); }
    g_swap = 0;
    /* окна и дверь на стороне, смотрящей на площадь */
    if (fabsf(cz) >= fabsf(cx)) {
        float f = cz > 0 ? z0 - 0.03f : z1 + 0.03f;
        for (i = -1; i <= 1; i += 2) {
            float wx = cx + i * w * 0.25f;
            quad(win, p(wx-0.4f,h-1.6f,f), p(wx+0.4f,h-1.6f,f), p(wx+0.4f,h-0.7f,f), p(wx-0.4f,h-0.7f,f));
        }
        quad(door, p(cx-0.45f,0,f), p(cx+0.45f,0,f), p(cx+0.45f,1.6f,f), p(cx-0.45f,1.6f,f));
    } else {
        float f = cx > 0 ? x0 - 0.03f : x1 + 0.03f;
        for (i = -1; i <= 1; i += 2) {
            float wz = cz + i * d * 0.25f;
            quad(win, p(f,h-1.6f,wz-0.4f), p(f,h-1.6f,wz+0.4f), p(f,h-0.7f,wz+0.4f), p(f,h-0.7f,wz-0.4f));
        }
        quad(door, p(f,0,cz-0.45f), p(f,0,cz+0.45f), p(f,1.6f,cz+0.45f), p(f,1.6f,cz-0.45f));
    }
}
static void tree(float x, float z) {
    box(x-0.15f, 0, z-0.15f, x+0.15f, 1.2f, z+0.15f, rgb(90,60,40));
    pyramid(x, z, 1.3f, 1.0f, 3.2f, rgb(60,100,55));
    pyramid(x, z, 0.9f, 2.4f, 4.3f, rgb(75,118,62));
    addbox(x-0.2f, z-0.2f, x+0.2f, z+0.2f);
}

static const float HOUSES[][5] = { /* cx, cz, ширина, глубина, высота */
    {-13,14,5,5,4}, {-7,14,5,4.5f,5}, {7,14,5,5,4.5f}, {13,14,5,4,4},
    {-13,-14,5,5,4.5f}, {-6,-14,6,5,4}, {0,-14,4,5,5.5f}, {6,-14,6,5,4}, {13,-14,5,5,5},
    {14,-5,5,6,4}, {14,5,5,6,5}, {-14,-5,5,6,5}, {-14,5,5,6,4}
};
static const float TREES[][2] = {
    {-20,20},{-24,8},{-22,-18},{20,20},{23,-10},{21,8},{-8,24},{8,25},{0,-22},{-20,-24},{19,-23}
};

static void build(void) {
    int i, j;
    unsigned int walls[4] = { rgb(150,80,60), rgb(205,185,150), rgb(170,165,160), rgb(220,210,185) };
    unsigned int roofs[3] = { rgb(90,50,40), rgb(70,75,85), rgb(110,60,45) };
    /* земля: брусчатка на площади, трава вокруг */
    for (i = -10; i < 10; i++)
        for (j = -10; j < 10; j++) {
            float x = i * 3.0f, z = j * 3.0f;
            unsigned int c;
            if (x >= -9 && x < 9 && z >= -9 && z < 9)
                c = ((i + j) & 1) ? rgb(170,160,145) : rgb(150,140,128);
            else { int n = (i*73 + j*151) & 3; c = rgb(80 + n*6, 120 + n*5, 60); }
            quad(c, p(x,0,z), p(x+3,0,z), p(x+3,0,z+3), p(x,0,z+3));
        }
    for (i = 0; i < (int)(sizeof(HOUSES)/sizeof(HOUSES[0])); i++)
        house(HOUSES[i][0], HOUSES[i][1], HOUSES[i][2], HOUSES[i][3], HOUSES[i][4], walls[i % 4], roofs[i % 3]);
    /* башня с часами за северным рядом */
    box(-2, 0, 20, 2, 12, 24, rgb(140,130,120));
    box(-2.2f, 7.8f, 19.8f, 2.2f, 8.2f, 24.2f, rgb(110,100,95));
    quad(rgb(230,225,210), p(-0.8f,9,19.96f), p(0.8f,9,19.96f), p(0.8f,10.6f,19.96f), p(-0.8f,10.6f,19.96f));
    pyramid(0, 22, 2.4f, 12, 16, rgb(70,75,85));
    addbox(-2, 20, 2, 24);
    /* фонтан в центре площади */
    box(-1.5f, 0, -1.5f, 1.5f, 0.6f, 1.5f, rgb(160,155,150));
    box(-1.2f, 0.6f, -1.2f, 1.2f, 0.62f, 1.2f, rgb(90,140,170));
    box(-0.3f, 0.6f, -0.3f, 0.3f, 1.6f, 0.3f, rgb(160,155,150));
    addbox(-1.5f, -1.5f, 1.5f, 1.5f);
    for (i = 0; i < (int)(sizeof(TREES)/sizeof(TREES[0])); i++) tree(TREES[i][0], TREES[i][1]);
    nworld = nv;
    /* кубики для частей героя */
    {
        unsigned int cc[NPART] = { rgb(240,205,175), rgb(190,40,40), rgb(60,60,80), rgb(110,70,40) };
        for (i = 0; i < NPART; i++) { cstart[i] = nv; box(-0.5f,-0.5f,-0.5f, 0.5f,0.5f,0.5f, cc[i]); }
    }
}

/* ---------- столкновения ---------- */
static void collide(float *x, float *z) {
    const float r = 0.35f;
    int i;
    for (i = 0; i < nbox; i++) {
        Box *b = &boxes[i];
        float cx = *x < b->x0 ? b->x0 : (*x > b->x1 ? b->x1 : *x);
        float cz = *z < b->z0 ? b->z0 : (*z > b->z1 ? b->z1 : *z);
        float dx = *x - cx, dz = *z - cz, d2 = dx*dx + dz*dz;
        if (d2 >= r*r) continue;
        if (d2 > 1e-6f) { float d = sqrtf(d2); *x = cx + dx/d*r; *z = cz + dz/d*r; }
        else {
            float m[4] = { *x - b->x0, b->x1 - *x, *z - b->z0, b->z1 - *z };
            int k = 0, j;
            for (j = 1; j < 4; j++) if (m[j] < m[k]) k = j;
            if (k == 0) *x = b->x0 - r; else if (k == 1) *x = b->x1 + r;
            else if (k == 2) *z = b->z0 - r; else *z = b->z1 + r;
        }
    }
    if (*x < -28) *x = -28; if (*x > 28) *x = 28;
    if (*z < -28) *z = -28; if (*z > 28) *z = 28;
}

/* ---------- отрисовка героя ---------- */
static void part(int m, float px, float py, float pz, float rx, float oy, float sx, float sy, float sz) {
    ScePspFVector3 t = {px, py, pz}, o = {0, oy, 0}, s = {sx, sy, sz};
    sceGumPushMatrix();
    sceGumTranslate(&t);
    sceGumRotateX(rx);
    sceGumTranslate(&o);
    sceGumScale(&s);
    sceGumDrawArray(GU_TRIANGLES, VT, 36, 0, vb + cstart[m]);
    sceGumPopMatrix();
}
static void draw_hero(float x, float y, float z, float yaw, float sw) {
    ScePspFVector3 pos = {x, y, z};
    sceGumLoadIdentity();
    sceGumTranslate(&pos);
    sceGumRotateY(yaw);
    part(PANTS,   0.13f, 0.85f, 0,  sw, -0.425f, 0.18f, 0.85f, 0.2f);
    part(PANTS,  -0.13f, 0.85f, 0, -sw, -0.425f, 0.18f, 0.85f, 0.2f);
    part(JACKET,  0,     1.15f, 0,  0,   0,      0.46f, 0.62f, 0.28f);
    part(JACKET,  0.31f, 1.42f, 0, -sw, -0.28f,  0.14f, 0.58f, 0.16f);
    part(JACKET, -0.31f, 1.42f, 0,  sw, -0.28f,  0.14f, 0.58f, 0.16f);
    part(SKIN,    0,     1.68f, 0,  0,   0,      0.38f, 0.38f, 0.36f);
    part(HAIR,    0,     1.84f, -0.03f, 0, 0,    0.44f, 0.18f, 0.44f);
    part(HAIR,    0,     1.68f, -0.17f, 0, 0,    0.42f, 0.36f, 0.08f);
}

int main(void) {
    float px = 0, pz = -6, yaw = 0, cy = 0, phase = 0, amp = 0;
    const float dt = 1.0f / 60.0f;
    SceCtrlData pad;

    setup_callbacks();
    build();
    sceKernelDcacheWritebackAll();

    sceGuInit();
    sceGuStart(GU_DIRECT, list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, BW);
    sceGuDispBuffer(SW, SH, (void *)0x88000, BW);
    sceGuDepthBuffer((void *)0x110000, BW);
    sceGuOffset(2048 - SW/2, 2048 - SH/2);
    sceGuViewport(2048, 2048, SW, SH);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SW, SH);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuFog(12.0f, 55.0f, SKY);
    sceGuEnable(GU_FOG);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    while (1) {
        float ax, ay, fx, fz, mx, mz, n, spd = 0, tamp, bob;
        sceCtrlReadBufferPositive(&pad, 1);
        ax = (pad.Lx - 128) / 128.0f;
        ay = (pad.Ly - 128) / 128.0f;
        if (fabsf(ax) < 0.25f) ax = 0;
        if (fabsf(ay) < 0.25f) ay = 0;
        if (pad.Buttons & PSP_CTRL_LEFT)  ax = -1;
        if (pad.Buttons & PSP_CTRL_RIGHT) ax = 1;
        if (pad.Buttons & PSP_CTRL_UP)    ay = -1;
        if (pad.Buttons & PSP_CTRL_DOWN)  ay = 1;
        if (pad.Buttons & PSP_CTRL_LTRIGGER) cy += 2.0f * dt;
        if (pad.Buttons & PSP_CTRL_RTRIGGER) cy -= 2.0f * dt;

        fx = sinf(cy); fz = cosf(cy);
        mx = -fz * ax + fx * (-ay);
        mz =  fx * ax + fz * (-ay);
        n = sqrtf(mx*mx + mz*mz);
        if (n > 0.01f) {
            float ty, d;
            mx /= n; mz /= n;
            if (n > 1) n = 1;
            spd = ((pad.Buttons & PSP_CTRL_CROSS) ? 6.0f : 2.6f) * n;
            px += mx * spd * dt;
            pz += mz * spd * dt;
            ty = atan2f(mx, mz);
            d = ty - yaw;
            while (d > PI) d -= 2*PI;
            while (d < -PI) d += 2*PI;
            yaw += d * 0.25f;
        }
        collide(&px, &pz);
        phase += spd * dt * 2.4f;
        tamp = spd > 3.5f ? 0.9f : (spd > 0 ? 0.55f : 0);
        amp += (tamp - amp) * 0.2f;
        bob = fabsf(sinf(phase)) * 0.07f * amp;

        sceGuStart(GU_DIRECT, list);
        sceGuClearColor(SKY);
        sceGuClearDepth(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

        sceGumMatrixMode(GU_PROJECTION);
        sceGumLoadIdentity();
        sceGumPerspective(60.0f, (float)SW / SH, 0.3f, 100.0f);
        sceGumMatrixMode(GU_VIEW);
        sceGumLoadIdentity();
        {
            ScePspFVector3 eye = {px - fx*4.5f, 2.4f, pz - fz*4.5f}, at = {px, 1.2f, pz}, up = {0, 1, 0};
            sceGumLookAt(&eye, &at, &up);
        }
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();
        sceGumDrawArray(GU_TRIANGLES, VT, nworld, 0, vb);
        draw_hero(px, bob, pz, yaw, sinf(phase) * amp);

        sceGuFinish();
        sceGuSync(0, 0);
        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }
    return 0;
}
