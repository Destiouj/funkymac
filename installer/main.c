/* Native PowerPC Mac OS 9 Self-Extracting Installer for FunkyMac Base Data.
 *
 * Double-click in Mac OS 9 to stream-decompress the zlib-compressed FMPK
 * archive appended to this application's own data fork into Data/ and Mods/
 * right beside the installer, with a live Mac OS 9 progress bar. */
#include <Multiverse.h>
#include "inflate.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    kAlertConfirm = 128,
    kAlertDone = 129,
    kAlertError = 130,
    kBufSize = 32768
};

static void to_pstr(const char *s, Str255 out)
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

static uint32_t rd32_be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t rd16_be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void show_alert(short id, const char *msg)
{
    Str255 p;
    to_pstr(msg ? msg : "", p);
    ParamText(p, (ConstStringPtr) "\p", (ConstStringPtr) "\p", (ConstStringPtr) "\p");
    InitCursor();
    if (id == kAlertError)
        StopAlert(id, NULL);
    else
        NoteAlert(id, NULL);
}

/* ---- Progress Window ---- */

static WindowPtr g_win = NULL;
static bool g_cancelled = false;
static unsigned long g_last_ui_tick = 0;

static void open_progress_window(void)
{
    Rect sr = qd.screenBits.bounds;
    short w = 420, h = 112;
    short l = (short)((sr.left + sr.right - w) / 2);
    short t = (short)((sr.top + sr.bottom - h) / 2);
    if (t < 44)
        t = 44;
    Rect wr;
    SetRect(&wr, l, t, (short)(l + w), (short)(t + h));
    g_win = NewCWindow(NULL, &wr, (ConstStr255Param) "\pFunkyMac Data Installer", true, noGrowDocProc, (WindowPtr)-1,
                       true, 0);
}

static void draw_progress(const char *label, uint32_t cur_file, uint32_t total_files, uint32_t done_bytes,
                          uint32_t total_bytes)
{
    if (!g_win)
        return;
    GrafPtr saved;
    GetPort(&saved);
    SetPort((GrafPtr)g_win);

    Rect b;
    GetWindowPortBounds(g_win, &b);
    RGBColor bg = {0xEEEE, 0xEEEE, 0xEEEE};
    RGBBackColor(&bg);
    EraseRect(&b);

    TextFont(0); /* Chicago / Charcoal */
    TextSize(12);
    TextFace(0);
    ForeColor(blackColor);

    char line1[128];
    snprintf(line1, sizeof line1, "Installing FunkyMac Data (%lu / %lu)...", (unsigned long)cur_file,
             (unsigned long)total_files);
    Str255 p1;
    to_pstr(line1, p1);
    MoveTo(18, 28);
    DrawString(p1);

    TextFont(1); /* Geneva */
    TextSize(10);
    Str255 p2;
    to_pstr(label ? label : "", p2);
    MoveTo(18, 48);
    DrawString(p2);

    /* Progress bar frame */
    Rect bar;
    SetRect(&bar, 18, 60, (short)(b.right - 18), 76);
    RGBColor white = {0xFFFF, 0xFFFF, 0xFFFF};
    RGBForeColor(&white);
    PaintRect(&bar);
    ForeColor(blackColor);
    FrameRect(&bar);

    if (total_bytes > 0) {
        uint64_t bw = (uint64_t)(bar.right - bar.left - 2);
        uint64_t fill_w = ((uint64_t)done_bytes * bw) / (uint64_t)total_bytes;
        if (fill_w > bw)
            fill_w = bw;
        if (fill_w > 0) {
            Rect fill;
            SetRect(&fill, (short)(bar.left + 1), (short)(bar.top + 1), (short)(bar.left + 1 + (short)fill_w),
                    (short)(bar.bottom - 1));
            RGBColor blue = {0x3333, 0x6666, 0xCCCC};
            RGBForeColor(&blue);
            PaintRect(&fill);
            ForeColor(blackColor);
        }
    }

    char line3[96];
    unsigned long done_mb10 = (unsigned long)(((uint64_t)done_bytes * 10ULL) / (1024ULL * 1024ULL));
    unsigned long tot_mb10 = (unsigned long)(((uint64_t)total_bytes * 10ULL) / (1024ULL * 1024ULL));
    unsigned long pct = total_bytes ? (unsigned long)(((uint64_t)done_bytes * 100ULL) / (uint64_t)total_bytes) : 0;
    snprintf(line3, sizeof line3, "%lu.%lu / %lu.%lu MB (%lu%%)   —   Cmd+Q to cancel", done_mb10 / 10, done_mb10 % 10,
             tot_mb10 / 10, tot_mb10 % 10, pct);
    Str255 p3;
    to_pstr(line3, p3);
    MoveTo(18, 96);
    DrawString(p3);

    BackColor(whiteColor);
    SetPort(saved);
}

static void pump_events(const char *label, uint32_t cur_file, uint32_t total_files, uint32_t done_bytes,
                        uint32_t total_bytes, bool force_draw)
{
    unsigned long now = TickCount();
    if (!force_draw && (now - g_last_ui_tick) < 6)
        return;
    g_last_ui_tick = now;

    EventRecord ev;
    while (WaitNextEvent(everyEvent, &ev, 0L, NULL)) {
        switch (ev.what) {
        case mouseDown: {
            WindowPtr hw = NULL;
            short part = FindWindow(ev.where, &hw);
            if (hw == g_win && part == inDrag) {
                Rect lim = qd.screenBits.bounds;
                InsetRect(&lim, 4, 4);
                DragWindow(g_win, ev.where, &lim);
            } else if (hw == g_win && part == inGoAway) {
                if (TrackGoAway(g_win, ev.where))
                    g_cancelled = true;
            }
            break;
        }
        case keyDown: {
            unsigned char ch = (unsigned char)(ev.message & charCodeMask);
            if ((ev.modifiers & cmdKey) && (ch == 'q' || ch == 'Q' || ch == '.'))
                g_cancelled = true;
            break;
        }
        case updateEvt:
            if ((WindowPtr)ev.message == g_win) {
                BeginUpdate(g_win);
                draw_progress(label, cur_file, total_files, done_bytes, total_bytes);
                EndUpdate(g_win);
            }
            break;
        default:
            break;
        }
    }
    draw_progress(label, cur_file, total_files, done_bytes, total_bytes);
}

/* ---- Streaming Zlib Reader ---- */

typedef struct ZStream {
    short ref;
    uint32_t remain_in;
    AuInflate *z;
    bool eof_done;
    bool err;
    uint8_t *in_buf;
    const uint8_t *in_p;
    size_t in_n;
    uint8_t *out_buf;
    size_t out_pos;
    size_t out_n;
} ZStream;

static bool zstream_init(ZStream *s, short ref, uint32_t offset, uint32_t comp_len)
{
    memset(s, 0, sizeof *s);
    s->ref = ref;
    s->remain_in = comp_len;
    if (SetFPos(ref, fsFromStart, (long)offset) != noErr)
        return false;
    s->in_buf = (uint8_t *)malloc(kBufSize);
    s->out_buf = (uint8_t *)malloc(kBufSize);
    s->z = au_inflate_new(AU_INFLATE_ZLIB);
    if (!s->in_buf || !s->out_buf || !s->z) {
        free(s->in_buf);
        free(s->out_buf);
        au_inflate_free(s->z);
        return false;
    }
    return true;
}

static void zstream_close(ZStream *s)
{
    au_inflate_free(s->z);
    free(s->in_buf);
    free(s->out_buf);
    memset(s, 0, sizeof *s);
}

static bool zstream_fill(ZStream *s)
{
    s->out_pos = 0;
    s->out_n = 0;
    while (s->out_n == 0 && !s->eof_done && !s->err) {
        if (s->in_n == 0 && s->remain_in > 0) {
            long want = (s->remain_in > kBufSize) ? kBufSize : (long)s->remain_in;
            OSErr e = FSRead(s->ref, &want, s->in_buf);
            if ((e != noErr && e != eofErr) || want <= 0) {
                s->err = true;
                return false;
            }
            s->remain_in -= (uint32_t)want;
            s->in_p = s->in_buf;
            s->in_n = (size_t)want;
        }
        uint8_t *op = s->out_buf;
        size_t ol = kBufSize;
        size_t before_in = s->in_n;
        AuCodecStatus st = au_inflate_run(s->z, &s->in_p, &s->in_n, &op, &ol);
        s->out_n = kBufSize - ol;
        if (st == AU_CODEC_DONE) {
            s->eof_done = true;
            return s->out_n > 0;
        }
        if (st == AU_CODEC_ERROR) {
            s->err = true;
            return false;
        }
        if (s->out_n == 0 && s->in_n == before_in && s->remain_in == 0) {
            s->err = true;
            return false;
        }
    }
    return s->out_n > 0;
}

static bool zstream_read_exact(ZStream *s, void *dst, size_t n)
{
    uint8_t *p = (uint8_t *)dst;
    while (n > 0) {
        if (s->out_pos >= s->out_n) {
            if (!zstream_fill(s))
                return false;
        }
        size_t avail = s->out_n - s->out_pos;
        size_t take = avail < n ? avail : n;
        memcpy(p, s->out_buf + s->out_pos, take);
        s->out_pos += take;
        p += take;
        n -= take;
    }
    return true;
}

static bool zstream_verify_end(ZStream *s)
{
    while (!s->eof_done && !s->err) {
        zstream_fill(s);
    }
    return s->eof_done && !s->err;
}

/* ---- HFS Folder & File Helpers ---- */

static bool find_subdir_id(short vref, long parent_id, const unsigned char *pname, long *out_id)
{
    CInfoPBRec pb;
    Str255 name;
    memcpy(name, pname, (size_t)pname[0] + 1u);
    memset(&pb, 0, sizeof pb);
    pb.dirInfo.ioNamePtr = name;
    pb.dirInfo.ioVRefNum = vref;
    pb.dirInfo.ioDrDirID = parent_id;
    pb.dirInfo.ioFDirIndex = 0;
    if (PBGetCatInfoSync(&pb) == noErr && (pb.dirInfo.ioFlAttrib & 0x10) != 0) {
        *out_id = pb.dirInfo.ioDrDirID;
        return true;
    }
    return false;
}

static OSErr ensure_subdir(short vref, long parent_id, const char *comp, long *out_id)
{
    Str255 pname;
    to_pstr(comp, pname);
    if (find_subdir_id(vref, parent_id, pname, out_id))
        return noErr;
    FSSpec dspec;
    OSErr err = FSMakeFSSpec(vref, parent_id, pname, &dspec);
    if (err != noErr && err != fnfErr)
        return err;
    err = FSpDirCreate(&dspec, smSystemScript, out_id);
    if (err == dupFNErr && find_subdir_id(vref, parent_id, pname, out_id))
        return noErr;
    return err;
}

static OSErr create_target_file(short vref, long root_dir, const char *hfs_rel, bool is_text, short *out_ref)
{
    long cur_dir = root_dir;
    const char *p = hfs_rel;
    while (*p == ':')
        p++;

    for (;;) {
        const char *colon = strchr(p, ':');
        if (!colon)
            break;
        size_t len = (size_t)(colon - p);
        if (len > 0 && len < 64) {
            char comp[64];
            memcpy(comp, p, len);
            comp[len] = 0;
            long next_dir = 0;
            OSErr err = ensure_subdir(vref, cur_dir, comp, &next_dir);
            if (err != noErr)
                return err;
            cur_dir = next_dir;
        }
        p = colon + 1;
    }

    Str255 fname;
    to_pstr(p, fname);
    FSSpec fspec;
    OSErr err = FSMakeFSSpec(vref, cur_dir, fname, &fspec);
    if (err == noErr)
        (void)FSpDelete(&fspec);
    else if (err != fnfErr)
        return err;

    OSType creator = is_text ? (OSType)'ttxt' : (OSType)'FMAC';
    OSType ftype = is_text ? (OSType)'TEXT' : (OSType)'DATA';
    err = FSpCreate(&fspec, creator, ftype, smSystemScript);
    if (err != noErr)
        return err;
    return FSpOpenDF(&fspec, fsWrPerm, out_ref);
}

/* ---- Main Installer Flow ---- */

int main(void)
{
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    if (Alert(kAlertConfirm, NULL) != 1)
        return 0;

    ProcessSerialNumber cur;
    FSSpec self_spec;
    ProcessInfoRec info;
    memset(&info, 0, sizeof info);
    info.processInfoLength = sizeof info;
    info.processAppSpec = &self_spec;
    if (GetCurrentProcess(&cur) != noErr || GetProcessInformation(&cur, &info) != noErr) {
        show_alert(kAlertError, "Could not locate installer application file.");
        return 1;
    }

    short self_ref = 0;
    if (FSpOpenDF(&self_spec, fsRdPerm, &self_ref) != noErr) {
        show_alert(kAlertError, "Could not open installer data fork.");
        return 1;
    }

    long eof = 0;
    if (GetEOF(self_ref, &eof) != noErr || eof < 16) {
        FSClose(self_ref);
        show_alert(kAlertError, "Installer payload missing or truncated.");
        return 1;
    }

    uint8_t trailer[16];
    long tcnt = 16;
    if (SetFPos(self_ref, fsFromStart, eof - 16) != noErr || FSRead(self_ref, &tcnt, trailer) != noErr || tcnt != 16 ||
        memcmp(trailer, "FMTR", 4) != 0) {
        FSClose(self_ref);
        show_alert(kAlertError, "Installer archive trailer not found (corrupt download?).");
        return 1;
    }

    uint32_t payload_off = rd32_be(trailer + 4);
    uint32_t payload_len = rd32_be(trailer + 8);
    uint32_t total_uncomp = rd32_be(trailer + 12);

    if ((uint64_t)payload_off + (uint64_t)payload_len + 16ULL > (uint64_t)eof) {
        FSClose(self_ref);
        show_alert(kAlertError, "Installer payload bounds invalid.");
        return 1;
    }

    ZStream zs;
    if (!zstream_init(&zs, self_ref, payload_off, payload_len)) {
        FSClose(self_ref);
        show_alert(kAlertError, "Out of memory initializing decompressor.");
        return 1;
    }

    uint8_t hdr[12];
    if (!zstream_read_exact(&zs, hdr, 12) || memcmp(hdr, "FMPK", 4) != 0) {
        zstream_close(&zs);
        FSClose(self_ref);
        show_alert(kAlertError, "Corrupt compressed archive header.");
        return 1;
    }
    uint32_t total_files = rd32_be(hdr + 4);
    uint32_t hdr_bytes = rd32_be(hdr + 8);
    if (hdr_bytes > 0)
        total_uncomp = hdr_bytes;

    uint8_t *copy_buf = (uint8_t *)malloc(kBufSize);
    if (!copy_buf) {
        zstream_close(&zs);
        FSClose(self_ref);
        show_alert(kAlertError, "Out of memory allocating write buffer.");
        return 1;
    }

    open_progress_window();
    uint32_t done_bytes = 0;
    char err_msg[256];
    err_msg[0] = 0;

    for (uint32_t fi = 0; fi < total_files; fi++) {
        uint8_t eh[7];
        if (!zstream_read_exact(&zs, eh, 7)) {
            snprintf(err_msg, sizeof err_msg, "Archive stream truncated at file %lu.", (unsigned long)(fi + 1));
            break;
        }
        bool is_text = (eh[0] & 1u) != 0;
        uint16_t plen = rd16_be(eh + 1);
        uint32_t fsize = rd32_be(eh + 3);
        if (plen == 0 || plen >= 250) {
            snprintf(err_msg, sizeof err_msg, "Invalid path length (%u) in archive.", (unsigned)plen);
            break;
        }
        char rel[256];
        if (!zstream_read_exact(&zs, rel, plen)) {
            snprintf(err_msg, sizeof err_msg, "Archive truncated reading filename.");
            break;
        }
        rel[plen] = 0;

        pump_events(rel, fi + 1, total_files, done_bytes, total_uncomp, fi == 0);
        if (g_cancelled) {
            snprintf(err_msg, sizeof err_msg, "Installation cancelled by user.");
            break;
        }

        short out_ref = 0;
        OSErr oerr = create_target_file(self_spec.vRefNum, self_spec.parID, rel, is_text, &out_ref);
        if (oerr != noErr) {
            snprintf(err_msg, sizeof err_msg, "Could not create %s (Mac OS error %d). Check free disk space.", rel,
                     (int)oerr);
            break;
        }

        uint32_t rem = fsize;
        while (rem > 0) {
            size_t chunk = rem > kBufSize ? kBufSize : (size_t)rem;
            if (!zstream_read_exact(&zs, copy_buf, chunk)) {
                snprintf(err_msg, sizeof err_msg, "Decompression failed on %s.", rel);
                break;
            }
            long wc = (long)chunk;
            OSErr werr = FSWrite(out_ref, &wc, copy_buf);
            if (werr != noErr || wc != (long)chunk) {
                snprintf(err_msg, sizeof err_msg, "Write failed on %s (error %d — disk full?).", rel, (int)werr);
                break;
            }
            rem -= (uint32_t)chunk;
            done_bytes += (uint32_t)chunk;
            pump_events(rel, fi + 1, total_files, done_bytes, total_uncomp, false);
            if (g_cancelled) {
                snprintf(err_msg, sizeof err_msg, "Installation cancelled by user.");
                break;
            }
        }
        FSClose(out_ref);
        if (err_msg[0])
            break;
    }

    if (!err_msg[0] && !zstream_verify_end(&zs)) {
        snprintf(err_msg, sizeof err_msg, "Checksum verification failed at end of archive.");
    }

    if (!err_msg[0])
        pump_events("Complete!", total_files, total_files, total_uncomp, total_uncomp, true);

    free(copy_buf);
    zstream_close(&zs);
    FSClose(self_ref);

    if (g_win) {
        DisposeWindow(g_win);
        g_win = NULL;
    }

    if (err_msg[0]) {
        show_alert(kAlertError, err_msg);
        return 1;
    }

    char done_msg[256];
    snprintf(done_msg, sizeof done_msg,
             "Installed %lu files into Data/ and Mods/!\r\rPlace FunkyMac in this folder and double-click it to play.",
             (unsigned long)total_files);
    show_alert(kAlertDone, done_msg);
    return 0;
}
