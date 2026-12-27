#pragma once
/**
 * @brief TWAI (CAN 2.0B) sürücüsü — ESP32-S3'ün dahili denetleyicisi.
 *
 * ⚠ Dışarıdan bir hat sürücüsü (transceiver) ŞART: SN65HVD230, TJA1050 vb.
 * ESP32-S3'te denetleyici var ama fiziksel katman yok. Çıplak bağlarsan
 * ne hat çalışır ne de pin sağ kalır.
 *
 * Sürücü yalnız ALIR: LISTEN-ONLY mod, TX kuyruğu 0. ACK ve hata frame'i de
 * üretmez; hız yanlış olsa bile araç hattı etkilenmez.
 * Araç veri yoluna yazmak bilinçli olarak kapalı: takip cihazının aracın
 * hattına frame basması hem gereksiz hem riskli. Tek istisna aşağıdaki
 * can_twai_diag_*: CAN_DTC_READ=1 derlemede, elle istenen arıza kodu sorusu.
 *
 * ENABLE_CAN=0 iken bu dosya boş çevrilir. Donanım yokken `can_service`
 * `can inject` ile beslenir — servis donanımdan bağımsız.
 */

#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** TWAI'yi kur ve alıcı görevini başlat. Alınan her frame
 *  can_service_ingest()'e verilir.
 *  @param kbps hat hızı (250 / 500 / 125 / 1000)
 *  @return ESP_ERR_NOT_SUPPORTED — ENABLE_CAN=0 ile derlendiyse */
esp_err_t can_twai_start(uint32_t kbps);

/** Sürücüyü durdur ve kaldır. */
esp_err_t can_twai_stop(void);

/** Çalışırken hızı değiştir (yine LISTEN-ONLY). Yalnız can_rate_service çağırır. */
esp_err_t can_twai_restart(uint32_t kbps);

/** Kurulu hız; sürücü yoksa 0. */
uint32_t can_twai_bitrate(void);

/** Hattan alınan geçerli frame sayısı (`can inject` sayılmaz, hiç sıfırlanmaz). */
uint32_t can_twai_rx_frames(void);

typedef struct { uint32_t rx_err, tx_err, rx_missed, bus_err; } can_twai_counters_t;
/** Denetleyici hata sayaçları (hız değişince sıfırlanır). */
esp_err_t can_twai_counters(can_twai_counters_t* out);

#include "../../core/os_config.h"
#if ENABLE_CAN && CAN_DTC_READ
/** Gönderim penceresi — YALNIZ can_dtc_service çağırır, hız kilidi (can_rate_hold) altında.
 *  open: aynı hızda NORMAL kipe geçer. CAN_DIAG_WINDOW_MS dolunca, çağıran
 *  takılsa bile denetleyici durdurulur. close: her durumda LISTEN-ONLY'ye döner;
 *  dönemezse CAN'i tümden durdurur ve hata verir. */
esp_err_t can_twai_diag_open(void);
esp_err_t can_twai_diag_close(void);
/** Yalnız dtc_tx_allowed() frame'leri; tek atış (otomatik tekrar yok). */
esp_err_t can_twai_diag_send(uint32_t id, const uint8_t d[8]);
/** 0x7E8-0x7EF cevabı bekler. */
bool can_twai_diag_recv(uint32_t* id, uint8_t d[8], uint8_t* dlc, uint32_t wait_ms);
/** Son gönderim denemesinin denetleyici uyarıları (TWAI_ALERT_*), teşhis için. */
uint32_t can_twai_diag_alerts(void);
#if CAN_DTC_PROVA
/** TXD'yi elle sürüp RXD'den geri okur (alıcı-verici yankısı). Hatta araç YOKKEN.
 *  @return 20 denemede doğru okunan 0 ve 1 sayısı */
void can_twai_prova_txd(int* sifir, int* bir);
/** Alıcı-vericinin yankı gecikmesi (ns): baskın ve çekinik kenar, 20 denemenin en kötüsü. */
void can_twai_prova_gecikme(uint32_t* baskin_ns, uint32_t* cekinik_ns);
/** `kbps` hızında `n` mesajı alıcı-vericiden geçirip geri okur (onay beklemez).
 *  @return aynen geri okunan mesaj sayısı */
int can_twai_prova_yanki(uint32_t kbps, int n, uint32_t* bus_err);
#endif
#endif

/** Sürücü çalışıyor mu (bus-off durumunda da true döner; durum için
 *  can_twai_bus_state kullanın). */
bool can_twai_running(void);

/** 0=stopped 1=running 2=bus-off 3=recovering, -1=sürücü yok */
int can_twai_bus_state(void);

#ifdef __cplusplus
}
#endif
