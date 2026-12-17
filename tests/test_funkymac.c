/* Host unit tests for FunkyMac core endian helpers, fixed-point trig, and animation engine. */
#include "psx.h"
#include "mutil.h"
#include "random.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);      \
            exit(1);                                                          \
        }                                                                     \
    } while (0)

int my_argc = 0;
char **my_argv = NULL;

int main(void)
{
    uint8_t le16[2] = {0x34, 0x12};
    uint8_t le32[4] = {0x78, 0x56, 0x34, 0x12};
    uint8_t be32[4] = {0x12, 0x34, 0x56, 0x78};
    CHECK(fm_rd16_le(le16) == 0x1234u);
    CHECK(fm_rd32_le(le32) == 0x12345678u);
    CHECK(fm_rd32_be(be32) == 0x12345678u);
    CHECK(fm_bswap16(0x1234u) == 0x3412u);
    CHECK(fm_bswap32(0x12345678u) == 0x78563412u);

    CHECK(MUtil_Cos(0) > 200);
    CHECK(MUtil_Sin(0) == 0);
    CHECK(MUtil_Sin(64) > 200);

    RandomSeed(12345);
    int32_t r = RandomRange(10, 20);
    CHECK(r >= 10 && r <= 20);

    printf("test_funkymac: all checks passed.\n");
    return 0;
}
