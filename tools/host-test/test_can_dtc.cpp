/** Arıza kodu sorgusunun saf kısmı: gönderim beyaz listesi, ISO-TP, kod metni. GERÇEK src/ derlenir. */
#include "../../src/services/can_dtc_codec.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
static int g_fail = 0, g_pass = 0;
static void check(bool ok, const char* w) { if (ok) { g_pass++; printf("  ✓ %s\n", w); } else { g_fail++; printf("  ✗ %s\n", w); } }
static dtc_event_t f(dtc_rx_t& r, std::initializer_list<int> v) { uint8_t d[8] = {0}; int i = 0; for (int x : v) d[i++] = (uint8_t)x; return dtc_feed(&r, d, 8); }
static std::string kodlar(const dtc_rx_t& r) { std::string s; for (size_t i = 0; i < dtc_count(&r); i++) { char t[6]; dtc_text(&r, i, t); s += (i ? " " : "") + std::string(t); } return s; }

int main(void)
{
    printf("\n[1] gönderilebilecek frame'ler\n");
    uint8_t q[8], fc[8]; dtc_request(q); dtc_flow_control(fc);
    check(dtc_tx_allowed(0x7DF, q) && dtc_tx_allowed(0x7E0, fc) && dtc_tx_allowed(0x7E7, fc), "soru ve devam onayı geçer");
    int izinli = 0;
    for (uint32_t id = 0; id <= 0x7FF; id++) for (int b0 = 0; b0 < 256; b0++) for (int b1 = 0; b1 < 256; b1++) {
        uint8_t d[8] = { (uint8_t)b0, (uint8_t)b1, 0, 0, 0, 0, 0, 0 }; izinli += dtc_tx_allowed(id, d); }
    check(izinli == 9, "11 bit kimlik x ilk iki bayt: 134 milyon frame'den yalnız 9'u geçer");
    uint8_t rp[8]; dtc_rpm_request(rp); int pid = 0;
    for (int b0 = 0; b0 < 256; b0++) for (int b1 = 0; b1 < 256; b1++) for (int b2 = 1; b2 < 256; b2++) { uint8_t d[8] = { (uint8_t)b0, (uint8_t)b1, (uint8_t)b2 }; pid += dtc_tx_allowed(0x7DF, d); }
    check(dtc_tx_allowed(0x7DF, rp) && !dtc_tx_allowed(0x7E0, rp) && pid == 1, "üçüncü baytı dolu tek izinli soru: motor devri (01 0C)");
    uint8_t sil[8] = { 0x01, 0x04 }; check(!dtc_tx_allowed(0x7DF, sil), "kod silme (servis 04) gönderilemez");
    bool dolgu = false; for (int i = 2; i < 8; i++) { uint8_t d[8]; dtc_request(d); d[i] = 1; dolgu |= dtc_tx_allowed(0x7DF, d); }
    check(!dolgu, "fazladan bayt taşıyan soru geçmez");
    check(!dtc_tx_allowed(0x7DF | 0x10000000u, q), "29 bit kimlik geçmez");

    printf("\n[2] cevaplar\n");
    { dtc_rx_t r = {}; check(f(r, {0x02,0x43,0x00}) == DTC_DONE && dtc_count(&r) == 0, "kod yok"); }
    { dtc_rx_t r = {}; check(f(r, {0x06,0x43,0x02,0x04,0x20,0x01,0x71}) == DTC_DONE && kodlar(r) == "P0420 P0171", "iki kod, tek frame"); }
    { dtc_rx_t r = {}; f(r, {0x06,0x43,0x02,0x00,0x00,0xC1,0x23}); check(kodlar(r) == "U0123", "0000 dolgusu kod sayılmaz, U kodu"); }
    { dtc_rx_t r = {};
      check(f(r, {0x10,0x0A,0x43,0x04,0x04,0x20,0x01,0x71}) == DTC_SEND_FC, "uzun cevap: devam onayı istenir");
      check(f(r, {0x21,0x53,0x51,0x92,0x0F}) == DTC_DONE && kodlar(r) == "P0420 P0171 C1351 B120F", "parçalar birleşir, P/C/B kodları"); }
    { dtc_rx_t r = {}; r.buf[0] = 0; f(r, {0x10,42,0x43,20,1,1,1,2}); bool iyi = true; int kalan = 36, sn = 1; dtc_event_t e = DTC_NONE;
      while (kalan > 0) { e = f(r, {0x20 | (sn++ & 15),1,1,1,1,1,1,1}); kalan -= 7; if (kalan > 0 && e != DTC_NONE) iyi = false; }
      check(iyi && e == DTC_DONE && dtc_count(&r) == 20, "20 kod, 7 parça"); }

    { uint16_t x = 0; const uint8_t c[8] = {4,0x41,0x0C,0x0B,0xE4}, y[8] = {4,0x41,0x0D,0,0};
      check(dtc_rpm_parse(c, 8, &x) && x / 4 == 761 && !dtc_rpm_parse(y, 8, &x), "motor devri cevabı: 761 d/dk"); }

    printf("\n[3] bozuk ve ilgisiz\n");
    { dtc_rx_t r = {}; f(r, {0x10,0x0A,0x43,0x04,4,0x20,1,0x71}); check(f(r, {0x22,1,1,1,1}) == DTC_BROKEN && !r.done, "parça atlarsa kod uydurulmaz"); }
    { dtc_rx_t r = {}; check(f(r, {0x1F,0xFF,0x43,0xFF,1,1,1,1}) == DTC_BROKEN, "aşırı uzun cevap reddedilir (taşma yok)"); }
    { dtc_rx_t r = {}; check(f(r, {0x04,0x43,0x05,4,0x20}) == DTC_BROKEN && dtc_count(&r) == 0, "adet ile uzunluk tutmuyorsa reddedilir"); }
    { dtc_rx_t r = {}; check(f(r, {0x03,0x7F,0x03,0x78}) == DTC_PENDING && f(r, {0x02,0x43,0x00}) == DTC_DONE, "'bekle' sonrası gelen cevap alınır"); }
    { dtc_rx_t r = {}; check(f(r, {0x03,0x7F,0x03,0x12}) == DTC_REFUSED && r.nrc == 0x12, "ret kodu"); }
    { dtc_rx_t r = {}; check(f(r, {0x04,0x41,0x0C,0x1A,0xF8}) == DTC_NONE && f(r, {0x21,1,2,3}) == DTC_NONE, "başka sorgunun cevabı yok sayılır"); }
    printf("\n%d geçti, %d başarısız\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
