/* Mac OS 9 application shell, window, menus, and event pump for FunkyMac. */
#include "mac_sys.h"
#include "version.h"

#include "../psx.h"
#include "../gfx.h"
#include "../stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int my_argc = 0;
char **my_argv = NULL;

enum {
    kMenuApple = 128,
    kMenuFile = 129,
    kFileFullscreen = 1,
    kFileQuit = 3,
    kPlainDBoxProc = 2
};

static bool g_running = true;
static WindowPtr g_win = NULL;
static bool g_fullscreen = false;

void Mac9_ToPStr(const char *s, Str255 out)
{
    if (!s) {
        out[0] = 0;
        return;
    }
    size_t n = strlen(s);
    if (n > 255)
        n = 255;
    out[0] = (unsigned char)n;
    if (n > 0)
        memcpy(out + 1, s, n);
}

WindowPtr Mac9_Window(void) { return g_win; }
bool Mac9_IsFullscreen(void) { return g_fullscreen; }

static void create_main_window(bool fs)
{
    if (g_win) {
        DisposeWindow(g_win);
        g_win = NULL;
    }
    Rect sr = qd.screenBits.bounds;
    Rect wr;
    short proc;
    if (fs) {
        wr.top = (short)(sr.top + 20);
        wr.left = sr.left;
        wr.bottom = sr.bottom;
        wr.right = sr.right;
        proc = kPlainDBoxProc;
    } else {
        short w = 640;
        short h = 480;
        if (sr.right - sr.left < w + 8)
            w = (short)(sr.right - sr.left - 8);
        if (sr.bottom - sr.top < h + 44)
            h = (short)(sr.bottom - sr.top - 44);
        short l = (short)((sr.left + sr.right - w) / 2);
        short t = (short)((sr.top + sr.bottom - h) / 2);
        if (t < 44)
            t = 44;
        if (l < 4)
            l = 4;
        SetRect(&wr, l, t, (short)(l + w), (short)(t + h));
        proc = noGrowDocProc;
    }
    g_win = NewCWindow(NULL, &wr, (ConstStr255Param) "\pFunkyMac", true, proc, (WindowPtr)-1, !fs, 0);
    if (g_win) {
        SetPort((GrafPtr)g_win);
        ForeColor(blackColor);
        BackColor(blackColor);
        Rect b;
        GetWindowPortBounds(g_win, &b);
        EraseRect(&b);
        BackColor(whiteColor);
    }
    g_fullscreen = fs;
}

void Mac9_SetFullscreen(bool on)
{
    if (on == g_fullscreen && g_win != NULL)
        return;
    create_main_window(on);
}

void Mac9_FatalAlert(const char *msg)
{
    Str255 p;
    Mac9_ToPStr(msg ? msg : "Unknown error", p);
    ParamText(p, (ConstStringPtr) "\p", (ConstStringPtr) "\p", (ConstStringPtr) "\p");
    InitCursor();
    StopAlert(130, NULL);
    ExitToShell();
}

static void handle_menu(long choice)
{
    short menu = (short)((choice >> 16) & 0xFFFF);
    short item = (short)(choice & 0xFFFF);
    if (menu == kMenuApple) {
        if (item == 1) {
            Str255 pv;
            Mac9_ToPStr(FUNKYMAC_VERSION, pv);
            ParamText(pv, (ConstStringPtr) "\p", (ConstStringPtr) "\p", (ConstStringPtr) "\p");
            InitCursor();
            Alert(131, NULL);
        } else {
            Str255 da;
            GetMenuItemText(GetMenuHandle(kMenuApple), item, da);
            OpenDeskAcc(da);
        }
    } else if (menu == kMenuFile) {
        if (item == kFileFullscreen)
            Mac9_SetFullscreen(!g_fullscreen);
        else if (item == kFileQuit)
            g_running = false;
    }
    HiliteMenu(0);
}

void Mac9_PollEvents(void)
{
    EventRecord ev;
    while (WaitNextEvent(everyEvent, &ev, 0L, NULL)) {
        switch (ev.what) {
        case mouseDown: {
            WindowPtr hw = NULL;
            short part = FindWindow(ev.where, &hw);
            if (part == inMenuBar) {
                MenuHandle fm = GetMenuHandle(kMenuFile);
                if (fm)
                    CheckItem(fm, kFileFullscreen, g_fullscreen);
                handle_menu(MenuSelect(ev.where));
            } else if (part == inSysWindow) {
                SystemClick(&ev, hw);
            } else if (hw == g_win) {
                if (FrontWindow() != g_win)
                    SelectWindow(g_win);
                else if (part == inDrag) {
                    Rect lim = qd.screenBits.bounds;
                    InsetRect(&lim, 4, 4);
                    DragWindow(g_win, ev.where, &lim);
                } else if (part == inGoAway) {
                    if (TrackGoAway(g_win, ev.where))
                        g_running = false;
                }
            }
            break;
        }
        case keyDown:
        case autoKey: {
            unsigned char ch = (unsigned char)(ev.message & charCodeMask);
            if (ev.modifiers & cmdKey) {
                if (ch == 'q' || ch == 'Q')
                    g_running = false;
                else if (ch == 'f' || ch == 'F')
                    Mac9_SetFullscreen(!g_fullscreen);
                else
                    handle_menu(MenuKey((short)ch));
            }
            break;
        }
        case updateEvt:
            if ((WindowPtr)ev.message == g_win) {
                BeginUpdate(g_win);
                EndUpdate(g_win);
            }
            break;
        default:
            break;
        }
    }
}

void PSX_Init(void)
{
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    Handle mbar = GetNewMBar(128);
    if (mbar) {
        SetMenuBar(mbar);
        AppendResMenu(GetMenuHandle(kMenuApple), 'DRVR');
        DrawMenuBar();
    }
    create_main_window(false);
    g_running = true;
}

void PSX_Quit(void)
{
    if (g_win) {
        DisposeWindow(g_win);
        g_win = NULL;
    }
}

bool PSX_Running(void)
{
    Mac9_PollEvents();
    return g_running;
}
