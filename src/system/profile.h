#ifndef PROFILE_H
#define PROFILE_H

#include <stdbool.h>

// Writes down what happens while the game is played, to find out later what went wrong and where:
// where each frame's time goes, every frame that takes too long, and pictures when asked for.
// Until ProfileStart, every call here returns at once.

typedef enum {
    STAGE_UPDATE, STAGE_SOUND, STAGE_BUILD, STAGE_ANIMALS, STAGE_SKY, STAGE_SHADOW, STAGE_MIRROR,
    STAGE_LAND, STAGE_PROPS, STAGE_GRASS, STAGE_RAIN, STAGE_TEXT, STAGE_WAIT, STAGES
} Stage;

void ProfileStart(const char *folder); // makes a folder inside for this session; NULL only measures. Needs an open window
void ProfileFrame(void);               // call at the start of every frame, which begins with STAGE_UPDATE
void ProfileStage(Stage stage);        // everything from here to the next call counts towards this stage
void ProfileState(const char *state);  // what the game is doing, once a frame; written beside the times
bool ProfileReport(bool asked);        // call once all is drawn. When asked, saves pictures of the next few frames; true while the player should be told
void ProfileStop(void);

#endif
