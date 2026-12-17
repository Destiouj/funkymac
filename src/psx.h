/*
  This Source Code Form is subject to the terms of the Mozilla Public
  License, v. 2.0. If a copy of the MPL was not distributed with this
  file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef PSXF_GUARD_PSX_H
#define PSXF_GUARD_PSX_H

extern int my_argc;
extern char **my_argv;

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Portable PS1 compatibility types for Mac OS 9 (PPC) and host builds */
#ifndef F_CPU
#define F_CPU 33868800u
#endif

typedef struct
{
    int16_t x, y;
    int16_t w, h;
} RECT;

typedef struct
{
    int16_t x, y;
} POINT;

typedef struct
{
    RECT disp;
    RECT screen;
    uint8_t isinter;
    uint8_t isrgb24;
    uint8_t pad0, pad1;
} DISPENV;

typedef struct
{
    RECT clip;
    int16_t ofs[2];
    RECT tw;
    uint16_t tpage;
    uint8_t dtd;
    uint8_t dfe;
    uint8_t isbg;
    uint8_t r0, g0, b0;
} DRAWENV;

typedef struct
{
    uint32_t pos;
    uint32_t size;
    char name[128];
} CdlFILE;

/* Little-endian readers (PS1 assets are little-endian; PowerPC Mac OS 9 is big-endian) */
static inline uint16_t fm_rd16_le(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return (uint16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
}

static inline uint32_t fm_rd32_le(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static inline uint32_t fm_rd32_be(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

static inline uint16_t fm_bswap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

static inline uint32_t fm_bswap32(uint32_t v)
{
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) | ((v & 0x00FF0000u) >> 8) |
           ((v & 0xFF000000u) >> 24);
}

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define FUNKYMAC_BIG_ENDIAN 1
#elif defined(__powerpc__) || defined(__ppc__) || defined(__BIG_ENDIAN__)
#define FUNKYMAC_BIG_ENDIAN 1
#endif

static inline int FntPrint(int id, const char *fmt, ...)
{
    (void)id;
    (void)fmt;
    return 0;
}

#define MsgPrint FntPrint

#define sizeof_member(type, member) sizeof(((type *)0)->member)
#define COUNT_OF(x) (sizeof(x) / sizeof(0[x]))
#define COUNT_OF_MEMBER(type, member) (sizeof_member(type, member) / sizeof_member(type, member[0]))
#define TYPE_SIGNMIN(utype, stype) ((stype)((((utype)-1) >> 1) + 1))

/* Platform lifecycle functions */
void PSX_Init(void);
void PSX_Quit(void);
bool PSX_Running(void);

#endif
