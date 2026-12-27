/** @file phone_service.cpp  (bkz. header) */
#include "phone_service.h"
#include "../core/config_store.h"
#include "../core/os_config.h"
#include <string.h>

#if PHONE_LINK && ENABLE_WIFI

#include "can_service.h"
#include "phone_page.h"
#include "../drivers/tilt/tilt_sensor.h"

#include <esp_event.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <stdio.h>

static const char*    TAG = "phone";
static httpd_handle_t s_srv = NULL;
#define EN_COK_TELEFON 2

/* Hızlılar kalkış yardımcısı için her turda, diğerleri göstergeler için yarım saniyede bir. */
static const uint32_t HIZLI[] = { 0x208, 0x38D, 0x412, 0x348 };
static const uint32_t YAVAS[] = { 0x4D2, 0x452, 0x612, 0x488, 0x592, 0x552, 0x5B2, 0x572 };

bool phone_service_enabled(void)
{
    static int v = -1;                 /* açılıştaki değer: çalışırken değişen ayar yarım kip yaratmasın */
    if (v < 0) { uint16_t a = PHONE_DEFAULT_ON; config_store_get_u16(NVS_KEY_PHONE, &a, PHONE_DEFAULT_ON); v = a != 0; }
    return v == 1;
}

esp_err_t phone_service_set(bool on) { return config_store_set_u16(NVS_KEY_PHONE, on ? 1 : 0); }

void phone_service_info(char* ssid, size_t sn, char* pass, size_t pn)
{
    uint8_t m[6] = {0};
    esp_read_mac(m, ESP_MAC_WIFI_SOFTAP);
    snprintf(ssid, sn, "Corezzle-CAN-%02X%02X", m[4], m[5]);
    config_store_get_str(NVS_KEY_PHONE_PASS, pass, pn, "");
    if (strlen(pass) >= 8) return;
    /* Birbirine benzeyen karakterler yok (0/o, 1/l/i): telefona elle yazılacak. */
    static const char H[] = "abcdefghjkmnpqrstuvwxyz23456789";
    char p[11];
    for (int i = 0; i < 10; i++) p[i] = H[esp_random() % (sizeof(H) - 1)];
    p[10] = 0;
    config_store_set_str(NVS_KEY_PHONE_PASS, p);
    strlcpy(pass, p, pn);
}

static esp_err_t sayfa(httpd_req_t* r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, (const char*)PHONE_PAGE_GZ, sizeof(PHONE_PAGE_GZ));
}

/* El sıkışma dışında telefondan gelen her şey okunup atılır. */
static esp_err_t akis(httpd_req_t* r)
{
    if (r->method == HTTP_GET) return ESP_OK;
    uint8_t cop[128];
    httpd_ws_frame_t f = {};
    f.payload = cop;
    esp_err_t e = httpd_ws_recv_frame(r, &f, 0);
    if (e != ESP_OK) return e;
    if (f.len > sizeof(cop)) return ESP_FAIL;      /* bağlantıyı kapatır */
    return f.len ? httpd_ws_recv_frame(r, &f, sizeof(cop)) : ESP_OK;
}

static esp_err_t acildi(httpd_handle_t, int fd)
{
    int bir = 1;                                    /* küçük paketler beklemeden gitsin */
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &bir, sizeof(bir));
    return ESP_OK;
}

static size_t ekle(char* b, size_t n, size_t cap, const uint32_t* id, size_t adet, int64_t en_cok_us)
{
    can_frame_t f;
    int64_t t = esp_timer_get_time();
    for (size_t i = 0; i < adet; i++) {
        if (cap - n < 24 || !can_service_get(id[i], false, &f) || t - f.last_us > en_cok_us) continue;
        n += snprintf(b + n, cap - n, ";%03lX:", (unsigned long)id[i]);
        for (uint8_t k = 0; k < f.dlc; k++) n += snprintf(b + n, cap - n, "%02X", f.data[k]);
    }
    return n;
}

int phone_service_clients(void)
{
    int fd[CONFIG_LWIP_MAX_SOCKETS], say = 0;
    size_t n = CONFIG_LWIP_MAX_SOCKETS;
    if (!s_srv || httpd_get_client_list(s_srv, &n, fd) != ESP_OK) return 0;
    for (size_t i = 0; i < n; i++) say += httpd_ws_get_fd_info(s_srv, fd[i]) == HTTPD_WS_CLIENT_WEBSOCKET;
    return say;
}

static void yayin_task(void*)
{
    static char b[400];
    TickType_t son = xTaskGetTickCount();
    for (uint32_t tur = 0;; tur++) {
        vTaskDelayUntil(&son, pdMS_TO_TICKS(25));
        int fd[CONFIG_LWIP_MAX_SOCKETS];
        size_t n = CONFIG_LWIP_MAX_SOCKETS;
        if (httpd_get_client_list(s_srv, &n, fd) != ESP_OK || !n) continue;
        size_t len = snprintf(b, sizeof(b), "%lu", (unsigned long)(esp_timer_get_time() / 1000));
        len = ekle(b, len, sizeof(b), HIZLI, sizeof(HIZLI) / 4, 300000);
        int16_t mg[3];
        if (tilt_read(mg)) len += snprintf(b + len, sizeof(b) - len, ";I:%d,%d,%d", mg[0], mg[1], mg[2]);
        if (tur % 20 == 0) len = ekle(b, len, sizeof(b), YAVAS, sizeof(YAVAS) / 4, 2500000);
        httpd_ws_frame_t f = {};
        f.type = HTTPD_WS_TYPE_TEXT; f.final = true; f.payload = (uint8_t*)b; f.len = len;
        for (size_t i = 0; i < n; i++)
            if (httpd_ws_get_fd_info(s_srv, fd[i]) == HTTPD_WS_CLIENT_WEBSOCKET &&
                httpd_ws_send_frame_async(s_srv, fd[i], &f) != ESP_OK)
                httpd_sess_trigger_close(s_srv, fd[i]);
    }
}

#define DENE(x) do { esp_err_t e_ = (x); if (e_ != ESP_OK && e_ != ESP_ERR_INVALID_STATE) { ESP_LOGE(TAG, #x ": %s", esp_err_to_name(e_)); return e_; } } while (0)

esp_err_t phone_service_start(void)
{
    if (!phone_service_enabled() || s_srv) return ESP_OK;
    DENE(esp_netif_init());
    DENE(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    DENE(esp_wifi_init(&ic));
    DENE(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    DENE(esp_wifi_set_mode(WIFI_MODE_AP));
    wifi_config_t wc = {};
    phone_service_info((char*)wc.ap.ssid, sizeof(wc.ap.ssid), (char*)wc.ap.password, sizeof(wc.ap.password));
    char ssid[33]; strlcpy(ssid, (char*)wc.ap.ssid, sizeof(ssid));
    wc.ap.channel        = 6;
    wc.ap.max_connection = EN_COK_TELEFON;
    wc.ap.authmode       = WIFI_AUTH_WPA2_PSK;
    DENE(esp_wifi_set_config(WIFI_IF_AP, &wc));
    DENE(esp_wifi_start());
    DENE(esp_wifi_set_ps(WIFI_PS_NONE));

    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.max_open_sockets  = 5;
    hc.lru_purge_enable  = true;
    hc.send_wait_timeout = 1;
    hc.open_fn           = acildi;
    hc.core_id           = NET_TASK_CORE;
    DENE(httpd_start(&s_srv, &hc));
    httpd_uri_t kok = {}; kok.uri = "/";     kok.method = HTTP_GET; kok.handler = sayfa;
    httpd_uri_t ws  = {}; ws.uri  = "/akis"; ws.method  = HTTP_GET; ws.handler  = akis; ws.is_websocket = true;
    DENE(httpd_register_uri_handler(s_srv, &kok));
    DENE(httpd_register_uri_handler(s_srv, &ws));
    if (xTaskCreatePinnedToCore(yayin_task, "phone", 4096, NULL, 4, NULL, NET_TASK_CORE) != pdPASS) return ESP_FAIL;
    ESP_LOGI(TAG, "telefon bağlantısı açık: %s, http://192.168.4.1 (şifre: `get phone`)", ssid);
    return ESP_OK;
}

#else
bool      phone_service_enabled(void) { return false; }
esp_err_t phone_service_set(bool)     { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t phone_service_start(void)   { return ESP_OK; }
void      phone_service_info(char* s, size_t sn, char* p, size_t pn) { if (sn) s[0] = 0; if (pn) p[0] = 0; }
int       phone_service_clients(void) { return 0; }
#endif
