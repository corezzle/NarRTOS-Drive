/** Otomatik hız kararı ve canlı akış satırı. GERÇEK src/ dosyaları derlenir. */
#include "../../src/services/can_rate_policy.h"
#include "../../src/services/can_stream_format.h"
#include <cstdio>
#include <cstring>
#include <string>

static int g_fail = 0, g_pass = 0;
static void check(bool ok, const char* w) { if (ok) { g_pass++; printf("  ✓ %s\n", w); } else { g_fail++; printf("  ✗ %s\n", w); } }

/* Benzetim: hat `gercek` hızında (0 = sessiz), 100 ms'de bir adım, adımda 10 frame. */
struct Sim {
    can_rate_policy_t p; uint32_t t, rx = 0, gercek; int yeni = 0, kilit = 0, gecis = 0;
    Sim(uint32_t saved, uint32_t g, uint32_t t0 = 0) : t(t0), gercek(g) { can_rate_init(&p, saved, t, rx); }
    void kos(uint32_t ms) {
        for (uint32_t i = 0; i < ms / 100; i++) {
            t += 100; if (gercek && p.kbps == gercek) rx += 10;
            switch (can_rate_step(&p, t, rx)) {
                case CAN_RATE_SWITCH: gecis++; can_rate_switched(&p, t, rx); break;
                case CAN_RATE_LOCKED_NEW: yeni++; kilit++; break;
                case CAN_RATE_LOCKED: kilit++; break;
                default: break;
            }
        }
    }
};

int main(void)
{
    printf("\n[1] arama\n");
    { Sim s(500, 500); s.kos(300); check(s.p.locked && s.gecis == 0 && s.yeni == 0, "kayıtlı hız doğruysa hemen kilitlenir, flash'a yazılmaz"); }
    const uint32_t H[] = {125, 250, 500, 1000};
    bool hepsi = true;
    for (uint32_t a : H) for (uint32_t b : H) { Sim s(a, b); s.kos(6000); if (!s.p.locked || s.p.kbps != b || s.p.saved != b || s.yeni != (a != b)) hepsi = false; }
    check(hepsi, "16 kayıtlı/gerçek hız çiftinin hepsi 6 sn içinde bulunur");
    { Sim s(0, 1000); s.kos(6000); check(s.p.kbps == 1000 && s.p.locked, "geçersiz kayıt aramayı bozmaz"); }
    { Sim s(250, 500, 0xFFFFFFFFu - 2000); s.kos(6000); check(s.p.locked && s.p.kbps == 500, "ms sayacı taşarken de bulur"); }

    printf("\n[2] sessiz hat ve araç değişimi\n");
    { Sim s(250, 0); s.kos(60000); check(!s.p.locked && s.yeni == 0 && s.p.saved == 250, "sessiz hatta kilitlenmez, kayıt değişmez");
      s.gercek = 500; s.kos(7500); check(s.p.locked && s.p.kbps == 500, "kontak açılınca bulur"); }
    { Sim s(500, 500); s.kos(5000); s.gercek = 0; s.kos(2000); s.gercek = 500; s.kos(500);
      check(s.p.locked && s.gecis == 0 && s.kilit == 1, "2 sn'lik kesinti aramayı başlatmaz");
      s.gercek = 250; s.kos(12000); check(s.p.locked && s.p.kbps == 250 && s.yeni == 1, "başka hızdaki araca geçince yeniden bulur"); }
    { can_rate_policy_t p; can_rate_init(&p, 500, 0, 0); check(can_rate_step(&p, 100, 2) == CAN_RATE_NONE && !p.locked, "2 frame kilitlemeye yetmez"); }

    printf("\n[3] akış satırı\n");
    char b[CAN_STREAM_LINE_MAX]; const uint8_t d[8] = {0x17,0x29,0x32,0,0x4C,0x32,0x32,0x32};
    size_t n = can_stream_format(b, sizeof b, 12005, 0x208, false, d, 8);
    check(std::string(b, n) == "CAN,12005,0x00000208,0,8,17 29 32 00 4C 32 32 32\n", "uygulamanın beklediği biçim");
    n = can_stream_format(b, sizeof b, 5, 0x18FEF100, true, d, 0);
    check(std::string(b, n) == "CAN,5,0x18FEF100,1,0,\n", "boş veri, 29 bit");
    n = can_stream_format(b, sizeof b, 0xFFFFFFFFu, 0x1FFFFFFF, true, d, 99);
    check(n > 0 && n < sizeof b && b[n-1] == '\n', "en uzun satır sığar");
    check(can_stream_format(b, 10, 1, 1, false, d, 8) == 0, "küçük tamponda yazmaz");

    printf("\n%d geçti, %d başarısız\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
