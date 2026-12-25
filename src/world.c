#include "world.h"
#include "deer.h"
#include "grass.h"
#include "props.h"
#include "raymath.h"
#include "rlgl.h"
#include "shading.h"
#include "terrain.h"

void WorldLoad(Vector3 eye, void (*progress)(float done)) {
    if (progress) progress(0);
    ShadingLoad();
    GrassLoad();
    PropsLoad();
    DeerLoad();
    TerrainLoad(eye, progress);
}

// Draws what one view can see. Returns the number of chunks.
static int DrawView(Matrix mvp, Vector3 eye, Pass pass) {
    bool shadow = pass == PASS_SHADOW;
    int drawn = TerrainDraw(mvp, eye, shadow);
    PropsDraw(mvp, pass);
    DeerDraw(mvp, shadow);
    return drawn;
}

int WorldDraw(Vector3 eye) {
    // Draw relative to the camera: far from the origin, large coordinates would make the land shake
    Matrix look = rlGetMatrixModelview();
    look.m12 = look.m13 = look.m14 = 0;
    Matrix mvp = MatrixMultiply(look, rlGetMatrixProjection());

    rlDrawRenderBatchActive(); // anything raylib has queued goes first
    ShadingFrame(eye);
    DeerBuild(eye);
    DrawView(ShadowBegin(), eye, PASS_SHADOW);
    ShadowEnd();
    if (TerrainWaterInView(mvp, eye)) {
        DrawView(MirrorBegin(mvp, eye.y), eye, PASS_MIRROR);
        MirrorEnd();
    }
    int drawn = DrawView(mvp, eye, PASS_PICTURE);
    TerrainDrawGrass(mvp, eye);
    SkyDraw(mvp); // last, so it only fills what nothing else covered
    rlDisableVertexArray();
    rlDisableShader();
    return drawn;
}

void WorldUnload(void) {
    TerrainUnload();
    PropsUnload();
    DeerUnload();
    GrassUnload();
    ShadingUnload();
}
