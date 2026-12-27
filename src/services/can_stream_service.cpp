/** @file can_stream_service.cpp  (bkz. header) */
#include "can_stream_service.h"
#include "can_stream_format.h"
#include "can_service.h"
#include "../drivers/tilt/tilt_sensor.h"
#include "../core/os_config.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <string.h>

typedef struct { uint32_t ms, id; uint8_t ext, dlc, d[8]; } item_t;

static QueueHandle_t     s_q    = NULL;
static TaskHandle_t      s_task = NULL;
static volatile bool     s_on   = false;
static volatile uint32_t s_drop = 0;

/* TWAI görevinden çağrılır: asla beklemez. */
static void sink(uint32_t ms, uint32_t id, bool ext, const uint8_t* data, uint8_t dlc)
{
    if (!s_on) return;
    item_t it = { ms, id, (uint8_t)(ext ? 1 : 0), dlc, {0} };
    if (dlc) memcpy(it.d, data, dlc);
    if (xQueueSend(s_q, &it, 0) != pdTRUE) s_drop = s_drop + 1;
}

static void stream_task(void* arg)
{
    (void)arg;
    static char buf[2048];
    item_t it;
    for (;;) {
        if (xQueueReceive(s_q, &it, portMAX_DELAY) != pdTRUE) continue;
        size_t n = 0;
        /* İvme, CAN satırlarının arasına en çok 25 ms'de bir: IVME,<ms>,<x>,<y>,<z> (mg) */
        static uint32_t ivme_ms = 0;
        int16_t mg[3];
        if (s_on && it.ms - ivme_ms >= 25 && tilt_read(mg)) {
            ivme_ms = it.ms;
            n = (size_t)snprintf(buf, sizeof(buf), "IVME,%lu,%d,%d,%d\n", (unsigned long)it.ms, mg[0], mg[1], mg[2]);
        }
        do {
            if (s_on) n += can_stream_format(buf + n, sizeof(buf) - n, it.ms, it.id, it.ext, it.d, it.dlc);
        } while (sizeof(buf) - n >= CAN_STREAM_LINE_MAX && xQueueReceive(s_q, &it, 0) == pdTRUE);
        /* Tek fwrite: araya log/komut satırı girip satırı bölmesin. */
        if (n) { fwrite(buf, 1, n, stdout); fflush(stdout); }
    }
}

esp_err_t can_stream_set(bool on)
{
    if (!on) { s_on = false; return ESP_OK; }
    if (s_on) return ESP_OK;
    if (!s_q) s_q = xQueueCreate(512, sizeof(item_t));
    if (!s_q) return ESP_ERR_NO_MEM;
    if (!s_task && xTaskCreatePinnedToCore(stream_task, "can_stream", 4096, NULL, 3, &s_task, CAN_TASK_CORE) != pdPASS)
        return ESP_FAIL;
    s_drop = 0;
    can_service_set_frame_sink(sink);
    s_on = true;
    return ESP_OK;
}

bool     can_stream_on(void)      { return s_on; }
uint32_t can_stream_dropped(void) { return s_drop; }
