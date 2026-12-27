#pragma once
/** Her frame'i anında USB seriye satır olarak yazar (masaüstü uygulaması için).
 *  Açılışta kapalıdır. Kuyruk doluysa frame akıştan düşer (sayılır); CAN alımı beklemez. */
#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

esp_err_t can_stream_set(bool on);
bool      can_stream_on(void);
uint32_t  can_stream_dropped(void);
