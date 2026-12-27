#pragma once
/**
 * @brief Telefon bağlantısı — kart kendi Wi-Fi'sini açar, telefon tarayıcıdan bağlanır.
 *
 * Uygulama kurmak gerekmez: http://192.168.4.1 sayfası kalkış yardımcısını ve
 * göstergeleri gösterir, sesi telefon çıkarır. TEK YÖNLÜ: sayfadan karta ya da
 * araca komut gönderilemez; sunucuda böyle bir yol yok.
 *
 * `set phone on|off` ile değişir, yeniden başlatınca geçerli (varsayılan PHONE_DEFAULT_ON). Açıkken
 * araç takip ağı (WiFi/MQTT) ve WiFi taraması durur: radyo tek kanalda kalmalı,
 * yoksa sesli uyarı gecikir. Şifreyi kart ilk açılışta rastgele üretir.
 */
#include <esp_err.h>
#include <stdbool.h>
#include <stddef.h>

bool      phone_service_enabled(void);              /**< bu açılışta telefon kipi mi */
esp_err_t phone_service_set(bool on);               /**< kalıcı; yeniden başlatınca geçerli */
esp_err_t phone_service_start(void);                /**< kapalıysa hiçbir şey yapmaz */
void      phone_service_info(char* ssid, size_t sn, char* pass, size_t pn);
int       phone_service_clients(void);
