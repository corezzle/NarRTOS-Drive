#pragma once
/**
 * @brief Hat hızının sahibi: sabit hız ya da otomatik arama (bkz. can_rate_policy.h).
 *
 * Sürücüyü çalışırken yeniden kuran tek yer burası; elle tarama (`can scan`)
 * hold/release ile otomatik aramayı durdurur. Kart her durumda YALNIZ DİNLER.
 */
#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

/** NVS'teki hız ve kip ile TWAI'yi başlatır. ENABLE_CAN=0 → ESP_ERR_NOT_SUPPORTED */
esp_err_t can_rate_service_start(void);

bool can_rate_auto(void);        /**< otomatik kip açık mı */
bool can_rate_searching(void);   /**< otomatik kipte ve hız henüz bulunmadı */

/** Otomatik kipi aç (hemen etkili, kalıcı). */
esp_err_t can_rate_set_auto(void);
/** Sabit hız yaz ve otomatiği kapat (kalıcı; hız yeniden başlatınca geçerli). */
esp_err_t can_rate_set_fixed(uint32_t kbps);

/** Elle tarama için sürücüyü devral / geri ver. release: `kbps` ile dinlemeye
 *  dönülür; `save` ise kalıcı yazılır. */
void      can_rate_hold(void);
esp_err_t can_rate_release(uint32_t kbps, bool save);
