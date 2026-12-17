/* Mod-friendly Mac OS 9 File Manager I/O backend for FunkyMac.
 *
 * Resolves PS1 CD paths ("\MENU\MENU.ARC;1") in priority order:
 *   1. :Mods:<relpath>   (drop-in mod overrides, zero recompile!)
 *   2. :Data:<relpath>   (base game data folder beside FunkyMac)
 *   3. :<relpath>        (fallback directly beside FunkyMac) */
#include "mac_sys.h"
#include "../io.h"
#include "../main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void psx_to_hfs_rel(const char *psx_path, char *out, size_t cap)
{
    if (!psx_path || cap == 0) {
        if (cap > 0)
            out[0] = 0;
        return;
    }
    const char *p = psx_path;
    while (*p == '\\' || *p == '/')
        p++;
    size_t n = 0;
    while (*p && *p != ';' && n + 1 < cap) {
        char c = *p++;
        if (c == '\\' || c == '/')
            c = ':';
        out[n++] = c;
    }
    out[n] = 0;
}

static bool try_make_spec(const char *prefix, const char *rel, FSSpec *out_spec)
{
    char full[256];
    if (prefix && prefix[0])
        snprintf(full, sizeof full, ":%s:%s", prefix, rel);
    else
        snprintf(full, sizeof full, ":%s", rel);
    Str255 pstr;
    Mac9_ToPStr(full, pstr);
    return FSMakeFSSpec(0, 0, pstr, out_spec) == noErr;
}

bool Mac9_ResolveAssetSpec(const char *psx_path, FSSpec *out_spec)
{
    if (!psx_path || !out_spec)
        return false;
    char rel[220];
    psx_to_hfs_rel(psx_path, rel, sizeof rel);
    if (!rel[0])
        return false;
    if (try_make_spec("Mods", rel, out_spec))
        return true;
    if (try_make_spec("Data", rel, out_spec))
        return true;
    if (try_make_spec(NULL, rel, out_spec))
        return true;
    return false;
}

bool Mac9_OpenAssetFile(const char *psx_path, short *out_ref, long *out_size)
{
    FSSpec spec;
    if (!Mac9_ResolveAssetSpec(psx_path, &spec))
        return false;
    short ref = 0;
    if (FSpOpenDF(&spec, fsRdPerm, &ref) != noErr)
        return false;
    long eof = 0;
    if (GetEOF(ref, &eof) != noErr) {
        FSClose(ref);
        return false;
    }
    if (out_ref)
        *out_ref = ref;
    if (out_size)
        *out_size = eof;
    return true;
}

void IO_Init(void) {}
void IO_Quit(void) {}

void IO_FindFile(CdlFILE *file, const char *path)
{
    if (!file)
        return;
    memset(file, 0, sizeof *file);
    snprintf(file->name, sizeof file->name, "%s", path ? path : "");
    short ref = 0;
    long sz = 0;
    if (!Mac9_OpenAssetFile(path, &ref, &sz)) {
        snprintf(error_msg, sizeof error_msg,
                 "Missing asset: %s\rPlace game assets in a \"Data\" folder (or overrides in \"Mods\") next to FunkyMac.",
                 path ? path : "(null)");
        ErrorLock();
        return;
    }
    FSClose(ref);
    file->size = (uint32_t)(sz > 0 ? sz : 0);
}

IO_Data IO_ReadFile(CdlFILE *file)
{
    if (!file || !file->name[0])
        return NULL;
    short ref = 0;
    long sz = 0;
    if (!Mac9_OpenAssetFile(file->name, &ref, &sz)) {
        snprintf(error_msg, sizeof error_msg, "Could not open asset: %s", file->name);
        ErrorLock();
        return NULL;
    }
    size_t alloc_sz = (size_t)((sz + 3L) & ~3L);
    if (alloc_sz < 4)
        alloc_sz = 4;
    void *buf = malloc(alloc_sz);
    if (!buf) {
        FSClose(ref);
        snprintf(error_msg, sizeof error_msg, "Out of memory reading %s (%ld bytes)", file->name, sz);
        ErrorLock();
        return NULL;
    }
    long to_read = sz;
    OSErr err = (to_read > 0) ? FSRead(ref, &to_read, buf) : noErr;
    FSClose(ref);
    if (err != noErr && err != eofErr) {
        free(buf);
        snprintf(error_msg, sizeof error_msg, "Read error %d on %s", (int)err, file->name);
        ErrorLock();
        return NULL;
    }
    file->size = (uint32_t)to_read;
    return (IO_Data)buf;
}

IO_Data IO_AsyncReadFile(CdlFILE *file) { return IO_ReadFile(file); }

IO_Data IO_Read(const char *path)
{
    CdlFILE file;
    IO_FindFile(&file, path);
    return IO_ReadFile(&file);
}

IO_Data IO_ReadOptional(const char *path, uint32_t *out_size)
{
    if (out_size)
        *out_size = 0;
    short ref = 0;
    long sz = 0;
    if (!Mac9_OpenAssetFile(path, &ref, &sz) || sz <= 0) {
        if (ref)
            FSClose(ref);
        return NULL;
    }
    size_t alloc_sz = (size_t)sz + 4u;
    uint8_t *buf = (uint8_t *)malloc(alloc_sz);
    if (!buf) {
        FSClose(ref);
        return NULL;
    }
    long to_read = sz;
    OSErr err = FSRead(ref, &to_read, buf);
    FSClose(ref);
    if ((err != noErr && err != eofErr) || to_read <= 0) {
        free(buf);
        return NULL;
    }
    buf[to_read] = 0;
    if (out_size)
        *out_size = (uint32_t)to_read;
    return (IO_Data)buf;
}

IO_Data IO_AsyncRead(const char *path) { return IO_Read(path); }
bool IO_IsSeeking(void) { return false; }
bool IO_IsReading(void) { return false; }
