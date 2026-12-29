#include "world/world.h"
#include "actors/deer.h"
#include "raymath.h"
#include "rlgl.h"
#include "sky/shading.h"
#include "system/profile.h"
#include "world/grass.h"
#include "world/props.h"
#include "world/terrain.h"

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
    bool shadow = pass == PASS_SHADOW, picture = pass == PASS_PICTURE; // the other passes are a stage each
    if (picture) ProfileStage(STAGE_LAND);
    int drawn = TerrainDraw(mvp, eye, shadow);
    if (picture) ProfileStage(STAGE_PROPS);
    PropsDraw(mvp, pass);
    if (picture) ProfileStage(STAGE_ANIMALS);
    DeerDraw(mvp, shadow);
    return drawn;
}

int WorldDraw(Vector3 eye) {
    // Draw relative to the camera: far from the origin, large coordinates would make the land shake
    Matrix look = rlGetMatrixModelview();
    look.m12 = look.m13 = look.m14 = 0;
    Matrix mvp = MatrixMultiply(look, rlGetMatrixProjection());

    rlDrawRenderBatchActive(); // anything raylib has queued goes first
    ProfileStage(STAGE_SKY);
    ShadingFrame(eye);
    ProfileStage(STAGE_ANIMALS);
    DeerBuild(eye);
    ProfileStage(STAGE_SHADOW);
    DrawView(ShadowBegin(), eye, PASS_SHADOW);
    ShadowEnd();
    ProfileStage(STAGE_MIRROR);
    bool under = eye.y < 0;
    if (!under && TerrainWaterInView(mvp, eye)) {
        DrawView(MirrorBegin(mvp, eye.y), eye, PASS_MIRROR);
        MirrorEnd();
    }
    int drawn = DrawView(mvp, eye, PASS_PICTURE);
    ProfileStage(STAGE_GRASS);
    if (!under) TerrainDrawGrass(mvp, eye);
    ProfileStage(STAGE_SKY);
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
