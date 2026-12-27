/** @file can_dtc_codec.cpp  (bkz. header) */
#include "can_dtc_codec.h"
#include <string.h>

static const uint8_t REQ[8] = { 0x01, 0x03, 0, 0, 0, 0, 0, 0 };   /* 1 bayt: servis 03 */
static const uint8_t RPM[8] = { 0x02, 0x01, 0x0C, 0, 0, 0, 0, 0 };   /* servis 01, PID 0C */
static const uint8_t FC[8]  = { 0x30, 0x00, 0, 0, 0, 0, 0, 0 };   /* devam et, sınırsız blok */

void dtc_request(uint8_t d[8])      { memcpy(d, REQ, 8); }
void dtc_rpm_request(uint8_t d[8])  { memcpy(d, RPM, 8); }
void dtc_flow_control(uint8_t d[8]) { memcpy(d, FC, 8); }

bool dtc_tx_allowed(uint32_t id, const uint8_t d[8])
{
    if (id == DTC_REQ_ID) return memcmp(d, REQ, 8) == 0 || memcmp(d, RPM, 8) == 0;
    if (id >= DTC_RESP_BASE - 8 && id < DTC_RESP_BASE) return memcmp(d, FC, 8) == 0;
    return false;
}

bool dtc_rpm_parse(const uint8_t* d, uint8_t dlc, uint16_t* rpm_x4)
{
    if (dlc < 5 || d[0] != 0x04 || d[1] != 0x41 || d[2] != 0x0C) return false;
    *rpm_x4 = (uint16_t)(d[3] << 8 | d[4]);
    return true;
}

static dtc_event_t bitir(dtc_rx_t* r)
{
    r->active = false;
    /* 43 <adet> <kod: 2 bayt>... */
    if (r->len < 2 || r->buf[0] != 0x43 || r->len < 2 + 2 * r->buf[1]) return DTC_BROKEN;
    r->done = true;
    return DTC_DONE;
}

dtc_event_t dtc_feed(dtc_rx_t* r, const uint8_t* d, uint8_t dlc)
{
    if (r->done || dlc < 2) return DTC_NONE;
    uint8_t tur = d[0] >> 4;

    if (tur == 0) {                                   /* tek frame */
        uint8_t n = d[0] & 0x0F;
        if (n == 0 || n > 7 || n + 1 > dlc) return DTC_NONE;
        if (n >= 3 && d[1] == 0x7F) {
            if (d[2] != 0x03) return DTC_NONE;
            r->nrc = d[3];
            return d[3] == 0x78 ? DTC_PENDING : DTC_REFUSED;
        }
        if (d[1] != 0x43) return DTC_NONE;            /* başka bir sorgunun cevabı */
        memcpy(r->buf, d + 1, n);
        r->len = r->got = n;
        return bitir(r);
    }
    if (tur == 1) {                                   /* ilk parça */
        if (dlc < 8 || d[2] != 0x43) return DTC_NONE;
        r->len = (uint16_t)((d[0] & 0x0F) << 8 | d[1]);
        if (r->len < 8 || r->len > DTC_MAX_BYTES) { r->active = false; return DTC_BROKEN; }
        memcpy(r->buf, d + 2, 6);
        r->got = 6; r->sn = 1; r->active = true;
        return DTC_SEND_FC;
    }
    if (tur == 2 && r->active) {                      /* devam parçası */
        uint16_t k = (uint16_t)(r->len - r->got);
        if (k > 7) k = 7;
        if ((d[0] & 0x0F) != r->sn || k + 1 > dlc) { r->active = false; return DTC_BROKEN; }
        memcpy(r->buf + r->got, d + 1, k);
        r->got = (uint16_t)(r->got + k);
        r->sn  = (r->sn + 1) & 0x0F;
        return r->got >= r->len ? bitir(r) : DTC_NONE;
    }
    return DTC_NONE;
}

size_t dtc_count(const dtc_rx_t* r)
{
    size_t n = 0;                                     /* 0000 dolgu baytıdır, kod değil */
    if (r->done) for (size_t i = 0; i < r->buf[1]; i++) n += (r->buf[2 + 2*i] | r->buf[3 + 2*i]) != 0;
    return n;
}

void dtc_text(const dtc_rx_t* r, size_t k, char* out)
{
    out[0] = 0;
    if (!r->done) return;
    for (size_t i = 0; i < r->buf[1]; i++) {
        uint8_t a = r->buf[2 + 2*i], b = r->buf[3 + 2*i];
        if (!(a | b) || k--) continue;
        static const char H[] = "0123456789ABCDEF";
        out[0] = "PCBU"[a >> 6]; out[1] = H[a >> 4 & 3]; out[2] = H[a & 15];
        out[3] = H[b >> 4]; out[4] = H[b & 15]; out[5] = 0;
        return;
    }
}
