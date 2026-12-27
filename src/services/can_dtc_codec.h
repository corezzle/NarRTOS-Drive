#pragma once
/**
 * @brief Kayıtlı arıza kodu sorgusu — SAF kısım (donanım yok, Mac'te sınanır).
 *
 * OBD-II servis 03 (kayıtlı kodları oku). Cevap ISO-TP ile gelir: tek frame ya
 * da çok parçalı; parçalı cevapta ECU'ya bir kez "devam et" (flow control)
 * gönderilir. Servis 04 (silme) bilerek yok.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DTC_REQ_ID     0x7DFu
#define DTC_RESP_BASE  0x7E8u    /* 0x7E8..0x7EF cevap, 0x7E0..0x7E7 devam onayı */
#define DTC_MAX_BYTES  130       /* 64 kod */

/** Hatta çıkabilecek TEK üç frame: kayıtlı kodlar (03), motor devri (01 0C) ve
 *  uzun cevabın devam onayı. Sürücü bunların dışındakini göndermez. */
void dtc_request(uint8_t d[8]);
void dtc_rpm_request(uint8_t d[8]);
/** 01 0C cevabı mı? Öyleyse devir x4 (ham). */
bool dtc_rpm_parse(const uint8_t* d, uint8_t dlc, uint16_t* rpm_x4);
void dtc_flow_control(uint8_t d[8]);
bool dtc_tx_allowed(uint32_t id, const uint8_t d[8]);

typedef enum {
    DTC_NONE = 0,     /**< ilgisiz ya da ara parça */
    DTC_SEND_FC,      /**< ilk parça geldi: flow control gönder */
    DTC_DONE,         /**< cevap tamam */
    DTC_PENDING,      /**< ECU "bekle" dedi (7F 03 78) */
    DTC_REFUSED,      /**< ECU reddetti; nrc dolu */
    DTC_BROKEN,       /**< parça atladı / biçim bozuk */
} dtc_event_t;

typedef struct {
    uint8_t  buf[DTC_MAX_BYTES];
    uint16_t len, got;
    uint8_t  sn, nrc;
    bool     active, done;
} dtc_rx_t;

dtc_event_t dtc_feed(dtc_rx_t* r, const uint8_t* d, uint8_t dlc);
/** Tamamlanmış cevaptaki kod sayısı / i. kod ("P0420", out ≥ 6 bayt). */
size_t dtc_count(const dtc_rx_t* r);
void   dtc_text(const dtc_rx_t* r, size_t i, char* out);
