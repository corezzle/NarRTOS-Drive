/** @file can_dtc_service.cpp  (bkz. header) */
#include "can_dtc_service.h"
#include "can_dtc_codec.h"
#include "can_rate_service.h"
#include "can_service.h"
#include "../core/os_config.h"
#include "../drivers/can/twai_driver.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdio.h>
#include <string.h>

#if ENABLE_CAN && CAN_DTC_READ

static const char* TAG = "can_dtc";
#define CEVAP_MS     1500      /* son ilgili frame'den sonra bekleme */
#define TOPLAM_MS    3500      /* sürücünün kendi kesme süresinden (CAN_DIAG_WINDOW_MS) kısa */

static uint32_t ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static bool taze(uint32_t id, uint8_t dlc, uint32_t en_cok_ms, can_frame_t* f)
{
    return can_service_get(id, false, f) && f->dlc == dlc &&
           esp_timer_get_time() - f->last_us < (int64_t)en_cok_ms * 1000;
}

/* Hız ve el freni yalnız tanınan araçta bilinir; bilinmiyorsa soru SORULMAZ. */
static const char* engel(void)
{
    can_frame_t f;
    if (!taze(0x4D2, 3, 3000, &f) || memcmp(f.data, "VF3", 3) != 0)
        return "araç tanınmadı, durduğu doğrulanamıyor";
    if (!taze(0x38D, 7, 500, &f)) return "araç hızı okunamıyor";
    if (f.data[0] || f.data[1])   return "araç hareket ediyor";
    if (!taze(0x412, 8, 500, &f)) return "el freni durumu okunamıyor";
    if (!(f.data[0] & 0x08))      return "el freni çekili değil";
    return NULL;
}

/* Dinlerken: sayaçlar kablo takılırken de artmış olabilir, şu anki artışa bak. */
static bool hat_sakin(void)
{
    can_twai_counters_t a, b;
    uint32_t f0 = can_twai_rx_frames();
    if (can_twai_counters(&a) != ESP_OK) return false;
    vTaskDelay(pdMS_TO_TICKS(500));
    return can_twai_counters(&b) == ESP_OK && b.bus_err == a.bus_err && b.rx_err == 0 &&
           can_twai_rx_frames() - f0 >= 50;
}

/* Pencere açıkken (sayaçlar sıfırdan başlar): tek hata bile çekilme sebebi. */
static bool hat_temiz(void)
{
    can_twai_counters_t c;
    return can_twai_bus_state() == 1 && can_twai_counters(&c) == ESP_OK &&
           c.bus_err == 0 && c.rx_err == 0 && c.tx_err == 0;
}

/* Pencere yeni açıldı: hatla uyumu gör, koşullara bir daha bak, tek soruyu gönder. */
static const char* gonder(const uint8_t d[8], int* gonderilen)
{
    uint32_t f0 = can_twai_rx_frames();
    vTaskDelay(pdMS_TO_TICKS(200));
    if (!hat_temiz() || can_twai_rx_frames() - f0 < 20) return "hatta hata görüldü, soru gönderilmedi";
    const char* e = engel();
    if (e) return e;

    esp_err_t g = can_twai_diag_send(DTC_REQ_ID, d);
    if (g != ESP_OK) {
        ESP_LOGW(TAG, "gönderim: %s, uyarı=0x%04lX", esp_err_to_name(g), (unsigned long)can_twai_diag_alerts());
        return g == ESP_FAIL ? "soru hattan onay almadı; modülün araca bağlantısını (CANH/CANL/GND) ve 120 ohm direncini kontrol edin"
                             : "soru gönderilemedi (hat meşgul)";
    }
    (*gonderilen)++;
    return NULL;
}

/* Arıza kodu sorusu ve cevapları. Dönen: hata metni ya da NULL. */
static const char* sor(dtc_rx_t* r, int* gonderilen)
{
    uint8_t d[8];
    dtc_request(d);
    const char* e = gonder(d, gonderilen);
    if (e) return e;

    uint32_t t0 = ms(), son = t0;
    while (ms() - son < CEVAP_MS && ms() - t0 < TOPLAM_MS) {
        if (!hat_temiz()) return "hatta hata görüldü, hemen dinlemeye dönüldü";
        if ((e = engel()) != NULL) return e;
        uint32_t id; uint8_t v[8], dlc;
        if (!can_twai_diag_recv(&id, v, &dlc, 20)) continue;
        uint32_t k = id - DTC_RESP_BASE;
        if (k > 7) continue;
        switch (dtc_feed(&r[k], v, dlc)) {
            case DTC_SEND_FC:
                dtc_flow_control(d);
                if (can_twai_diag_send(id - 8, d) != ESP_OK) return "cevabın devamı istenemedi";
                (*gonderilen)++;
                son = ms();
                break;
            case DTC_DONE: case DTC_PENDING: case DTC_REFUSED: case DTC_BROKEN:
                son = ms();
                break;
            default:
                if (r[k].active) son = ms();
                break;
        }
    }
    return NULL;
}

void can_dtc_read(dtc_line_fn_t line)
{
    static dtc_rx_t r[8];
    char s[160];
    memset(r, 0, sizeof(r));

    if (!can_twai_running() || can_rate_searching()) { line("[cmd] ERR: can dtc: hat hızı henüz bulunmadı"); return; }
    can_rate_hold();
    uint32_t kbps = can_twai_bitrate();
    const char* hata = hat_sakin() ? engel() : "hat sessiz ya da hatalı, soru gönderilmedi";
    int gonderilen = 0;
    if (!hata) {
        line("[cmd] .. arıza kodları soruluyor (0x7DF, servis 03)...");
        if (can_twai_diag_open() != ESP_OK) hata = "gönderim penceresi açılamadı";
        else hata = sor(r, &gonderilen);
    }
    bool kapandi = can_twai_diag_close() == ESP_OK;   /* her yolda: yalnız dinlemeye dön */
    can_rate_release(kbps, false);

    if (!kapandi) { line("[cmd] ERR: can dtc: dinleme kipine dönülemedi, CAN durduruldu; kartı yeniden başlatın"); return; }

    int cevap = 0, kod = 0;
    for (int k = 0; k < 8; k++) {
        if (r[k].done) {
            cevap++;
            size_t n = dtc_count(&r[k]);
            for (size_t i = 0; i < n; i++, kod++) {
                char t[6]; dtc_text(&r[k], i, t);
                snprintf(s, sizeof s, "[cmd]   dtc 0x%03X %s", (unsigned)(DTC_RESP_BASE + k), t); line(s);
            }
        } else if (r[k].nrc && r[k].nrc != 0x78) {
            snprintf(s, sizeof s, "[cmd]   dtc 0x%03X red nrc=0x%02X", (unsigned)(DTC_RESP_BASE + k), r[k].nrc); line(s);
        } else if (r[k].active || r[k].len) {
            if (!hata) hata = "cevap yarım kaldı, yeniden deneyin";
        }
    }
    ESP_LOGI(TAG, "sorgu bitti: %d mesaj gönderildi, yalnız dinleniyor", gonderilen);
    if (hata)        snprintf(s, sizeof s, "[cmd] ERR: can dtc: %s (gonderilen=%d mod=LISTEN-ONLY)", hata, gonderilen);
    else if (!cevap) snprintf(s, sizeof s, "[cmd] ERR: can dtc: araç cevap vermedi (gonderilen=%d mod=LISTEN-ONLY)", gonderilen);
    else             snprintf(s, sizeof s, "[cmd] OK: can dtc cevap=%d kod=%d gonderilen=%d mod=LISTEN-ONLY", cevap, kod, gonderilen);
    line(s);
}

void can_rpm_read(dtc_line_fn_t line)
{
    char s[200];
    if (!can_twai_running() || can_rate_searching()) { line("[cmd] ERR: can devir: hat hızı henüz bulunmadı"); return; }
    can_rate_hold();
    uint32_t kbps = can_twai_bitrate();
    const char* hata = hat_sakin() ? engel() : "hat sessiz ya da hatalı, soru gönderilmedi";
    int gonderilen = 0, cevap = 0;
    uint32_t ecu = 0; uint16_t x4 = 0;
    if (!hata) {
        line("[cmd] .. motor devri soruluyor (0x7DF, 01 0C)...");
        uint8_t d[8];
        dtc_rpm_request(d);
        hata = can_twai_diag_open() == ESP_OK ? gonder(d, &gonderilen) : "gönderim penceresi açılamadı";
        for (uint32_t t0 = ms(); !hata && !cevap && ms() - t0 < CEVAP_MS; ) {
            uint8_t v[8], dlc;
            if (!hat_temiz()) hata = "hatta hata görüldü, hemen dinlemeye dönüldü";
            else if (can_twai_diag_recv(&ecu, v, &dlc, 20)) cevap = dtc_rpm_parse(v, dlc, &x4);
        }
    }
    bool kapandi = can_twai_diag_close() == ESP_OK;
    can_rate_release(kbps, false);
    can_frame_t f;
    int yayin = taze(0x208, 8, 1000, &f) ? (f.data[0] << 8 | f.data[1]) / 8 : -1;   /* karşılaştırma: aracın kendi yayını */

    if (!kapandi)    snprintf(s, sizeof s, "[cmd] ERR: can devir: dinleme kipine dönülemedi, CAN durduruldu; kartı yeniden başlatın");
    else if (cevap)  snprintf(s, sizeof s, "[cmd] OK: can devir 0x%03lX cevap=%u d/dk yayin=%d d/dk gonderilen=%d mod=LISTEN-ONLY",
                              (unsigned long)ecu, x4 / 4u, yayin, gonderilen);
    else             snprintf(s, sizeof s, "[cmd] ERR: can devir: %s (gonderilen=%d mod=LISTEN-ONLY)",
                              hata ? hata : "soru hatta çıktı ama araç cevap vermedi", gonderilen);
    line(s);
}

#if CAN_DTC_PROVA
void can_dtc_prova(dtc_line_fn_t line)
{
    char s[200]; uint8_t d[8]; can_twai_counters_t c = {};
    can_rate_hold();
    uint32_t kbps = can_twai_bitrate(), f0 = can_twai_rx_frames();
    vTaskDelay(pdMS_TO_TICKS(1500));
    if (can_twai_rx_frames() != f0) { can_rate_release(kbps, false); line("[cmd] ERR: can prova: hatta araç var, prova yapılmadı"); return; }

    int sifir, bir;
    can_twai_prova_txd(&sifir, &bir);
    snprintf(s, sizeof s, "[cmd]   1 TXD yankısı: 0 -> %d/20, 1 -> %d/20", sifir, bir); line(s);
    uint32_t n0, n1;
    can_twai_prova_gecikme(&n0, &n1);
    snprintf(s, sizeof s, "[cmd]   1b yankı gecikmesi: baskın %lu ns, çekinik %lu ns", (unsigned long)n0, (unsigned long)n1); line(s);
    static const uint32_t HIZ[] = { 125, 250, 500, 1000 };
    for (uint32_t k : HIZ) {
        uint32_t be; int iyi = can_twai_prova_yanki(k, 100, &be);
        snprintf(s, sizeof s, "[cmd]   1c %4lu kbit/s: %d/100 mesaj geri okundu, bus_err=%lu", (unsigned long)k, iyi, (unsigned long)be); line(s);
    }

    esp_err_t a = can_twai_diag_open();
    dtc_request(d);
    esp_err_t g = can_twai_diag_send(DTC_REQ_ID, d);
    can_twai_counters(&c);
    snprintf(s, sizeof s, "[cmd]   2 pencere: aç=%s gönder=%s uyarı=0x%04lX tx_err=%lu bus_err=%lu", esp_err_to_name(a), esp_err_to_name(g),
             (unsigned long)can_twai_diag_alerts(), (unsigned long)c.tx_err, (unsigned long)c.bus_err); line(s);
    a = can_twai_diag_close();
    snprintf(s, sizeof s, "[cmd]   3 kapat=%s durum=%d", esp_err_to_name(a), can_twai_bus_state()); line(s);

    a = can_twai_diag_open();                         /* kapatmayı "unut": sürücü kendisi kesmeli */
    int once = can_twai_bus_state();
    vTaskDelay(pdMS_TO_TICKS(CAN_DIAG_WINDOW_MS + 500));
    int sonra = can_twai_bus_state();
    g = can_twai_diag_send(DTC_REQ_ID, d);
    esp_err_t k = can_twai_diag_close();
    snprintf(s, sizeof s, "[cmd]   4 süre kesmesi: aç=%s durum %d -> %d, sonra gönder=%s, kapat=%s durum=%d", esp_err_to_name(a), once, sonra,
             esp_err_to_name(g), esp_err_to_name(k), can_twai_bus_state()); line(s);
    can_rate_release(kbps, false);
    line("[cmd] OK: can prova bitti");
}
#endif

#else
void can_dtc_read(dtc_line_fn_t line) { line("[cmd] ERR: can dtc: bu derlemede yok"); }
void can_rpm_read(dtc_line_fn_t line) { line("[cmd] ERR: can devir: bu derlemede yok"); }
#endif
