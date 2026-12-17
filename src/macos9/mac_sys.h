/* Internal Mac OS 9 shell helpers shared across FunkyMac's platform backend. */
#ifndef FUNKYMAC_MAC_SYS_H
#define FUNKYMAC_MAC_SYS_H

#include <Multiverse.h>
#include <stdbool.h>
#include <stdint.h>

WindowPtr Mac9_Window(void);
bool Mac9_IsFullscreen(void);
void Mac9_SetFullscreen(bool on);
void Mac9_PollEvents(void);
void Mac9_FatalAlert(const char *msg);
void Mac9_ToPStr(const char *s, Str255 out);

/* Resolves PS1 CD path ("\MENU\MENU.ARC;1") against :Mods: then :Data: then app root. */
bool Mac9_ResolveAssetSpec(const char *psx_path, FSSpec *out_spec);
bool Mac9_OpenAssetFile(const char *psx_path, short *out_ref, long *out_size);

#endif
