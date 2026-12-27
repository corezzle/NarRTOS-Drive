/**
 * @file twai_driver.cpp
 * @brief ESP32-S3 dahili TWAI denetleyicisi (bkz. header).
 *
 * Tasarım notları:
 *  - `tx_queue_len = 0`: cihaz aracın hattına YAZMAZ. Takip cihazının veri
 *    yoluna frame basması gereksiz ve riskli; TX kuyruğunu hiç kurmuyoruz ki
 *    yanlışlıkla bile mümkün olmasın.
 *  - Mod LISTEN-ONLY: kuyruğun 0 olması yetmez. NORMAL modda denetleyici her
 *    frame'i onaylar (ACK) ve hız yanlışsa hata frame'i basar; sahada bir
 *    aracın göstergelerini söndüren buydu. Bu modda hatta tek bit çıkmaz.
 *    Sonucu: hatta cihazdan başka tek düğüm varsa (masa testi) ACK veren
 *    olmaz, gönderen düğüm aynı frame'i tekrarlayıp durur.
 *  - Tek istisna: CAN_DTC_READ=1 derlemede can_twai_diag_* birkaç saniyeliğine
 *    NORMAL kip açar (arıza kodu sorusu). Gönderilebilecek frame'ler burada,
 *    en alt katmanda sınırlı: dtc_tx_allowed().
 *  - `rx_queue_len = 64`: 250 kbit/s'te yoğun bir hat ~2000 frame/sn üretir.
 *    Alıcı görev çekirdek 1'de ve öncelik 6'da; kuyruk yalnız kısa tıkanmalar
 *    için tampon. Taşarsa TWAI_ALERT_RX_QUEUE_FULL ile sayılır.
 *  - Bus-off: hat arızasında denetleyici kendini kapatır. Otomatik kurtarma
 *    başlatıyoruz — aracın kontağı kapanıp açıldığında ya da kablo geçici
 *    temassızlığında cihazın elle müdahale beklememesi için.
 */

#include "twai_driver.h"

#if ENABLE_CAN

#include "../../core/os_config.h"
#include "../../services/can_service.h"
#if CAN_DTC_READ
#include "../../services/can_dtc_codec.h"
#include <esp_timer.h>
#include <string.h>
#endif

#include <driver/twai.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

static const char* TAG = "twai";

static bool         s_running = false;
static uint32_t     s_kbps    = 0;
static volatile uint32_t s_frames  = 0;
static volatile bool     s_dur     = false;   /* alıcı göreve "bitir" */
static SemaphoreHandle_t s_bitti   = NULL;    /* alıcı görev çıktı */

#if CAN_DTC_READ
static volatile bool s_diag     = false;      /* gönderim penceresi açık */
static int64_t       s_diag_son = 0;          /* zorla kapatma anı (us) */
static QueueHandle_t s_diag_q   = NULL;       /* 0x7E8-0x7EF cevapları */
#endif

static twai_timing_config_t timing_for(uint32_t kbps)
{
    switch (kbps) {
        case 125:  { twai_timing_config_t t = TWAI_TIMING_CONFIG_125KBITS();  return t; }
        case 500:  { twai_timing_config_t t = TWAI_TIMING_CONFIG_500KBITS();  return t; }
        case 1000: { twai_timing_config_t t = TWAI_TIMING_CONFIG_1MBITS();    return t; }
        default:   { twai_timing_config_t t = TWAI_TIMING_CONFIG_250KBITS();  return t; }
    }
}

static void twai_rx_task(void* arg)
{
    (void)arg;
    /* Görev dışarıdan silinmez, kendi çıkar: silinseydi can_service mutex'ini
     * elinde tutarken ölebilir, bütün CAN tarafı kilitlenirdi. */
    while (!s_dur) {
        twai_message_t msg;
#if CAN_DTC_READ
        if (s_diag && esp_timer_get_time() > s_diag_son) {
            s_diag = false;
            twai_stop();                      /* çağıran takıldı: hattan çekil */
            ESP_LOGE(TAG, "gönderim penceresi süresi doldu — CAN durduruldu");
        }
#endif
        esp_err_t err = twai_receive(&msg, pdMS_TO_TICKS(100));

        if (err == ESP_OK) {
            s_frames = s_frames + 1;
#if CAN_DTC_READ
            if (s_diag && !msg.extd && !msg.rtr && (msg.identifier & ~7u) == DTC_RESP_BASE)
                xQueueSend(s_diag_q, &msg, 0);
#endif
            /* Uzaktan istek (RTR) frame'inde veri yok — tabloya koymanın
             * anlamı yok, sunucu da çözemez. */
            if (!msg.rtr) {
                can_service_ingest(msg.identifier, msg.extd, msg.data,
                                   msg.data_length_code);
            }
            continue;
        }

        if (err == ESP_ERR_TIMEOUT) {
            /* Hat sessiz. Normal olabilir (kontak kapalı) — bus durumunu
             * kontrol edip bus-off ise kurtarmayı tetikliyoruz. */
            twai_status_info_t st;
            if (twai_get_status_info(&st) == ESP_OK &&
                st.state == TWAI_STATE_BUS_OFF) {
                ESP_LOGW(TAG, "bus-off — kurtarma başlatılıyor");
                twai_initiate_recovery();
            }
            continue;
        }

        ESP_LOGW(TAG, "twai_receive: %s", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    xSemaphoreGive(s_bitti);
    vTaskDelete(NULL);
}

static esp_err_t kur(uint32_t kbps, bool diag = false)
{
    if (!s_bitti) s_bitti = xSemaphoreCreateBinary();
    if (!s_bitti) return ESP_ERR_NO_MEM;
    s_dur = false;

    twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)PIN_CAN_TX, (gpio_num_t)PIN_CAN_RX, TWAI_MODE_LISTEN_ONLY);
    g.tx_queue_len = 0;    /* cihaz hatta YAZMAZ */
    g.rx_queue_len = 64;
#if CAN_DTC_READ
    if (diag) {
        g.mode           = TWAI_MODE_NORMAL;
        g.tx_queue_len   = 1;
        g.alerts_enabled = TWAI_ALERT_TX_SUCCESS | TWAI_ALERT_TX_FAILED | TWAI_ALERT_ARB_LOST |
                           TWAI_ALERT_BUS_ERROR | TWAI_ALERT_ERR_PASS | TWAI_ALERT_BUS_OFF;
    }
#else
    (void)diag;
#endif

    twai_timing_config_t t = timing_for(kbps);
    twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    /* Filtre yok: hangi PGN'lerin ilgilendiği sunucuda (DBC) belli oluyor,
     * cihazda süzmek bilgiyi erkenden atmak olur. Tablo zaten kimlik başına
     * tek girdi tuttuğu için hacim sorun değil. */

    esp_err_t err = twai_driver_install(&g, &t, &f);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "driver_install: %s", esp_err_to_name(err));
        return err;
    }

    err = twai_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "twai_start: %s", esp_err_to_name(err));
        twai_driver_uninstall();
        return err;
    }

    BaseType_t r = xTaskCreatePinnedToCore(
        twai_rx_task, "twai_rx", 3072, NULL, CAN_TASK_PRIORITY, NULL,
        CAN_TASK_CORE);
    if (r != pdPASS) {
        ESP_LOGE(TAG, "alıcı görev oluşturulamadı");
        twai_stop();
        twai_driver_uninstall();
        return ESP_FAIL;
    }

    s_kbps    = kbps;
    s_running = true;
    return ESP_OK;
}

esp_err_t can_twai_start(uint32_t kbps)
{
    if (s_running) return ESP_OK;
    esp_err_t err = kur(kbps);
    if (err != ESP_OK) return err;
    ESP_LOGI(TAG, "init OK (%lu kbit/s, LISTEN-ONLY: hatta görünmez, tx=%d rx=%d)",
             (unsigned long)kbps, PIN_CAN_TX, PIN_CAN_RX);
    return ESP_OK;
}

esp_err_t can_twai_stop(void)
{
    if (!s_running) return ESP_OK;
    s_dur = true;
    if (xSemaphoreTake(s_bitti, pdMS_TO_TICKS(2000)) != pdTRUE) {
        ESP_LOGE(TAG, "alıcı görev durmadı");
        return ESP_ERR_TIMEOUT;
    }
    twai_stop();
    twai_driver_uninstall();
    s_running = false;
    return ESP_OK;
}

esp_err_t can_twai_restart(uint32_t kbps)
{
    if (s_running && kbps == s_kbps) return ESP_OK;   /* pencere açıkken çağrılmaz (hız kilidi) */
    esp_err_t err = can_twai_stop();
    return (err == ESP_OK) ? kur(kbps) : err;
}

bool     can_twai_running(void)   { return s_running; }
uint32_t can_twai_bitrate(void)   { return s_kbps; }
uint32_t can_twai_rx_frames(void) { return s_frames; }

esp_err_t can_twai_counters(can_twai_counters_t* out)
{
    twai_status_info_t st;
    if (!s_running) return ESP_ERR_INVALID_STATE;
    esp_err_t err = twai_get_status_info(&st);
    if (err != ESP_OK) return err;
    out->rx_err    = st.rx_error_counter;
    out->tx_err    = st.tx_error_counter;
    out->rx_missed = st.rx_missed_count + st.rx_overrun_count;
    out->bus_err   = st.bus_error_count;
    return ESP_OK;
}

#if CAN_DTC_READ
static uint32_t s_diag_uyari = 0;
uint32_t can_twai_diag_alerts(void) { return s_diag_uyari; }

static bool s_diag_kipi = false;      /* sürücü NORMAL kipte kurulu */

esp_err_t can_twai_diag_open(void)
{
    if (!s_running) return ESP_ERR_INVALID_STATE;
    if (!s_diag_q) s_diag_q = xQueueCreate(32, sizeof(twai_message_t));
    if (!s_diag_q) return ESP_ERR_NO_MEM;
    xQueueReset(s_diag_q);
    esp_err_t err = can_twai_stop();
    if (err != ESP_OK) return err;
    s_diag_son  = esp_timer_get_time() + (int64_t)CAN_DIAG_WINDOW_MS * 1000;
    s_diag      = true;
    s_diag_kipi = true;
    return kur(s_kbps, true);
}

esp_err_t can_twai_diag_close(void)
{
    if (!s_diag_kipi) return ESP_OK;
    s_diag = false;
    twai_stop();                      /* önce hattan çekil, sonra topla */
    esp_err_t err = can_twai_stop();
    if (err == ESP_OK) { s_diag_kipi = false; err = kur(s_kbps); }
    return err;
}

esp_err_t can_twai_diag_send(uint32_t id, const uint8_t d[8])
{
    if (!s_diag || !dtc_tx_allowed(id, d)) return ESP_ERR_NOT_ALLOWED;
    twai_message_t m = {};
    m.identifier       = id;
    m.data_length_code = 8;
    m.ss               = 1;           /* tek atış: hata olursa donanım tekrarlamaz */
    memcpy(m.data, d, 8);

    /* 0x7DF düşük öncelikli; yoğun hatta sırayı kaybetmek normal, birkaç kez dene. */
    for (int i = 0; i < 10 && s_diag; i++) {
        uint32_t a = 0;
        twai_read_alerts(&a, 0);
        s_diag_uyari = a;
        if (a & (TWAI_ALERT_BUS_ERROR | TWAI_ALERT_ERR_PASS | TWAI_ALERT_BUS_OFF)) return ESP_FAIL;
        esp_err_t err = twai_transmit(&m, pdMS_TO_TICKS(20));
        if (err != ESP_OK) return err;
        a = 0;
        twai_read_alerts(&a, pdMS_TO_TICKS(50));
        s_diag_uyari = a;
        if (a & (TWAI_ALERT_BUS_ERROR | TWAI_ALERT_ERR_PASS | TWAI_ALERT_BUS_OFF)) return ESP_FAIL;
        if (a & TWAI_ALERT_TX_SUCCESS) return ESP_OK;
        if (!a) return ESP_ERR_TIMEOUT;
        vTaskDelay(pdMS_TO_TICKS(3));
    }
    return ESP_ERR_TIMEOUT;
}

#if CAN_DTC_PROVA
#include <driver/gpio.h>
#include <esp_cpu.h>
#include <esp_rom_sys.h>
void can_twai_prova_txd(int* sifir, int* bir)
{
    gpio_num_t tx = (gpio_num_t)PIN_CAN_TX, rx = (gpio_num_t)PIN_CAN_RX;
    uint32_t kbps = s_kbps;
    *sifir = *bir = 0;
    if (can_twai_stop() != ESP_OK) return;
    gpio_reset_pin(tx); gpio_reset_pin(rx);
    gpio_set_level(tx, 1);
    gpio_set_direction(tx, GPIO_MODE_OUTPUT);
    gpio_set_direction(rx, GPIO_MODE_INPUT);
    for (int i = 0; i < 20; i++) {
        gpio_set_level(tx, 0); esp_rom_delay_us(100); *sifir += gpio_get_level(rx) == 0;
        gpio_set_level(tx, 1); vTaskDelay(pdMS_TO_TICKS(2)); *bir += gpio_get_level(rx) == 1;
    }
    kur(kbps);
}

void can_twai_prova_gecikme(uint32_t* baskin_ns, uint32_t* cekinik_ns)
{
    gpio_num_t tx = (gpio_num_t)PIN_CAN_TX, rx = (gpio_num_t)PIN_CAN_RX;
    uint32_t kbps = s_kbps, mhz = esp_rom_get_cpu_ticks_per_us();
    *baskin_ns = *cekinik_ns = 0;
    if (can_twai_stop() != ESP_OK) return;
    gpio_reset_pin(tx); gpio_reset_pin(rx);
    gpio_set_level(tx, 1);
    gpio_set_direction(tx, GPIO_MODE_OUTPUT);
    gpio_set_direction(rx, GPIO_MODE_INPUT);
    for (int i = 0; i < 20; i++) {
        for (int v = 0; v < 2; v++) {
            uint32_t* en = v ? cekinik_ns : baskin_ns;
            uint32_t t0 = esp_cpu_get_cycle_count(), t;
            gpio_set_level(tx, v);
            do { t = esp_cpu_get_cycle_count() - t0; } while (gpio_get_level(rx) != v && t < 100 * mhz);
            uint32_t ns = t * 1000 / mhz;
            if (ns > *en) *en = ns;
            esp_rom_delay_us(50);
        }
        vTaskDelay(1);
    }
    kur(kbps);
}

int can_twai_prova_yanki(uint32_t kbps, int n, uint32_t* bus_err)
{
    uint32_t eski = s_kbps;
    int iyi = 0;
    *bus_err = 0;
    if (can_twai_stop() != ESP_OK) return -1;
    twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)PIN_CAN_TX, (gpio_num_t)PIN_CAN_RX, TWAI_MODE_NO_ACK);
    twai_timing_config_t t = timing_for(kbps);
    twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    if (twai_driver_install(&g, &t, &f) == ESP_OK && twai_start() == ESP_OK) {
        for (int i = 0; i < n; i++) {
            twai_message_t m = {}, r = {};
            m.identifier = (i & 1) ? DTC_REQ_ID : 0x555; m.data_length_code = 8; m.self = 1; m.ss = 1;
            for (int b = 0; b < 8; b++) m.data[b] = (uint8_t)(i * 37 + b * 73);
            if (twai_transmit(&m, pdMS_TO_TICKS(20)) != ESP_OK) break;
            if (twai_receive(&r, pdMS_TO_TICKS(20)) == ESP_OK && r.identifier == m.identifier && !memcmp(r.data, m.data, 8)) iyi++;
        }
        twai_status_info_t st;
        if (twai_get_status_info(&st) == ESP_OK) *bus_err = st.bus_error_count;
    }
    twai_stop();
    twai_driver_uninstall();
    kur(eski);
    return iyi;
}
#endif

bool can_twai_diag_recv(uint32_t* id, uint8_t d[8], uint8_t* dlc, uint32_t wait_ms)
{
    twai_message_t m;
    if (xQueueReceive(s_diag_q, &m, pdMS_TO_TICKS(wait_ms)) != pdTRUE) return false;
    *id  = m.identifier;
    *dlc = m.data_length_code > 8 ? 8 : m.data_length_code;
    memcpy(d, m.data, 8);
    return true;
}
#endif

int can_twai_bus_state(void)
{
    if (!s_running) return -1;
    twai_status_info_t st;
    if (twai_get_status_info(&st) != ESP_OK) return -1;
    switch (st.state) {
        case TWAI_STATE_STOPPED:    return 0;
        case TWAI_STATE_RUNNING:    return 1;
        case TWAI_STATE_BUS_OFF:    return 2;
        case TWAI_STATE_RECOVERING: return 3;
        default:                    return -1;
    }
}

#else   /* ENABLE_CAN == 0 — donanım yok, servis `can inject` ile beslenir */

esp_err_t can_twai_start(uint32_t kbps) { (void)kbps; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t can_twai_stop(void)           { return ESP_OK; }
bool      can_twai_running(void)        { return false; }
int       can_twai_bus_state(void)      { return -1; }
esp_err_t can_twai_restart(uint32_t kbps) { (void)kbps; return ESP_ERR_NOT_SUPPORTED; }
uint32_t  can_twai_bitrate(void)        { return 0; }
uint32_t  can_twai_rx_frames(void)      { return 0; }
esp_err_t can_twai_counters(can_twai_counters_t* out) { (void)out; return ESP_ERR_NOT_SUPPORTED; }

#endif  /* ENABLE_CAN */
