/* Native Mac OS 9 Sound Manager + PS1 SPU-ADPCM (.VAG / interleaved VAGi) mixer.
 *
 * Uses dynamic InterfaceLib Sound Manager bindings with interrupt-safe 4-buffer
 * double-buffered PCM streaming (zero QuickTime required) and tracks exact played
 * samples for rock-solid FNF note synchronization. */
#include "mac_sys.h"
#include "../audio.h"
#include "../io.h"
#include "../main.h"

#include <stdlib.h>
#include <string.h>

extern pascal OSErr HoldMemory(void *address, unsigned long count);
extern pascal OSErr UnholdMemory(void *address, unsigned long count);

enum {
    kAudSampleRate = 44100,
    kAudHwBufs = 4,
    kAudHwFrames = 2048, /* ~46 ms per buffer at 44.1 kHz */
    kMaxStreamCh = 8,
    kMaxSfxSlots = 32,
    kMaxSfxVoices = 8,

    kRecSampledSynth = 5,
    kRecInitStereo = 0x00C0L,
    kRecQuietCmd = 3,
    kRecFlushCmd = 4,
    kRecCallBackCmd = 13,
    kRecBufferCmd = 81,
    kRecExtSH = 0xFF,
    kRecMiddleC = 60,
    kRecSndCbProcInfo = 0x000003C0UL,
    kRecPowerPCISA = 1
};

typedef struct FmSndCommand {
    uint16_t cmd;
    int16_t param1;
    int32_t param2;
} FmSndCommand;

typedef struct __attribute__((packed)) FmExtSoundHeader {
    Ptr samplePtr;
    uint32_t numChannels;
    uint32_t sampleRate;
    uint32_t loopStart;
    uint32_t loopEnd;
    uint8_t encode;
    uint8_t baseFrequency;
    uint32_t numFrames;
    uint8_t AIFFSampleRate[10];
    Ptr markerChunk;
    Ptr instrumentChunks;
    Ptr AESRecording;
    uint16_t sampleSize;
    uint16_t futureUse1;
    uint32_t futureUse2;
    uint32_t futureUse3;
    uint32_t futureUse4;
} FmExtSoundHeader;

_Static_assert(sizeof(FmExtSoundHeader) == 64, "FmExtSoundHeader must be 64 bytes");
_Static_assert(offsetof(FmExtSoundHeader, numFrames) == 22, "FmExtSoundHeader.numFrames must be at offset 22");
_Static_assert(offsetof(FmExtSoundHeader, sampleSize) == 48, "FmExtSoundHeader.sampleSize must be at offset 48");

typedef void *FmSndChanPtr;
typedef void *FmUPP;

typedef pascal OSErr (*SndNewChannelFn)(FmSndChanPtr *chan, short synth, long init, FmUPP userRoutine);
typedef pascal OSErr (*SndDisposeChannelFn)(FmSndChanPtr chan, Boolean quietNow);
typedef pascal OSErr (*SndDoCommandFn)(FmSndChanPtr chan, const FmSndCommand *cmd, Boolean noWait);
typedef pascal OSErr (*SndDoImmediateFn)(FmSndChanPtr chan, const FmSndCommand *cmd);
typedef pascal FmUPP (*NewRoutineDescFn)(void *theProc, uint32_t theProcInfo, int8_t theISA);
typedef pascal void (*DisposeRoutineDescFn)(FmUPP theProcPtr);

static struct {
    bool tried, ok;
    SndNewChannelFn SndNewChannel;
    SndDisposeChannelFn SndDisposeChannel;
    SndDoCommandFn SndDoCommand;
    SndDoImmediateFn SndDoImmediate;
    NewRoutineDescFn NewRoutineDescriptor;
    DisposeRoutineDescFn DisposeRoutineDescriptor;
} SND;

typedef struct CbState {
    volatile uint32_t done_mask;
    volatile uint32_t played_frames;
    volatile uint32_t generation;
    uint32_t reserved;
} CbState;

static CbState *volatile g_cb = NULL;

static void barrier(void)
{
#if defined(__powerpc__) || defined(__ppc__)
    __asm__ __volatile__("sync" ::: "memory");
#else
    __asm__ __volatile__("" ::: "memory");
#endif
}

static pascal void snd_cb(FmSndChanPtr chan, FmSndCommand *cmd)
{
    (void)chan;
    CbState *st = g_cb;
    if (!st || !cmd)
        return;
    uint32_t gen = (uint32_t)((uint16_t)cmd->param1 >> 4);
    uint32_t slot = (uint32_t)((uint16_t)cmd->param1 & 0x0Fu);
    if (gen != st->generation || slot >= kAudHwBufs)
        return;
    st->played_frames += (uint32_t)cmd->param2;
    st->done_mask |= (1u << slot);
    barrier();
}

static Ptr find_sym(ConnectionID conn, const unsigned char *name)
{
    Ptr sym = NULL;
    SymClass cls;
    if (FindSymbol(conn, (ConstStr255Param)name, &sym, &cls) != noErr)
        return NULL;
    return sym;
}

static bool snd_bind(void)
{
    if (SND.tried)
        return SND.ok;
    SND.tried = true;
    ConnectionID conn;
    Ptr main_addr = NULL;
    Str255 err;
    if (GetSharedLibrary((ConstStr63Param) "\pInterfaceLib", kPowerPCArch, kReferenceCFrag, &conn, &main_addr, err) !=
        noErr)
        return false;
    SND.SndNewChannel = (SndNewChannelFn)find_sym(conn, (const unsigned char *)"\pSndNewChannel");
    SND.SndDisposeChannel = (SndDisposeChannelFn)find_sym(conn, (const unsigned char *)"\pSndDisposeChannel");
    SND.SndDoCommand = (SndDoCommandFn)find_sym(conn, (const unsigned char *)"\pSndDoCommand");
    SND.SndDoImmediate = (SndDoImmediateFn)find_sym(conn, (const unsigned char *)"\pSndDoImmediate");
    SND.NewRoutineDescriptor = (NewRoutineDescFn)find_sym(conn, (const unsigned char *)"\pNewRoutineDescriptor");
    SND.DisposeRoutineDescriptor =
        (DisposeRoutineDescFn)find_sym(conn, (const unsigned char *)"\pDisposeRoutineDescriptor");
    SND.ok = SND.SndNewChannel && SND.SndDisposeChannel && SND.SndDoCommand && SND.SndDoImmediate &&
             SND.NewRoutineDescriptor && SND.DisposeRoutineDescriptor;
    return SND.ok;
}

/* ---- PS1 SPU-ADPCM decoder (16 bytes -> 28 PCM samples) ---- */

static const int kAdpcmF0[5] = {0, 60, 115, 98, 122};
static const int kAdpcmF1[5] = {0, 0, -52, -55, -60};

static void decode_spu_block(const uint8_t blk[16], int16_t out[28], int *s1, int *s2)
{
    int shift = blk[0] & 0x0F;
    if (shift > 12)
        shift = 9;
    int filt = (blk[0] >> 4) & 0x07;
    if (filt > 4)
        filt = 0;
    int f0 = kAdpcmF0[filt];
    int f1 = kAdpcmF1[filt];
    int p1 = *s1, p2 = *s2;

    for (int i = 0; i < 14; i++) {
        uint8_t byte = blk[2 + i];
        int nib[2] = {(int)(byte & 0x0F), (int)((byte >> 4) & 0x0F)};
        for (int k = 0; k < 2; k++) {
            int n = nib[k];
            if (n >= 8)
                n -= 16;
            int s = (n << 12) >> shift;
            s += (p1 * f0 + p2 * f1 + 32) >> 6;
            if (s > 32767)
                s = 32767;
            else if (s < -32768)
                s = -32768;
            out[i * 2 + k] = (int16_t)s;
            p2 = p1;
            p1 = s;
        }
    }
    *s1 = p1;
    *s2 = p2;
}

/* ---- Stream & SFX state ---- */

typedef struct SfxBank {
    int16_t *pcm;
    uint32_t frames;
} SfxBank;

typedef struct SfxVoice {
    bool active;
    uint32_t sfx_idx;
    uint32_t pos;
    int vol; /* 0..0x3FFF */
} SfxVoice;

static struct {
    FmSndChanPtr chan;
    FmUPP upp;
    CbState *cb;
    bool slot_busy[kAudHwBufs];
    FmExtSoundHeader hdrs[kAudHwBufs];
    int16_t *hw_pcm[kAudHwBufs];

    /* Music stream */
    short file_ref;
    bool loaded;
    bool playing;
    bool loop;
    uint32_t sample_rate;
    uint32_t interleave;
    uint32_t num_channels;
    uint32_t total_samples;
    uint32_t total_chunks;
    uint32_t cur_chunk;
    uint32_t chunk_sample_pos;
    uint32_t chunk_samples;

    uint8_t *chunk_raw;
    size_t chunk_raw_cap;
    int16_t *ch_pcm[kMaxStreamCh];
    size_t ch_pcm_cap;
    int adpcm_s1[kMaxStreamCh];
    int adpcm_s2[kMaxStreamCh];
    uint16_t vol_l[kMaxStreamCh];
    uint16_t vol_r[kMaxStreamCh];

    /* Clock tracking */
    uint64_t stream_queued_samples;
    uint64_t hw_played_frames;
    uint32_t last_seen_played;
    unsigned long last_tick_sync;
    uint32_t resample_acc;

    /* SFX bank */
    SfxBank sfx[kMaxSfxSlots];
    uint32_t sfx_count;
    SfxVoice voices[kMaxSfxVoices];
} g_aud;

static void close_stream_file(void)
{
    if (g_aud.file_ref) {
        FSClose(g_aud.file_ref);
        g_aud.file_ref = 0;
    }
    g_aud.loaded = false;
    g_aud.playing = false;
}

static void flush_hw(void)
{
    if (g_aud.cb) {
        g_aud.cb->generation = (g_aud.cb->generation + 1u) & 0x0FFFu;
        if (g_aud.cb->generation == 0)
            g_aud.cb->generation = 1;
        g_aud.cb->done_mask = 0;
        g_aud.cb->played_frames = 0;
        barrier();
    }
    g_aud.last_seen_played = 0;
    g_aud.last_tick_sync = TickCount();
    for (int i = 0; i < kAudHwBufs; i++)
        g_aud.slot_busy[i] = false;
    if (g_aud.chan && SND.ok) {
        FmSndCommand fcmd = {kRecFlushCmd, 0, 0};
        FmSndCommand qcmd = {kRecQuietCmd, 0, 0};
        SND.SndDoImmediate(g_aud.chan, &fcmd);
        SND.SndDoImmediate(g_aud.chan, &qcmd);
    }
}

void Audio_ClearAlloc(void)
{
    for (uint32_t i = 0; i < g_aud.sfx_count; i++) {
        free(g_aud.sfx[i].pcm);
        g_aud.sfx[i].pcm = NULL;
        g_aud.sfx[i].frames = 0;
    }
    g_aud.sfx_count = 0;
    memset(g_aud.voices, 0, sizeof g_aud.voices);
}

void Audio_ResetChannels(void)
{
    for (int i = 0; i < kMaxStreamCh; i++) {
        g_aud.vol_l[i] = (i & 1) ? 0x0000 : 0x3FFF;
        g_aud.vol_r[i] = (i & 1) ? 0x3FFF : 0x0000;
    }
}

void Audio_Init(void)
{
    memset(&g_aud, 0, sizeof g_aud);
    Audio_ResetChannels();
    if (!snd_bind())
        return;

    g_aud.cb = (CbState *)calloc(1, sizeof(CbState));
    g_aud.cb->generation = 1;
    (void)HoldMemory(g_aud.cb, sizeof(CbState));
    g_cb = g_aud.cb;

    g_aud.upp = SND.NewRoutineDescriptor((void *)snd_cb, kRecSndCbProcInfo, kRecPowerPCISA);
    if (SND.SndNewChannel(&g_aud.chan, kRecSampledSynth, kRecInitStereo, g_aud.upp) != noErr) {
        g_aud.chan = NULL;
        return;
    }
    for (int i = 0; i < kAudHwBufs; i++) {
        g_aud.hw_pcm[i] = (int16_t *)calloc((size_t)kAudHwFrames * 2u, sizeof(int16_t));
        memset(&g_aud.hdrs[i], 0, sizeof g_aud.hdrs[i]);
        g_aud.hdrs[i].samplePtr = (Ptr)g_aud.hw_pcm[i];
        g_aud.hdrs[i].numChannels = 2;
        g_aud.hdrs[i].sampleRate = ((uint32_t)kAudSampleRate << 16);
        g_aud.hdrs[i].encode = kRecExtSH;
        g_aud.hdrs[i].baseFrequency = kRecMiddleC;
        g_aud.hdrs[i].sampleSize = 16;
    }
}

static bool decode_next_chunk(void)
{
    if (!g_aud.loaded || !g_aud.file_ref)
        return false;
    if (g_aud.cur_chunk >= g_aud.total_chunks) {
        if (!g_aud.loop) {
            g_aud.playing = false;
            return false;
        }
        g_aud.cur_chunk = 0;
        memset(g_aud.adpcm_s1, 0, sizeof g_aud.adpcm_s1);
        memset(g_aud.adpcm_s2, 0, sizeof g_aud.adpcm_s2);
        SetFPos(g_aud.file_ref, fsFromStart, 2048);
    }

    size_t chunk_bytes = (size_t)g_aud.interleave * (size_t)g_aud.num_channels;
    long to_read = (long)chunk_bytes;
    OSErr err = FSRead(g_aud.file_ref, &to_read, g_aud.chunk_raw);
    if ((err != noErr && err != eofErr) || to_read <= 0) {
        g_aud.playing = false;
        return false;
    }
    if ((size_t)to_read < chunk_bytes)
        memset(g_aud.chunk_raw + to_read, 0, chunk_bytes - (size_t)to_read);

    uint32_t blocks = g_aud.interleave / 16u;
    for (uint32_t ch = 0; ch < g_aud.num_channels; ch++) {
        const uint8_t *src = g_aud.chunk_raw + (size_t)ch * g_aud.interleave;
        int16_t *dst = g_aud.ch_pcm[ch];
        for (uint32_t b = 0; b < blocks; b++)
            decode_spu_block(src + b * 16u, dst + b * 28u, &g_aud.adpcm_s1[ch], &g_aud.adpcm_s2[ch]);
    }

    g_aud.cur_chunk++;
    g_aud.chunk_samples = blocks * 28u;
    g_aud.chunk_sample_pos = 0;
    return true;
}

static void mix_hw_buffer(int16_t *dst, int frames)
{
    uint32_t rate = g_aud.sample_rate ? g_aud.sample_rate : kAudSampleRate;
    for (int i = 0; i < frames; i++) {
        int32_t acc_l = 0, acc_r = 0;

        if (g_aud.playing) {
            if (g_aud.chunk_sample_pos >= g_aud.chunk_samples) {
                if (!decode_next_chunk()) {
                    /* Stream ended */
                }
            }
            if (g_aud.playing && g_aud.chunk_sample_pos < g_aud.chunk_samples) {
                uint32_t sp = g_aud.chunk_sample_pos;
                for (uint32_t ch = 0; ch < g_aud.num_channels; ch++) {
                    int32_t s = g_aud.ch_pcm[ch][sp];
                    acc_l += (s * (int32_t)g_aud.vol_l[ch]) >> 14;
                    acc_r += (s * (int32_t)g_aud.vol_r[ch]) >> 14;
                }
                g_aud.resample_acc += rate;
                while (g_aud.resample_acc >= kAudSampleRate) {
                    g_aud.resample_acc -= kAudSampleRate;
                    g_aud.chunk_sample_pos++;
                    g_aud.stream_queued_samples++;
                }
            }
        }

        for (int v = 0; v < kMaxSfxVoices; v++) {
            SfxVoice *sv = &g_aud.voices[v];
            if (!sv->active)
                continue;
            const SfxBank *sb = &g_aud.sfx[sv->sfx_idx];
            if (sv->pos >= sb->frames) {
                sv->active = false;
                continue;
            }
            int32_t s = ((int32_t)sb->pcm[sv->pos++] * sv->vol) >> 14;
            acc_l += s;
            acc_r += s;
        }

        if (acc_l > 32767) acc_l = 32767;
        else if (acc_l < -32768) acc_l = -32768;
        if (acc_r > 32767) acc_r = 32767;
        else if (acc_r < -32768) acc_r = -32768;
        dst[i * 2] = (int16_t)acc_l;
        dst[i * 2 + 1] = (int16_t)acc_r;
    }
}

bool Audio_FeedStream(void)
{
    if (!g_aud.chan || !SND.ok || !g_aud.cb)
        return false;

    uint32_t mask = g_aud.cb->done_mask;
    if (mask) {
        g_aud.cb->done_mask = 0;
        for (int i = 0; i < kAudHwBufs; i++) {
            if (mask & (1u << i))
                g_aud.slot_busy[i] = false;
        }
    }
    uint32_t pf = g_aud.cb->played_frames;
    if (pf != g_aud.last_seen_played) {
        g_aud.hw_played_frames += (uint32_t)(pf - g_aud.last_seen_played);
        g_aud.last_seen_played = pf;
        g_aud.last_tick_sync = TickCount();
    }

    bool any_sfx = false;
    for (int v = 0; v < kMaxSfxVoices; v++) {
        if (g_aud.voices[v].active) {
            any_sfx = true;
            break;
        }
    }
    if (!g_aud.playing && !any_sfx)
        return false;

    for (int i = 0; i < kAudHwBufs; i++) {
        if (g_aud.slot_busy[i])
            continue;
        mix_hw_buffer(g_aud.hw_pcm[i], kAudHwFrames);
        g_aud.hdrs[i].numFrames = kAudHwFrames;

        FmSndCommand bcmd = {kRecBufferCmd, 0, (int32_t)(uintptr_t)&g_aud.hdrs[i]};
        FmSndCommand ccmd = {kRecCallBackCmd, (int16_t)((g_aud.cb->generation << 4) | (uint32_t)i), kAudHwFrames};
        if (SND.SndDoCommand(g_aud.chan, &bcmd, true) == noErr) {
            SND.SndDoCommand(g_aud.chan, &ccmd, true);
            g_aud.slot_busy[i] = true;
        }
    }
    return false;
}

void Audio_LoadStream(const char *path, bool loop)
{
    Audio_DestroyStream();
    Audio_ClearAlloc();

    short ref = 0;
    long sz = 0;
    if (!Mac9_OpenAssetFile(path, &ref, &sz) || sz < 2048) {
        if (ref)
            FSClose(ref);
        snprintf(error_msg, sizeof error_msg, "[Audio_LoadStream] Could not open %s", path ? path : "(null)");
        ErrorLock();
        return;
    }

    uint8_t hdr[64];
    long cnt = 64;
    FSRead(ref, &cnt, hdr);
    SetFPos(ref, fsFromStart, 2048);

    uint32_t interleave = fm_rd32_le(hdr + 8);
    uint32_t ch_size = fm_rd32_be(hdr + 12);
    uint32_t rate = fm_rd32_be(hdr + 16);
    uint16_t ch = fm_rd16_le(hdr + 30);
    if (ch == 0)
        ch = 2;
    if (ch > kMaxStreamCh)
        ch = kMaxStreamCh;
    if (interleave < 16 || interleave > 65536)
        interleave = 2048;
    if (rate < 8000 || rate > 48000)
        rate = 44100;

    g_aud.file_ref = ref;
    g_aud.loaded = true;
    g_aud.playing = false;
    g_aud.loop = loop;
    g_aud.sample_rate = rate;
    g_aud.interleave = interleave;
    g_aud.num_channels = ch;
    g_aud.total_samples = (ch_size / 16u) * 28u;
    g_aud.total_chunks = (ch_size + interleave - 1u) / interleave;
    g_aud.cur_chunk = 0;
    g_aud.chunk_samples = 0;
    g_aud.chunk_sample_pos = 0;
    g_aud.stream_queued_samples = 0;
    g_aud.hw_played_frames = 0;
    g_aud.resample_acc = 0;
    memset(g_aud.adpcm_s1, 0, sizeof g_aud.adpcm_s1);
    memset(g_aud.adpcm_s2, 0, sizeof g_aud.adpcm_s2);

    Audio_ResetChannels();

    size_t raw_need = (size_t)interleave * (size_t)ch;
    if (raw_need > g_aud.chunk_raw_cap) {
        free(g_aud.chunk_raw);
        g_aud.chunk_raw = (uint8_t *)malloc(raw_need);
        g_aud.chunk_raw_cap = raw_need;
    }
    size_t pcm_need = (size_t)(interleave / 16u) * 28u;
    if (pcm_need > g_aud.ch_pcm_cap) {
        for (int i = 0; i < kMaxStreamCh; i++) {
            free(g_aud.ch_pcm[i]);
            g_aud.ch_pcm[i] = (int16_t *)malloc(pcm_need * sizeof(int16_t));
        }
        g_aud.ch_pcm_cap = pcm_need;
    }
}

void Audio_StartStream(bool resume)
{
    if (!g_aud.loaded)
        return;
    if (!resume) {
        flush_hw();
        g_aud.cur_chunk = 0;
        g_aud.chunk_samples = 0;
        g_aud.chunk_sample_pos = 0;
        g_aud.stream_queued_samples = 0;
        g_aud.hw_played_frames = 0;
        g_aud.resample_acc = 0;
        memset(g_aud.adpcm_s1, 0, sizeof g_aud.adpcm_s1);
        memset(g_aud.adpcm_s2, 0, sizeof g_aud.adpcm_s2);
        SetFPos(g_aud.file_ref, fsFromStart, 2048);
    } else {
        g_aud.last_tick_sync = TickCount();
    }
    g_aud.playing = true;
    Audio_FeedStream();
}

void Audio_StopStream(void)
{
    g_aud.playing = false;
    flush_hw();
}

void Audio_DestroyStream(void)
{
    flush_hw();
    close_stream_file();
}

bool Audio_IsPlaying(void) { return g_aud.playing; }

uint64_t Audio_GetTime(int unit)
{
    if (!g_aud.loaded || g_aud.sample_rate == 0)
        return 0;
    uint64_t frames = g_aud.hw_played_frames;
    if (g_aud.playing) {
        unsigned long dt = TickCount() - g_aud.last_tick_sync;
        frames += ((uint64_t)dt * (uint64_t)kAudSampleRate) / 60ULL;
    }
    return (frames * (uint64_t)unit) / (uint64_t)kAudSampleRate;
}

uint32_t Audio_GetInitialTime(void)
{
    if (g_aud.sample_rate != 0)
        return g_aud.total_samples / g_aud.sample_rate;
    return 0;
}

void Audio_SetVolume(uint8_t i, uint16_t vol_left, uint16_t vol_right)
{
    if (i < kMaxStreamCh) {
        g_aud.vol_l[i] = vol_left;
        g_aud.vol_r[i] = vol_right;
    }
}

uint32_t Audio_LoadVAGData(uint32_t *sound, uint32_t sound_size)
{
    if (!sound || sound_size < 16 || g_aud.sfx_count >= kMaxSfxSlots)
        return 0;
    uint32_t blocks = sound_size / 16u;
    uint32_t frames = blocks * 28u;
    int16_t *pcm = (int16_t *)malloc((size_t)frames * sizeof(int16_t));
    if (!pcm)
        return 0;
    int s1 = 0, s2 = 0;
    const uint8_t *src = (const uint8_t *)sound;
    for (uint32_t b = 0; b < blocks; b++)
        decode_spu_block(src + b * 16u, pcm + b * 28u, &s1, &s2);
    uint32_t idx = g_aud.sfx_count++;
    g_aud.sfx[idx].pcm = pcm;
    g_aud.sfx[idx].frames = frames;
    return idx + 1u;
}

uint32_t Audio_LoadSound(const char *path)
{
    CdlFILE f;
    IO_FindFile(&f, path);
    IO_Data data = IO_ReadFile(&f);
    if (!data || f.size <= 48) {
        free(data);
        return 0;
    }
    uint32_t handle = Audio_LoadVAGData((uint32_t *)((uint8_t *)data + 48), f.size - 48);
    free(data);
    return handle;
}

void Audio_PlaySoundOnChannel(uint32_t addr, uint32_t channel, int volume)
{
    (void)channel;
    Audio_PlaySound(addr, volume);
}

void Audio_PlaySound(uint32_t addr, int volume)
{
    if (addr == 0 || addr > g_aud.sfx_count)
        return;
    for (int i = 0; i < kMaxSfxVoices; i++) {
        if (!g_aud.voices[i].active) {
            g_aud.voices[i].active = true;
            g_aud.voices[i].sfx_idx = addr - 1u;
            g_aud.voices[i].pos = 0;
            g_aud.voices[i].vol = volume;
            return;
        }
    }
    g_aud.voices[0].active = true;
    g_aud.voices[0].sfx_idx = addr - 1u;
    g_aud.voices[0].pos = 0;
    g_aud.voices[0].vol = volume;
}
