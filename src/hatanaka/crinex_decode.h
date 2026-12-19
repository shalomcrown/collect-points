#ifndef POINT_COLLECTOR_CRINEX_DECODE_H
#define POINT_COLLECTOR_CRINEX_DECODE_H

/*
 * In-process Hatanaka (Compact RINEX / CRINEX) decoder.
 *
 * Port of CRX2RNX from RNXCMP (Hatanaka, Y. 2008, "A Compression Format and Tools
 * for GNSS Observation Data", Bulletin of the GSI of Japan 55, 21-30). Only the
 * decoding path is kept; it reads from `in`, writes the restored RINEX to `out`,
 * and never calls exit().
 *
 * Returns 0 on success, 2 on success with skipped epochs, 1 on error (message in err).
 */

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

int crinex_decode(FILE* in, FILE* out, char* err, size_t errLen);

#ifdef __cplusplus
}
#endif

#endif
