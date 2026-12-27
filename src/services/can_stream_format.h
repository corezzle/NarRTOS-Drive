#pragma once
/** Canlı akış satırı — SAF. Masaüstü uygulaması (Corezzle CAN) bu biçimi okur:
 *  CAN,<ms>,<0xID 8 hane>,<ext 0|1>,<dlc>,<B0 B1 ...>\n */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define CAN_STREAM_LINE_MAX 64

/** @return yazılan bayt ('\n' dahil), sığmazsa 0 */
static inline size_t can_stream_format(char* out, size_t cap, uint32_t ms, uint32_t id,
                                       bool ext, const uint8_t* d, uint8_t dlc)
{
    if (dlc > 8) dlc = 8;
    if (cap < CAN_STREAM_LINE_MAX) return 0;
    int n = snprintf(out, cap, "CAN,%lu,0x%08lX,%u,%u,", (unsigned long)ms,
                     (unsigned long)id, ext ? 1u : 0u, (unsigned)dlc);
    for (uint8_t i = 0; i < dlc; i++)
        n += snprintf(out + n, cap - n, i ? " %02X" : "%02X", d[i]);
    out[n++] = '\n';
    return (size_t)n;
}
