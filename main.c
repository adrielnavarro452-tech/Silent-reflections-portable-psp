#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspdebug.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspaudiolib.h>
#include <math.h>

PSP_MODULE_INFO("SilentReflections", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

static unsigned int __attribute__((aligned(16))) list[262144];
static volatile int alarmOn = 0, running = 1;

typedef struct { unsigned int color; float x, y, z; } Vertex;

static int exitCb(int a, int b, void *c) { running = 0; return 0; }
static int cbThread(SceSize args, void *argp) {
    int id = sceKernelCreateCallback("exit", exitCb, NULL);
    sceKernelRegisterExitCallback(id);
    sceKernelSleepThreadCB();
    return 0;
}

/* two-tone siren */
static void audioCb(void *buf, unsigned int n, void *data) {
    static unsigned int t = 0;
    short *out = buf;
    unsigned int i;
    for (i = 0; i < n; i++, t++) {
        int period = (t / 22050) % 2 ? 60 : 80;
        short s = alarmOn ? ((t % period) < period / 2 ? 3000 : -3000) : 0;
        out[i * 2] = out[i * 2 + 1] = s;
    }
}

/* a flat surface cut into tiles, so the PSP doesn't drop big triangles */
static void quad(float ox, float oy, float oz,
                 float ux, float uy, float uz,
                 float vx, float vy, float vz,
                 int nu, int nv, unsigned int color) {
    int i, j, k;
    static const int c[6][2] = {{0,0},{1,0},{1,1},{0,0},{1,1},{0,1}};
    Vertex *m = sceGuGetMemory(nu * nv * 6 * sizeof(Vertex));
    Vertex *p = m;
    for (i = 0; i < nu; i++)
        for (j = 0; j < nv; j++)
            for (k = 0; k < 6; k++, p++) {
                float a = (float)(i + c[k][0]) / nu;
                float b = (float)(j + c[k][1]) / nv;
                /* checker shading */
                p->color = ((i + j) & 1) ? color : color - 0x00080808;
                p->x = ox + ux * a + vx * b;
                p->y = oy + uy * a + vy * b;
                p->z = oz + uz * a + vz * b;
            }
    sceGumDrawArray(GU_TRIANGLES,
        GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
        nu * nv * 6, 0, m);
}

static void box(float x, float z, float w, float h, float d, unsigned int c) {
    quad(x, h, z, w,0,0, 0,0,d, 2,2, c);
    quad(x, 0, z, w,0,0, 0,h,0, 2,2, c - 0x00101010);
    quad(x, 0, z+d, w,0,0, 0,h,0, 2,2, c - 0x00101010);
    quad(x, 0, z, 0,0,d, 0,h,0, 2,2, c - 0x00181818);
    quad(x+w, 0, z, 0,0,d, 0,h,0, 2,2, c - 0x00181818);
}

/* furniture: x, z, width, depth, height */
static const float furn[3][5] = {
    {-3.8f,  0.0f, 1.0f, 2.5f, 0.8f},   /* couch */
    {-1.8f,  0.7f, 1.0f, 1.0f, 0.5f},   /* table */
    { 3.0f,  0.5f, 0.8f, 1.4f, 1.0f},   /* TV */
};

static int doorOpen = 0;

static int blocked(float x, float z) {
    int i;
    int house = x > -3.6f && x < 3.6f && z > -4.6f && z < 4.6f;
    int door = doorOpen && fabsf(x) < 0.35f && z >= -5.4f && z <= -4.6f;
    int street = x > -8.6f && x < 8.6f && z > -29.0f && z < -5.4f;
    if (!house && !door && !street) return 1;
    for (i = 0; i < 3; i++)
        if (x > furn[i][0] - 0.3f && x < furn[i][0] + furn[i][2] + 0.3f &&
            z > furn[i][1] - 0.3f && z < furn[i][1] + furn[i][3] + 0.3f)
            return 1;
    return 0;
}

int main(void) {
    float px = 0, pz = 3, yaw = 0;
    int frame = 0, i;
    int hp = 100, ammo = 8, mhp = 3, hurt = 0, flash = 0;
    float mx = 0, mz = -22;
    unsigned int old = 0;
    void *draw = (void *)0;
    SceCtrlData pad;

    int th = sceKernelCreateThread("cb", cbThread, 0x11, 0xFA0, 0, 0);
    if (th >= 0) sceKernelStartThread(th, 0, 0);

    pspDebugScreenInitEx((void *)0, PSP_DISPLAY_PIXEL_FORMAT_8888, 0);
    pspDebugScreenEnableBackColor(0);

    sceGuInit();
    sceGuStart(GU_DIRECT, list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, 512);
    sceGuDispBuffer(480, 272, (void *)0x88000, 512);
    sceGuDepthBuffer((void *)0x110000, 512);
    sceGuOffset(2048 - 240, 2048 - 136);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuEnable(GU_FOG);
    sceGuShadeModel(GU_SMOOTH);
    sceGuFinish();
    sceGuSync(0, 0);
    sceGuDisplay(GU_TRUE);

    pspAudioInit();
    pspAudioSetChannelCallback(0, audioCb, NULL);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    while (running) {
        sceCtrlReadBufferPositive(&pad, 1);
        float turn = (pad.Lx - 128) / 128.0f;
        float walk = (128 - pad.Ly) / 128.0f;
        float side = 0;
        if (fabsf(turn) < 0.25f) turn = 0;
        if (fabsf(walk) < 0.25f) walk = 0;
        if (pad.Buttons & PSP_CTRL_LTRIGGER) side -= 1;
        if (pad.Buttons & PSP_CTRL_RTRIGGER) side += 1;
        yaw -= turn * 0.045f;

        float speed = (pad.Buttons & PSP_CTRL_SQUARE) ? 0.08f : 0.045f;
        float nx = px + (-sinf(yaw) * walk + cosf(yaw) * side) * speed;
        float nz = pz + (-cosf(yaw) * walk - sinf(yaw) * side) * speed;
        int over = hp <= 0 || mhp <= 0;
        if (!over && !blocked(nx, pz)) px = nx;
        if (!over && !blocked(px, nz)) pz = nz;

        unsigned int hit = pad.Buttons & ~old;   /* new presses only */
        old = pad.Buttons;
        if (over && (hit & PSP_CTRL_START)) {
            px = 0; pz = 3; yaw = 0; frame = 0; doorOpen = 0; alarmOn = 0;
            hp = 100; ammo = 8; mhp = 3; mx = 0; mz = -22;
        }
        if (!over && (hit & PSP_CTRL_CIRCLE) && ammo > 0) {
            float dx = mx - px, dz = mz - pz;
            float ahead = -sinf(yaw) * dx - cosf(yaw) * dz;
            float off = cosf(yaw) * dx - sinf(yaw) * dz;
            ammo--;
            flash = 5;
            if (doorOpen && pz < -5.0f && ahead > 0 && ahead < 14 && fabsf(off) < 0.5f)
                mhp--;
        }
        if (!over && pz < -5.4f) {
            float dx = px - mx, dz = pz - mz, d = sqrtf(dx * dx + dz * dz);
            if (d > 0.8f) { mx += dx / d * 0.025f; mz += dz / d * 0.025f; }
            else if (hurt == 0) { hp -= 20; hurt = 45; }
        }
        if (hurt) hurt--;
        if (flash) flash--;

        if (++frame >= 480 && !doorOpen) alarmOn = 1;   /* about 8 s */
        int nearDoor = fabsf(px) < 1.0f && pz < -3.6f;
        if (!doorOpen && alarmOn && nearDoor && (pad.Buttons & PSP_CTRL_CROSS)) {
            doorOpen = 1;
        }
        if (pz < -5.4f) alarmOn = 0;

        /* colors are 0xAABBGGRR */
        unsigned int sky = (alarmOn && (frame / 30) % 2) ? 0xff000030 : 0xff100808;

        sceGuStart(GU_DIRECT, list);
        sceGuClearColor(sky);
        sceGuClearDepth(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
        sceGuFog(2.0f, 12.0f, sky);

        sceGumMatrixMode(GU_PROJECTION);
        sceGumLoadIdentity();
        sceGumPerspective(65.0f, 16.0f / 9.0f, 0.2f, 50.0f);
        sceGumMatrixMode(GU_VIEW);
        sceGumLoadIdentity();
        sceGumRotateY(-yaw);
        ScePspFVector3 eye = { -px, -1.6f, -pz };
        sceGumTranslate(&eye);
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();

        quad(-4,0,-5, 8,0,0, 0,0,10, 8,10, 0xff283850);     /* floor */
        quad(-4,3,-5, 8,0,0, 0,0,10, 8,10, 0xff404040);     /* ceiling */
        quad(-4,0,5,  8,0,0, 0,3,0, 8,3, 0xff607078);       /* back */
        quad(-4,0,-5, 0,0,10, 0,3,0, 10,3, 0xff586870);     /* left */
        quad(4,0,-5,  0,0,10, 0,3,0, 10,3, 0xff586870);     /* right */
        quad(-4,0,-5, 3.4f,0,0, 0,3,0, 4,3, 0xff607078);    /* front */
        quad(0.6f,0,-5, 3.4f,0,0, 0,3,0, 4,3, 0xff607078);
        quad(-0.6f,2.2f,-5, 1.2f,0,0, 0,0.8f,0, 2,1, 0xff607078);
        if (!doorOpen)
            quad(-0.6f,0,-5, 1.2f,0,0, 0,2.2f,0, 2,3, 0xff203868);
        for (i = 0; i < 3; i++)
            box(furn[i][0], furn[i][1], furn[i][2], furn[i][4], furn[i][3],
                i == 2 ? 0xff303030 : 0xff304060);

        quad(-9,-0.01f,-30, 18,0,0, 0,0,25, 18,25, 0xff303030);  /* road */
        quad(-9,0,-30, 0,0,25, 0,5,0, 25,5, 0xff384058);
        quad(9,0,-30,  0,0,25, 0,5,0, 25,5, 0xff483830);
        quad(-9,0,-30, 18,0,0, 0,5,0, 18,5, 0xff403838);
        quad(-9,0,-5,  5,0,0, 0,3,0, 5,3, 0xff506068);
        quad(4,0,-5,   5,0,0, 0,3,0, 5,3, 0xff506068);

        if (mhp > 0) {
            ScePspFVector3 body = { mx, 0, mz }, head = { 0, 1.4f, 0 };
            sceGumPushMatrix();
            sceGumTranslate(&body);
            box(-0.35f, -0.2f, 0.7f, 1.4f, 0.4f, 0xff284838);
            sceGumTranslate(&head);
            box(-0.22f, -0.2f, 0.44f, 0.4f, 0.4f, 0xff385860);
            sceGumPopMatrix();
        }

        /* gun: drawn in front of the camera */
        sceGuClear(GU_DEPTH_BUFFER_BIT);
        sceGumMatrixMode(GU_VIEW);
        sceGumLoadIdentity();
        sceGumMatrixMode(GU_MODEL);
        {
            ScePspFVector3 gun = { 0.18f, flash ? -0.30f : -0.35f, -0.9f };
            sceGumPushMatrix();
            sceGumTranslate(&gun);
            box(0, 0, 0.09f, 0.12f, 0.35f, flash ? 0xff40a0e0 : 0xff303030);
            sceGumPopMatrix();
        }

        sceGuFinish();
        sceGuSync(0, 0);

        pspDebugScreenSetOffset((int)draw);
        pspDebugScreenSetXY(1, 1);
        if (hp <= 0)
            pspDebugScreenPrintf("YOU DIED. START: retry");
        else if (mhp <= 0)
            pspDebugScreenPrintf("It stops moving. END OF DEMO 2. START: replay");
        else if (doorOpen && pz < -5.4f)
            pspDebugScreenPrintf("Something is coming. O: shoot");
        else if (alarmOn || doorOpen)
            pspDebugScreenPrintf("EMERGENCY: 90%% of the area is infected. Get out.");
        else
            pspDebugScreenPrintf("Just another quiet night at home...");
        pspDebugScreenSetXY(1, 32);
        pspDebugScreenPrintf("HP %d  AMMO %d", hp, ammo);
        pspDebugScreenSetXY(33, 16);
        pspDebugScreenPrintf("+");
        if (!doorOpen && alarmOn && nearDoor) {
            pspDebugScreenSetXY(26, 30);
            pspDebugScreenPrintf("X: Open door");
        }

        sceDisplayWaitVblankStart();
        draw = sceGuSwapBuffers();
    }

    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
