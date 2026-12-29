#include "system/profile.h"
#include "raylib.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef __APPLE__
#include <dispatch/dispatch.h>
#endif
#ifndef _WIN32
#include <sys/resource.h>
#endif

#define HISTORY 256   // frames kept
// Timing the GPU holds up the CPU, so only one frame in this many does, and its CPU times aren't used.
// Never while recording a game: it made frames uneven, and the times came out far too long, as the GPU
// slows down when it has time to spare. There, a GPU with too much to do shows as a long wait.
#define GPU_EVERY 8
#define BEHIND 4      // frames until the GPU's answers are read; asking sooner would make the game wait
#define SPANS 32      // most stage changes in a frame
#define PICTURES 4    // in a report, of frames in a row, so flickering shows
#define NOTICE_SECONDS 2

static const char *stageNames[STAGES] = {
    "player", "sound", "new land", "animals", "sky", "shadows", "reflection", "land", "props", "grass", "rain", "map+text", "wait"};

typedef enum { TIMES_CPU, TIMES_GPU, COUNTS_TRIANGLES } Measures;
typedef struct {
    float cpu[STAGES], gpu[STAGES], triangles[STAGES]; // milliseconds, milliseconds, thousands
    float length; // of the whole frame, with the wait for the screen
    Measures measures;
} Frame;

static Frame frames[HISTORY]; // a ring; frame n lives at n % HISTORY
static int newest;            // the frame being measured, counted from ProfileStart
static bool measuring;
static Stage stage;
static double profileStart, frameStart, stageStart;
static struct { unsigned int queries[3][SPANS]; Stage stages[SPANS]; int count, frame; } asked; // of the GPU, in the latest frame that did. Each query can only ever measure one thing.

static FILE *logFile;
static char folder[256], state[256];
static int logged, slowFrames, reports; // logged: the frame that the next line starts from
static double lineStart, noticeUntil;
typedef struct { Image image; char path[300]; } Picture;
static int pictureCount;
#ifdef __APPLE__
static dispatch_group_t saving; // pictures being written, on other cores
#endif
static bool interrupted; // taking a picture held up this frame

// rlgl has no timers, so these come straight from OpenGL
#define GL_TIME_ELAPSED 0x88BF
#define GL_PRIMITIVES_GENERATED 0x8C87
#define GL_QUERY_RESULT 0x8866
static void (*beginQuery)(unsigned int target, unsigned int query);
static void (*endQuery)(unsigned int target);
static void (*getQueryResult)(unsigned int query, unsigned int what, unsigned int *result);

static unsigned int Target(Measures measures) { return measures == TIMES_GPU ? GL_TIME_ELAPSED : GL_PRIMITIVES_GENERATED; }

static void EndStage(void) {
    Frame *frame = &frames[newest % HISTORY];
    rlDrawRenderBatchActive(); // what raylib has queued belongs to the stage that queued it
    if (frame->measures != TIMES_CPU) endQuery(Target(frame->measures));
    frame->cpu[stage] += (float)(GetTime() - stageStart) * 1000;
}

static void BeginStage(Stage next) {
    Measures measures = frames[newest % HISTORY].measures;
    stage = next;
    if (measures != TIMES_CPU) {
        asked.stages[asked.count] = next;
        beginQuery(Target(measures), asked.queries[measures][asked.count++]);
    }
    stageStart = GetTime();
}

void ProfileStage(Stage next) {
    bool full = frames[newest % HISTORY].measures != TIMES_CPU && asked.count == SPANS;
    if (!measuring || next == stage || full) return; // too many: the last one takes the rest
    EndStage();
    BeginStage(next);
}

void ProfileState(const char *text) {
    if (measuring) snprintf(state, sizeof state, "%s", text);
}

static int CompareFloats(const void *a, const void *b) {
    float p = *(const float *)a, q = *(const float *)b;
    return (p > q) - (p < q);
}

// The middle one, so a few odd frames don't count
static float Middle(float *values, int count) {
    qsort(values, count, sizeof *values, CompareFloats);
    return count ? values[count / 2] : 0;
}

// What a usual frame among these was like. Its length is the longest there was.
static Frame Usual(int from, int to) {
    Frame usual = {0};
    for (int i = 0; i < STAGES; i++) {
        float values[3][HISTORY];
        int counts[3] = {0};
        for (int n = from; n < to; n++) {
            const Frame *frame = &frames[n % HISTORY];
            Measures m = frame->measures;
            values[m][counts[m]++] = m == TIMES_CPU ? frame->cpu[i] : m == TIMES_GPU ? frame->gpu[i] : frame->triangles[i];
            usual.length = fmaxf(usual.length, frame->length);
        }
        usual.cpu[i] = Middle(values[TIMES_CPU], counts[TIMES_CPU]);
        usual.gpu[i] = Middle(values[TIMES_GPU], counts[TIMES_GPU]);
        usual.triangles[i] = Middle(values[COUNTS_TRIANGLES], counts[COUNTS_TRIANGLES]);
    }
    return usual;
}

// Without the wait for the screen
static float Total(const float values[STAGES]) {
    float total = 0;
    for (int i = 0; i < STAGE_WAIT; i++) total += values[i];
    return total;
}

// In MB; 0 on Windows, which has no getrusage
static long PeakMemory(void) {
#ifdef _WIN32
    return 0;
#else
    struct rusage used;
    getrusage(RUSAGE_SELF, &used);
#ifdef __APPLE__
    return used.ru_maxrss >> 20; // bytes
#else
    return used.ru_maxrss >> 10; // kilobytes
#endif
#endif
}

static void LogSecond(double now) {
    int ready = newest - BEHIND; // the GPU has answered for frames before this
    if (now - lineStart < 1 || ready <= logged) return;
    if (ready - logged > HISTORY / 2) logged = ready - HISTORY / 2;
    Frame usual = Usual(logged, ready);
    fprintf(logFile, "%7.1fs  fps %3.0f  longest %5.1f  cpu %5.2f  wait %5.2f  peak memory %ld MB  |", now - profileStart,
            (ready - logged) / (now - lineStart), usual.length, Total(usual.cpu), usual.cpu[STAGE_WAIT], PeakMemory());
    for (int i = 0; i < STAGE_WAIT; i++)
        if (usual.cpu[i] >= 0.05f) fprintf(logFile, "  %s %.2f", stageNames[i], usual.cpu[i]);
    fprintf(logFile, "  |  %s\n", state);
    logged = ready;
    lineStart = now;
}

// A frame that the player may have felt. One that is long only because the one before was short made up
// for it, and nothing was lost.
static void LogSlow(const Frame *frame, double now) {
    static float pace; // the usual length lately
    float usual = pace;
    pace = newest < 10 ? frame->length : pace + (fminf(frame->length, 2 * pace) - pace) * 0.05f;
    if (newest < 10) return; // the first ones always are slow
    int rate = GetMonitorRefreshRate(GetCurrentMonitor());
    float budget = 1000.0f / (rate > 0 ? rate : 60), before = frames[(newest - 1) % HISTORY].length;
    if (frame->length < 1.5f * budget || frame->length < 1.5f * usual || frame->length + before < 2.5f * usual) return;
    slowFrames++;
    fprintf(logFile, "%7.1fs  SLOW FRAME %.1f ms, the one before %.1f  |", now - profileStart, frame->length, before);
    for (int i = 0; i < STAGES; i++)
        if (frame->cpu[i] >= 0.5f) fprintf(logFile, "  %s %.1f", stageNames[i], frame->cpu[i]);
    fprintf(logFile, "  |  %s\n", state);
}

void ProfileStart(const char *into) {
    if (!beginQuery) {
        void (*genQueries)(int count, unsigned int *queries);
        *(void **)&genQueries = rlGetProcAddress("glGenQueries");
        *(void **)&beginQuery = rlGetProcAddress("glBeginQuery");
        *(void **)&endQuery = rlGetProcAddress("glEndQuery");
        *(void **)&getQueryResult = rlGetProcAddress("glGetQueryObjectuiv");
        genQueries(3 * SPANS, asked.queries[0]);
    }
    measuring = false; // ProfileFrame starts it, at the beginning of a frame
    newest = -1;
    asked.count = 0;
    profileStart = lineStart = GetTime();
    if (!into) return;
    char name[32];
    time_t now = time(NULL);
    strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S", localtime(&now));
    snprintf(folder, sizeof folder, "%s/%s", into, name);
    MakeDirectory(folder);
    logFile = fopen(TextFormat("%s/log.txt", folder), "w");
    if (!logFile) {
        TraceLog(LOG_WARNING, "PROFILE: can't write to %s", folder);
        return;
    }
    setvbuf(logFile, NULL, _IOLBF, BUFSIZ); // so nothing is lost in a crash
    fprintf(logFile, "%d x %d, screen %d Hz. Times are the CPU's, in milliseconds, for the usual frame in each second. Wait: for the GPU or the screen.\n",
            GetRenderWidth(), GetRenderHeight(), GetMonitorRefreshRate(GetCurrentMonitor()));
}

void ProfileFrame(void) {
    if (!measuring && newest != -1) return; // never started
    double now = GetTime();
    if (measuring) {
        EndStage();
        Frame *frame = &frames[newest % HISTORY];
        frame->length = (float)(now - frameStart) * 1000;
        if (logFile && !interrupted) LogSlow(frame, now);
    }
    interrupted = false;
    measuring = true;
    newest++;

    if (asked.count && newest == asked.frame + BEHIND) {
        Frame *frame = &frames[(newest - BEHIND) % HISTORY];
        for (int i = 0; i < asked.count; i++) {
            unsigned int result;
            getQueryResult(asked.queries[frame->measures][i], GL_QUERY_RESULT, &result);
            if (frame->measures == TIMES_GPU) frame->gpu[asked.stages[i]] += result / 1e6f;
            else frame->triangles[asked.stages[i]] += result / 1e3f;
        }
        asked.count = 0;
    }
    if (logFile) LogSecond(now);
    int phase = logFile ? 1 : newest % GPU_EVERY;
    frames[newest % HISTORY] = (Frame){.measures = phase == 0 ? TIMES_GPU : phase == GPU_EVERY / 2 ? COUNTS_TRIANGLES : TIMES_CPU};
    if (phase % (GPU_EVERY / 2) == 0) asked.frame = newest;
    frameStart = now;
    BeginStage(STAGE_UPDATE);
}
_Static_assert(BEHIND <= GPU_EVERY / 2, "the GPU's answers must be read before it is asked again");

static void SavePicture(void *context) {
    Picture *picture = context;
    ExportImage(picture->image, picture->path);
    UnloadImage(picture->image);
    MemFree(picture);
}

bool ProfileReport(bool wanted) {
    static bool taking;
    if (!logFile) return false;
    if (wanted && !taking) {
        taking = true;
        fprintf(logFile, "%7.1fs  REPORT %d by the player  |  %s\n", GetTime() - profileStart, ++reports, state);
    }
    if (taking) {
        rlDrawRenderBatchActive();
        Picture *picture = MemAlloc(sizeof *picture);
        picture->image = LoadImageFromScreen();
        snprintf(picture->path, sizeof picture->path, "%s/report-%d-%d.png", folder, reports, ++pictureCount);
#ifdef __APPLE__
        if (!saving) saving = dispatch_group_create();
        dispatch_group_async_f(saving, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), picture, SavePicture);
#else
        SavePicture(picture); // holds up this frame, which isn't counted
#endif
        interrupted = true;
    }
    if (pictureCount == PICTURES) {
        pictureCount = 0;
        taking = false;
        noticeUntil = GetTime() + NOTICE_SECONDS;
    }
    return GetTime() < noticeUntil;
}

void ProfileStop(void) {
#ifdef __APPLE__
    if (saving) dispatch_group_wait(saving, DISPATCH_TIME_FOREVER);
#endif
    if (logFile) {
        fprintf(logFile, "%7.1fs  END: %d frames, %d of them slow, %d reports\n", GetTime() - profileStart, newest, slowFrames, reports);
        fclose(logFile);
    }
    logFile = NULL;
    measuring = false;
}
