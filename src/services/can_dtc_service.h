#pragma once
/**
 * @brief Kayıtlı arıza kodlarını okur — bu yazılımın araca mesaj gönderdiği TEK yer.
 *
 * Kart normalde yalnız dinler. Bu işlev elle istenince, koşullar sağlanıyorsa
 * birkaç saniyelik bir pencere açar, tek bir standart OBD-II sorusu gönderir
 * (servis 03) ve dinlemeye döner. Koşullar: hız doğrulanmış, hatada artış yok,
 * araç tanınıyor, DURUYOR ve el freni çekili. Biri bile bozulursa hemen kapanır.
 */
#include <esp_err.h>

typedef void (*dtc_line_fn_t)(const char* line);

/** Bloklar (en çok ~5 sn). Ara satırları `line` ile verir; son satır "[cmd] OK:" ya da "[cmd] ERR:". */
void can_dtc_read(dtc_line_fn_t line);

/** Standart motor devri sorusu (servis 01, PID 0C) — bağlantı denemesi. Aynı koşullar ve sınırlar. */
void can_rpm_read(dtc_line_fn_t line);

/** Yalnız CAN_DTC_PROVA=1 derlemede: araçsız masa provası (hatta frame varsa reddeder). */
void can_dtc_prova(dtc_line_fn_t line);
