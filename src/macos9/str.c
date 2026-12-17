/* Cutscene STR stub for FunkyMac (skips PS1 MDEC FMVs cleanly). */
#include "../str.h"

void STR_Init(void) {}
void STR_InitStream(void) {}

void STR_StartStream(const char *path)
{
    (void)path;
    stage.str_playing = false;
}

void STR_StopStream(void) { stage.str_playing = false; }
void STR_Proccess(void) { stage.str_playing = false; }
