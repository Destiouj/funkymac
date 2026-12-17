/* The archive inside the FunkyMac installer: reading it.
 *
 * Portable C with no OS calls, adapted from Milla/Aura's proven Mac OS 9 SEA.
 * tools/make-sea.py writes the archive; installer/sea.c drives extraction on Mac OS 9. */
#ifndef FUNKYMAC_SEA_ARCHIVE_H
#define FUNKYMAC_SEA_ARCHIVE_H

#include "inflate.h"

enum {
    AU_SEA_DAMAGED = 1, /* the archive is not what the packer wrote */

    AU_SEA_TRAILER = 20,
    AU_SEA_MAX_PATH = 240,
    AU_SEA_IN = 16 * 1024,
    AU_SEA_OUT = 32 * 1024
};

typedef struct {
    void *ctx;
    int (*read)(void *ctx, void *to, uint32_t n);
    int (*write)(void *ctx, const void *from, uint32_t n);
} AuSeaIo;

typedef struct {
    unsigned char kind; /* 0 folder, 1 file */
    uint32_t type, creator;
    uint16_t flags;
    uint32_t created, modified;
    uint32_t data_len, data_clen, data_crc;
    uint32_t rsrc_len, rsrc_clen, rsrc_crc;
    unsigned char path[AU_SEA_MAX_PATH + 2];
} AuSeaEntry;

typedef struct {
    AuSeaIo io;
    uint32_t left;
    uint32_t entries;
    AuInflate *inflate;
    unsigned char *in, *out;
} AuSea;

int au_sea_trailer(const unsigned char trailer[AU_SEA_TRAILER], uint32_t fork_len, uint32_t *offset,
                   uint32_t *length, uint32_t *header_crc);

int au_sea_begin(AuSea *sea, const AuSeaIo *io, uint32_t length, uint32_t header_crc, AuInflate *inflate,
                 unsigned char *in, unsigned char *out, unsigned char folder[32], uint32_t *entries,
                 uint32_t *total);

int au_sea_next(AuSea *sea, AuSeaEntry *e);
int au_sea_fork(AuSea *sea, uint32_t len, uint32_t clen, uint32_t crc);
int au_sea_end(const AuSea *sea);

#endif
