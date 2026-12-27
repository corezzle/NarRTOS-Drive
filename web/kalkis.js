/*
 * Corezzle CAN — kalkış yardımcısı: debriyajın kavradığı anı motordan anlar, sürücüyü sesle yönlendirir.
 * Yalnız dinlenen değerleri kullanır, araca hiçbir şey göndermez. DOM'suz; ses ve ekran app.js'te.
 *
 * Kavrama nasıl anlaşılır: araç pedal oranı yayınlamıyor (yalnız basılı/serbest). Rölantide, gaza basılmadan
 * debriyaj kavrayınca motor yük altına girer: devir düşer, motor beyni torku artırır. Peugeot kaydında üç
 * denemenin üçünde tork 0'dan 6-10 Nm'ye çıktı, devir ~750'den ~690'a indi. İkisi birlikte aranır; yalnız biri
 * (klima, direksiyon, rölanti dalgalanması) yetmez.
 */
(function (kok) {
  'use strict';
  const A = {
    TORK_ARTIS: 2.5,     // Nm, boştaki torka göre
    DEVIR_DUSUS: 25,    // d/dk, boştaki devre göre
    SURE_MS: 60,        // iki koşul bu kadar süre birlikte sağlanmalı
    GAZ_YOK: 3,         // % — altı "gaza basılmıyor"
    TORK_BIRAKTI: 1.5,   // Nm, yük bunun altına inerse kavrama kaçtı
    YUMUSAT_MS: 50,     // tork 2 Nm'lik adımlarla gelir, 4 ile 6 arasında gidip gelir
    HAZIR_MS: 1500,     // debriyaj basılı ve rölanti bu kadar süre sakin kalınca başlangıç değerleri öğrenilmiş sayılır
    ROLANTI_OYNAMA: 20, ROLANTI_EN_COK: 950,   // d/dk; motor yeni çalıştıysa devir yüksektir, beklenir
    BIRAKTI_MS: 300,    // yük bu kadar süre kalkarsa kavrama kaçtı
    STOP_DEVIR: 600,    // altında motor stop etmek üzere
    YURUDU: 2,          // km/sa
    KAYIYOR: 1,         // km/sa; kavrama yokken bu hız, aracın kendi başına kaydığını gösterir
    YANIK_DEVIR: 2500, YANIK_MS: 3000,
    // El freni ne zaman inebilir: motorun aracı tutacak torku. HESAP, araçta denenmedi: ~1250 kg, teker 0,3 m,
    // 1. vites toplam ~13,6 → eğimin her %1'i için ~2,7 Nm. Eğim bilinmiyorsa ~%9'luk yokuş varsayılır.
    TORK_YUZDE: 2.7, TORK_EN_AZ: 8, TORK_BILINMEYEN: 25, YETER_MS: 250,
    YOKUS: 4,           // % — üstünde el freni istenir
    KAYMA_ORAN: 0.3, KAYMA_G: 0.025,   // yokuş yönündeki ivme bu kadar düşerse geri kaçıyor
  };

  const SOZ = {
    hazir: 'Hazır. Debriyajı yavaşça bırak.',
    kavradi: 'Kavradı. Ayağını orada tut.',
    elcek: 'Yokuştasın. El frenini çek.',
    gaz: 'Biraz gaz ver.',
    indir: 'Şimdi el frenini indir.',
    fren: 'Şimdi freni yavaşça bırak.',
    kacti: 'Kaçırdın. Debriyaja bas, yeniden yavaşça bırak.',
    stop: 'Debriyaja bas!',
    durdu: 'Motor durdu. Frene bas, vitesi boşa al.',
    kayiyor: 'Frene bas! Araç kayıyor.',
    yanik: 'Gazı azalt, debriyaj ısınıyor.',
    ileri: 'Güzel, ilerliyorsun. Debriyajı yavaşça bırak.',
    // Araç yön bilgisi yayınlamıyor (0x38D'nin yön alanı giderken de boş): ileri mi geri mi kesin bilinemez, bu yüzden ikisi de söylenir.
    yurudu: 'Araç yürüdü. Geri gidiyorsan frene bas.',
  };

  const carp = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  /**
   * Eğim: `duz` = araç düz yerdeyken ölçülen ivme (kart araca nasıl takılırsa takılsın bir kez sıfırlanır).
   * h = duran aracın ivmesinin düz duruma dik parçası; boyu eğimi verir. Araç yokuş aşağı serbest kayınca bu
   * parça azalır, yukarı kalkınca artar: ileri/geri buradan ayrılır, kartın yönünü bilmek gerekmez.
   */
  function egimHesapla(duz, a) {
    const n = Math.sqrt(carp(duz, duz)); if (!(n > 0.8 && n < 1.2)) return null;
    const g = duz.map(x => x / n), d = carp(a, g), h = a.map((x, i) => x - d * g[i]), b = Math.sqrt(carp(h, h));
    return d > 0.5 ? { yuzde: b / d * 100, h, boy: b } : null;
  }

  class Kalkis {
    /** duz: [x,y,z] g (egimHesapla) ya da null */
    constructor(duz) { this.duz = duz || null; this.sifirla(); }
    sifirla() { this.durum = 'bekle'; this.bazTork = null; this.bazDevir = null; this.t0 = null; this.tAday = null; this.tYuksuz = null; this.tKavradi = null; this.tYanik = null; this.sonT = null; this.yT = null; this.yD = null; this.ivme = null; this.duran = null; this.egim = null; this.tYeter = null; this.dendi = {}; }

    /**
     * v = { hiz, devir, tork, gaz, debriyaj, fren, elfreni }, t = ms, ivme = [x,y,z] g ya da null (sensör yok). Dönen: olay adı (SOZ anahtarı) ya da null.
     * Değerlerden biri eksikse (null) hiçbir şey söylenmez, baştan başlanır.
     */
    adim(v, t, ivme) {
      if (Object.values(v).some(x => x === null || x === undefined)) { this.sifirla(); return null; }
      const dt = this.sonT === null ? 0 : t - this.sonT; this.sonT = t;
      if (ivme) { const k = this.ivme ? Math.min(1, dt / 100) : 1; this.ivme = ivme.map((x, i) => (this.ivme ? this.ivme[i] : x) * (1 - k) + x * k); } else this.ivme = null;
      if (v.devir < 300) {
        const calisiyordu = this.durum === 'hazir' || this.durum === 'kavradi';
        this.sifirla(); return calisiyordu ? 'durdu' : null;
      }
      const gazsiz = v.gaz < A.GAZ_YOK, y = Math.min(1, dt / A.YUMUSAT_MS);
      this.yT = this.yT === null ? v.tork : this.yT + (v.tork - this.yT) * y;
      this.yD = this.yD === null ? v.devir : this.yD + (v.devir - this.yD) * y;

      if (this.durum === 'bekle') {
        if (v.hiz > 0.5 || !v.debriyaj || !gazsiz) { this.t0 = null; return null; }
        if (this.t0 === null) { this.t0 = t; this.bazTork = v.tork; this.bazDevir = v.devir; }
        this._baz(dt, 500);
        if (this.yD > A.ROLANTI_EN_COK || Math.abs(this.yD - this.bazDevir) > A.ROLANTI_OYNAMA) this.t0 = t;
        if (t - this.t0 < A.HAZIR_MS) return null;
        this.durum = 'hazir'; this.tAday = null;
        this._dur();
        return this.egim && this.egim.yuzde >= A.YOKUS && !v.elfreni ? 'elcek' : 'hazir';
      }

      if (this.durum === 'hazir') {
        if (v.hiz === 0) this._dur(dt);
        if (v.hiz > 0 && this._yon() < 0) { this.sifirla(); this.durum = 'gidiyor'; return 'kayiyor'; }
        if (v.hiz > A.KAYIYOR) { this.sifirla(); this.durum = 'gidiyor'; return 'kayiyor'; }   // kavramadan hareket: araç kayıyor
        if (!v.debriyaj) { this.sifirla(); return null; }                                       // boşa alıp bıraktı
        const yuk = gazsiz && this.yT >= this.bazTork + A.TORK_ARTIS && this.yD <= this.bazDevir - A.DEVIR_DUSUS;
        if (yuk) {
          if (this.tAday === null) this.tAday = t;
          if (t - this.tAday >= A.SURE_MS) { this.durum = 'kavradi'; this.tKavradi = t; this.tYuksuz = null; this.tYanik = null; this.dendi = {}; this.tYeter = null; return 'kavradi'; }
        } else { this.tAday = null; if (gazsiz && this.yT < this.bazTork + A.TORK_ARTIS / 2) this._baz(dt, 1500); }
        return null;
      }

      if (this.durum === 'kavradi') {
        const yon = v.hiz > 0 ? this._yon() : 0;
        if (yon < 0) { this.sifirla(); this.durum = 'gidiyor'; return 'kayiyor'; }
        if (v.hiz > A.YURUDU) { const olculdu = yon > 0; this.sifirla(); this.durum = 'gidiyor'; return olculdu ? 'ileri' : 'yurudu'; }
        if (gazsiz && v.devir < A.STOP_DEVIR) { this.durum = 'hazir'; this.tAday = null; return 'stop'; }
        if (gazsiz && this.yT < this.bazTork + A.TORK_BIRAKTI) {
          if (this.tYuksuz === null) this.tYuksuz = t;
          if (t - this.tYuksuz >= A.BIRAKTI_MS) { this.durum = 'hazir'; this.tAday = null; return 'kacti'; }
        } else this.tYuksuz = null;
        if (v.devir > A.YANIK_DEVIR) {
          if (this.tYanik === null) this.tYanik = t;
          if (t - this.tYanik >= A.YANIK_MS) { this.tYanik = t; return 'yanik'; }
        } else this.tYanik = null;
        const gecen = t - this.tKavradi, soyle = ad => { if (this.dendi[ad]) return null; this.dendi[ad] = true; return ad; };
        if (this.yT >= this.bazTork + this.yeter()) { if (this.tYeter === null) this.tYeter = t; } else this.tYeter = null;
        const yeterli = this.tYeter !== null && t - this.tYeter >= A.YETER_MS;
        if (gecen < 1500) return null;                        // "kavradı, tut" sözü bitsin
        if (yeterli && v.elfreni) return soyle('indir');
        if (yeterli && v.fren) return soyle('fren');
        if (!yeterli && gazsiz) return soyle('gaz');
        return null;
      }

      if (this.durum === 'gidiyor' && v.hiz < 0.5 && v.debriyaj) this.sifirla();
      return null;
    }

    /** El freni inmeden önce istenen tork artışı (Nm). */
    yeter() { return this.egim ? Math.max(A.TORK_EN_AZ, this.egim.yuzde * A.TORK_YUZDE) : A.TORK_BILINMEYEN; }
    /** Araç dururken ivmeyi ve eğimi öğren. */
    _dur(dt) {
      if (!this.ivme) { this.duran = this.egim = null; return; }
      const k = this.duran && dt !== undefined ? Math.min(1, dt / 1000) : 1;
      this.duran = this.ivme.map((x, i) => (this.duran ? this.duran[i] : x) * (1 - k) + x * k);
      this.egim = this.duz ? egimHesapla(this.duz, this.duran) : null;
    }
    /** -1 geri kaçıyor, 1 ileri, 0 bilinmiyor (sensör yok, düz yer ya da değişim küçük). */
    _yon() {
      const e = this.egim; if (!e || !this.ivme || e.yuzde < A.YOKUS) return 0;
      const fark = carp(this.ivme.map((x, i) => x - this.duran[i]), e.h.map(x => x / e.boy)), esik = Math.max(A.KAYMA_G, e.boy * A.KAYMA_ORAN);
      return fark <= -esik ? -1 : fark >= esik ? 1 : 0;
    }
    /** Boştaki tork ve devri yavaşça öğren (tau ms). */
    _baz(dt, tau) { const k = Math.min(1, dt / tau); this.bazTork += (this.yT - this.bazTork) * k; this.bazDevir += (this.yD - this.bazDevir) * k; }
  }

  const disari = { Kalkis, SOZ, AYAR: A, egimHesapla };
  kok.KALKIS = disari;
  if (typeof module !== 'undefined' && module.exports) module.exports = disari;
})(typeof window !== 'undefined' ? window : globalThis);
