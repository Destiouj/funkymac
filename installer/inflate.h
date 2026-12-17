/* Standalone streaming RFC 1951/1950/1952 inflate header for FunkyMac Data Installer. */
#ifndef FUNKYMAC_INFLATE_H
#define FUNKYMAC_INFLATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { AU_CODEC_OK, AU_CODEC_DONE, AU_CODEC_ERROR } AuCodecStatus;

typedef struct AuDecoder AuDecoder;
struct AuDecoder {
    AuCodecStatus (*run)(AuDecoder *d, const uint8_t **in, size_t *in_len, uint8_t **out, size_t *out_len);
    void (*free)(AuDecoder *d);
    const char *(*error)(const AuDecoder *d);
};

uint32_t au_codec_crc32(uint32_t crc, const void *data, size_t len);
uint32_t au_codec_adler32(uint32_t adler, const void *data, size_t len);

typedef enum {
    AU_INFLATE_RAW,
    AU_INFLATE_ZLIB,
    AU_INFLATE_GZIP,
    AU_INFLATE_HTTP_DEFLATE
} AuInflateFormat;

typedef struct AuInflate AuInflate;

AuInflate *au_inflate_new(AuInflateFormat fmt);
void au_inflate_free(AuInflate *z);
void au_inflate_reset(AuInflate *z);
AuCodecStatus au_inflate_run(AuInflate *z, const uint8_t **in, size_t *in_len, uint8_t **out, size_t *out_len);
const char *au_inflate_error(const AuInflate *z);
AuDecoder *au_inflate_decoder(AuInflateFormat fmt);
bool au_inflate_all(AuInflateFormat fmt, const void *in, size_t in_len, size_t max_out, uint8_t **out, size_t *out_len);

#endif
