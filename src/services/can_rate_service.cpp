/** @file can_rate_service.cpp  (bkz. header) */
#include "can_rate_service.h"
#include "can_rate_policy.h"
#include "../core/config_store.h"
#include "../core/os_config.h"
#include "../drivers/can/twai_driver.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

static const char* TAG = "can_rate";

static SemaphoreHandle_t s_lock = NULL;   /* politika + sürücü yeniden kurma */
static can_rate_policy_t s_pol;
static volatile bool     s_auto      = false;
static volatile bool     s_searching = false;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void rate_task(void* arg)
{
    (void)arg;
    bool bildirildi = false;    /* arama sürerken konsolu doldurma */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_auto) {
            switch (can_rate_step(&s_pol, now_ms(), can_twai_rx_frames())) {
                case CAN_RATE_SWITCH: {
                    if (!bildirildi) { ESP_LOGI(TAG, "hatta frame yok — hız aranıyor (yalnız dinleyerek)"); bildirildi = true; }
                    esp_err_t e = can_twai_restart(s_pol.kbps);
                    if (e != ESP_OK) ESP_LOGE(TAG, "%lu kbit/s kurulamadı: %s", (unsigned long)s_pol.kbps, esp_err_to_name(e));
                    can_rate_switched(&s_pol, now_ms(), can_twai_rx_frames());
                    break;
                }
                case CAN_RATE_LOCKED_NEW:
                    if (config_store_set_u16(NVS_KEY_CAN_KBPS, (uint16_t)s_pol.kbps) != ESP_OK)
                        ESP_LOGW(TAG, "hız kalıcı yazılamadı");
                    /* fallthrough */
                case CAN_RATE_LOCKED:
                    ESP_LOGI(TAG, "hat hızı: %lu kbit/s", (unsigned long)s_pol.kbps);
                    bildirildi = false;
                    break;
                default: break;
            }
            s_searching = !s_pol.locked;
        }
        xSemaphoreGive(s_lock);
    }
}

esp_err_t can_rate_service_start(void)
{
    uint16_t kbps = CAN_BITRATE_DEFAULT_KBPS, oto = CAN_AUTO_BITRATE_DEFAULT;
    config_store_get_u16(NVS_KEY_CAN_KBPS, &kbps, CAN_BITRATE_DEFAULT_KBPS);
    config_store_get_u16(NVS_KEY_CAN_AUTO, &oto, CAN_AUTO_BITRATE_DEFAULT);
    if (!can_rate_valid(kbps)) kbps = CAN_BITRATE_DEFAULT_KBPS;

    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;

    esp_err_t e = can_twai_start(kbps);
    if (e != ESP_OK) return e;

    can_rate_init(&s_pol, kbps, now_ms(), can_twai_rx_frames());
    s_auto      = (oto != 0);
    s_searching = s_auto;
    if (xTaskCreatePinnedToCore(rate_task, "can_rate", 3072, NULL, 2, NULL, CAN_TASK_CORE) != pdPASS) {
        s_auto      = false;
        s_searching = false;
        ESP_LOGE(TAG, "görev oluşturulamadı — hız sabit kalacak");
    }
    ESP_LOGI(TAG, "hız kipi: %s (başlangıç %u kbit/s)", s_auto ? "otomatik" : "sabit", (unsigned)kbps);
    return ESP_OK;
}

bool can_rate_auto(void)      { return s_auto; }
bool can_rate_searching(void) { return s_auto && s_searching; }

esp_err_t can_rate_set_auto(void)
{
    if (!s_lock || !can_twai_running()) return ESP_ERR_INVALID_STATE;
    esp_err_t e = config_store_set_u16(NVS_KEY_CAN_AUTO, 1);
    if (e != ESP_OK) return e;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_auto) {
        can_rate_init(&s_pol, can_twai_bitrate(), now_ms(), can_twai_rx_frames());
        s_searching = true;
        s_auto = true;
    }
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t can_rate_set_fixed(uint32_t kbps)
{
    if (!can_rate_valid(kbps)) return ESP_ERR_INVALID_ARG;
    /* Kilit altında: arama tam o anda bulduğu hızı bunun üstüne yazmasın. */
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t e = config_store_set_u16(NVS_KEY_CAN_KBPS, (uint16_t)kbps);
    if (e == ESP_OK) e = config_store_set_u16(NVS_KEY_CAN_AUTO, 0);
    if (e == ESP_OK) s_auto = false;
    if (s_lock) xSemaphoreGive(s_lock);
    return e;
}

void can_rate_hold(void) { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }

esp_err_t can_rate_release(uint32_t kbps, bool save)
{
    esp_err_t e = can_twai_restart(kbps);
    if (save) {
        esp_err_t w = config_store_set_u16(NVS_KEY_CAN_KBPS, (uint16_t)kbps);
        if (e == ESP_OK) e = w;
    }
    can_rate_init(&s_pol, kbps, now_ms(), can_twai_rx_frames());
    s_searching = s_auto;
    if (s_lock) xSemaphoreGive(s_lock);
    return e;
}
