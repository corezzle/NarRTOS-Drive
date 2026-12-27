#pragma once
/**
 * @brief Hat hızını otomatik bulma kararı — SAF mantık (donanım/FreeRTOS yok).
 *
 * Kart yalnız dinlediği için hız denemek araca zarar vermez. Yanlış hızda
 * CRC'si tutan frame gelmez; doğru hız "geçerli frame geliyor mu" ile anlaşılır.
 * Önce son bilinen hız, sonra 500/250/125/1000 sırayla denenir. Frame görülünce
 * kilitlenir; hat uzun süre susarsa (kontak kapandı, başka araca takıldı)
 * arama yeniden başlar.
 */
#include <stdbool.h>
#include <stdint.h>

#define CAN_RATE_DWELL_MS    1500   /**< her hızda bekleme */
#define CAN_RATE_SILENCE_MS  3000   /**< kilitliyken bu kadar sessizlik → yeniden ara */
#define CAN_RATE_MIN_FRAMES  3      /**< tek frame gürültü olabilir */

typedef enum {
    CAN_RATE_NONE = 0,
    CAN_RATE_SWITCH,        /**< sürücüyü p->kbps ile yeniden kur, sonra can_rate_switched() */
    CAN_RATE_LOCKED,        /**< bulundu; hız öncekiyle aynı */
    CAN_RATE_LOCKED_NEW,    /**< bulundu ve değişti → kalıcı yaz */
} can_rate_action_t;

typedef struct {
    uint32_t saved;      /**< son bilinen doğru hız */
    uint32_t kbps;       /**< şu an dinlenen hız */
    uint8_t  step;       /**< 0 = saved, 1.. = diğerleri */
    bool     locked;
    uint32_t t0_ms;      /**< bu hızda dinlemeye başlama anı */
    uint32_t rx0;        /**< o andaki frame sayacı */
    uint32_t t_last_ms;  /**< son frame görülen an */
    uint32_t rx_last;
} can_rate_policy_t;

bool              can_rate_valid(uint32_t kbps);
void              can_rate_init(can_rate_policy_t* p, uint32_t saved_kbps, uint32_t now_ms, uint32_t rx);
can_rate_action_t can_rate_step(can_rate_policy_t* p, uint32_t now_ms, uint32_t rx);
void              can_rate_switched(can_rate_policy_t* p, uint32_t now_ms, uint32_t rx);
