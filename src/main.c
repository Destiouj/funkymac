/*
  This Source Code Form is subject to the terms of the Mozilla Public
  License, v. 2.0. If a copy of the MPL was not distributed with this
  file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#include "main.h"

#include "timer.h"
#include "io.h"
#include "gfx.h"
#include "audio.h"
#include "str.h"
#include "pad.h"

#include "pause.h"
#include "menu.h"
#include "stage.h"
#include "save.h"

#include <stdlib.h>

GameLoop gameloop;
SCREEN screen;

char error_msg[0x200];

#ifdef FUNKYMAC_MACOS9
void Mac9_FatalAlert(const char *msg);
#endif

void ErrorLock(void)
{
#ifdef FUNKYMAC_MACOS9
    Mac9_FatalAlert(error_msg);
#else
    fprintf(stderr, "FunkyMac fatal error: %s\n", error_msg);
    exit(1);
#endif
}

int main(int argc, char **argv)
{
    my_argc = argc;
    my_argv = argv;

    PSX_Init();
    Gfx_Init();
    STR_Init();
    Pad_Init();
    IO_Init();
    Audio_Init();
    Timer_Init();

    if (readSaveFile() == false)
        defaultSettings();

    gameloop = GameLoop_Menu;
    Gfx_ScreenSetup();
    Menu_Load(MenuPage_Opening);

    char dbginfo[64];

    while (PSX_Running())
    {
        Timer_incrementFrameCount();
        Timer_CalcDT();
        Audio_FeedStream();
        Pad_Update();

        sprintf(dbginfo, "FPS: %d", Timer_GetFPS());
        Gfx_DrawText(5, 5, 0, dbginfo);

        switch (gameloop)
        {
            case GameLoop_Menu:
                Menu_Tick();
                break;
            case GameLoop_Stage:
                Stage_Tick();
                break;
            case GameLoop_Movie:
                break;
        }

        if (stage.str_playing)
            STR_Proccess();
        else
            Gfx_Flip();
        Timer_CalcFPS();
    }

    Audio_DestroyStream();
    Gfx_Quit();
    Pad_Quit();
    IO_Quit();
    PSX_Quit();
    return 0;
}
