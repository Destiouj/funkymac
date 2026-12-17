/* Native Mac OS 9 Preferences persistence for FunkyMac (replaces PS1 Memory Card). */
#include "mac_sys.h"
#include "../save.h"
#include "../stage.h"

#include <string.h>

static bool get_prefs_spec(FSSpec *out)
{
    short vref = 0;
    long dir = 0;
    if (FindFolder(-32768, 'pref', true, &vref, &dir) != noErr)
        return false;
    OSErr err = FSMakeFSSpec(vref, dir, (ConstStr255Param) "\pFunkyMac Prefs", out);
    return err == noErr || err == fnfErr;
}

void defaultSettings(void)
{
    memset(&stage.prefs, 0, sizeof stage.prefs);
    stage.prefs.sfxmiss = 1;
    stage.prefs.botplay = 0;
    stage.prefs.songtimer = 1;
    stage.prefs.stereo = 1;
    stage.prefs.audio_offset = 0;
    for (int i = 0; i < StageId_Max; i++) {
        stage.prefs.savescore[i][0] = 0;
        stage.prefs.savescore[i][1] = 0;
        stage.prefs.savescore[i][2] = 0;
    }
}

bool readSaveFile(void)
{
    FSSpec spec;
    if (!get_prefs_spec(&spec))
        return false;
    short ref = 0;
    if (FSpOpenDF(&spec, fsRdPerm, &ref) != noErr)
        return false;
    long cnt = (long)sizeof(stage.prefs);
    OSErr err = FSRead(ref, &cnt, &stage.prefs);
    FSClose(ref);
    return (err == noErr && cnt == (long)sizeof(stage.prefs));
}

void writeSaveFile(void)
{
    FSSpec spec;
    if (!get_prefs_spec(&spec))
        return;
    (void)FSpCreate(&spec, 'FMAC', 'PREF', smSystemScript);
    short ref = 0;
    if (FSpOpenDF(&spec, fsRdWrPerm, &ref) != noErr)
        return;
    long cnt = (long)sizeof(stage.prefs);
    SetFPos(ref, fsFromStart, 0);
    (void)FSWrite(ref, &cnt, &stage.prefs);
    SetEOF(ref, cnt);
    FSClose(ref);
    FlushVol(NULL, spec.vRefNum);
}
