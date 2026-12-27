/*
 * Corezzle CAN — araç göstergesi: bilinen araçların mesajlarını adıyla gösterir (DOM'suz, testte de çalışır).
 * Tanımlar standart değildir; her biri gerçek araçta, yalnız dinleyerek bulundu. Yeni araç = ARACLAR'a bir kayıt.
 * bayt.bit numaraları 0'dan sayılır (B0 = ilk bayt).
 * Peugeot tanımları PSA-RE listesiyle de karşılaştırıldı (github.com/prototux/PSA-RE, AEE2010.full/HS.IS, Apache-2.0;
 * orada bayt 1'den sayılır). Listede olup araçta doğrulanmayan sinyal buraya eklenmez.
 */
(function (kok) {
  'use strict';
  const TAZE_MS = 3000;            // bu süredir gelmeyen mesajın değeri gösterilmez (kontak kapandı, kablo çıktı); en seyreği 1 sn'de bir
  const KIMLIK_MS = 5000;          // tanıma mesajı saniyede bir gelir
  const u16 = (d, i) => d[i] * 256 + d[i + 1];
  const sayi = (i, bolen) => d => { const v = u16(d, i); return v === 0xFFFF ? null : v / bolen; };   // 0xFFFF: araç "geçersiz" diyor
  const u24 = i => d => { const v = d[i] * 65536 + u16(d, i + 1); return v === 0xFFFFFF ? null : v; };
  const bit = (b, k) => d => !!(d[b] >> k & 1);

  const ARACLAR = [{
    kod: 'peugeot-208-2013', ad: 'Peugeot 208 (2013)', marka: 'Peugeot',
    // 0x4D2: şasi numarasının ilk üç harfi (üretici kodu)
    tani: { id: 0x4D2, uygun: d => String.fromCharCode(...d) === 'VF3' },
    sinyaller: [
      { ad: 'Araç hızı', id: 0x38D, dlc: 7, oku: sayi(0, 100), birim: 'km/sa' },
      { ad: 'Motor devri', id: 0x208, dlc: 8, oku: sayi(0, 8), birim: 'd/dk' },
      // Araç 1-6'yı hız ve devirden hesaplar: dururken ya da debriyaj basılıyken "boş" bildirir; geri vites dururken de görünür.
      { ad: 'Vites', id: 0x348, dlc: 8, oku: d => ({ 0: 'boş', 1: '1', 2: '2', 3: '3', 4: '4', 5: '5', 6: '6', 9: 'geri' })[d[0] >> 4] || null, vurguMetin: 'geri' },
      { ad: 'Debriyaj', id: 0x348, dlc: 8, oku: d => [false, true, null, null][d[4] >> 3 & 3], evet: 'basılı', hayir: 'serbest' },
      { ad: 'Fren', id: 0x208, dlc: 8, oku: bit(4, 1), evet: 'basılı', hayir: 'serbest' },
      { ad: 'Sol sinyal', id: 0x452, dlc: 5, oku: bit(0, 5), evet: 'açık', hayir: 'kapalı' },
      { ad: 'Sağ sinyal', id: 0x452, dlc: 5, oku: bit(0, 4), evet: 'açık', hayir: 'kapalı' },
      { ad: 'Sürücü kapısı', id: 0x412, dlc: 8, oku: bit(6, 3), evet: 'açık', hayir: 'kapalı' },
      { ad: 'Sürücü kemeri', id: 0x572, dlc: 8, oku: d => [null, false, true, null][d[0] >> 6], evet: 'takılı', hayir: 'takılı değil', vurguHayir: true },
      { ad: 'El freni', id: 0x412, dlc: 8, oku: bit(0, 3), evet: 'çekili', hayir: 'bırakılmış' },
      { ad: 'Kısa farlar', id: 0x612, dlc: 8, oku: bit(1, 1), evet: 'açık', hayir: 'kapalı' },
      { ad: 'Motor arıza ışığı', id: 0x488, dlc: 8, oku: bit(3, 2), evet: 'yanıyor', hayir: 'sönük' },
      { ad: 'Motor suyu', id: 0x488, dlc: 8, oku: d => d[0] === 0xFF ? null : d[0] - 40, birim: '°C' },
      { ad: 'Yakıt', id: 0x612, dlc: 8, oku: d => d[3] === 0xFF ? null : d[3] / 2, birim: 'litre' },
      // Akü: gerilim fren beyninin ölçümüyle, doluluk 0x4F2 ile aynı çıktı. Doluluk aracın kendi tahminidir.
      { ad: 'Akü gerilimi', id: 0x592, dlc: 8, oku: d => { const v = (d[3] & 31) << 6 | d[4] >> 2; return v === 0x7FF ? null : v / 100 + 5; }, birim: 'V', hane: 1, dusuk: 12 },
      { ad: 'Akü doluluğu', id: 0x592, dlc: 8, oku: d => d[0] > 100 ? null : d[0], birim: '%', dusuk: 50 },
      { ad: 'Kilometre', id: 0x552, dlc: 8, oku: u24(4), birim: 'km', binlik: true },
      { ad: 'Dış sıcaklık', id: 0x5B2, dlc: 8, oku: d => d[2] === 0xFF ? null : d[2] / 2 - 40, birim: '°C', hane: 1 },
    ],
    // Kalkış yardımcısının girdileri (kalkis.js): son mesajlardan; tetik = en sık gelen, devri taşıyan mesaj
    kalkis: {
      tetik: 0x208,
      oku: al => {
        const m = al(0x208, 8), h = al(0x38D, 7), g = al(0x412, 8), d = al(0x348, 8), hiz = h && sayi(0, 100)(h), devir = m && sayi(0, 8)(m), deb = d && d[4] >> 3 & 3;
        return { hiz, devir, tork: m && m[2] * 2 - 100, gaz: m && m[3] / 2, fren: m && bit(4, 1)(m), elfreni: g && bit(0, 3)(g), debriyaj: d && deb < 2 ? deb === 1 : null };
      },
    },
  }];

  // dusuk: değer bunun altındaysa kutu uyarı rengine döner; vurguHayir: uyarı rengi "hayır" durumunda.
  /**
   * son(id) → { data, alindi } (11 bit kimliğin son mesajı) ya da undefined; simdi aynı saatle ms.
   * secim: ARACLAR'daki kod ya da 'oto'. Elle seçilen araç, hatta BAŞKA bir üretici kodu görülürse kullanılmaz
   * (uymuyor: true): yanlış aracın mesajları doğruymuş gibi gösterilmesin.
   * Dönen: { arac: tanım | null, uymuyor, degerler: [{ metin, aktif }] }; değer yoksa ya da eskiyse metin '—'.
   */
  function aracOku(son, simdi, secim) {
    const taze = (id, ms) => { const f = son(id); return f && simdi - f.alindi <= ms ? f.data : null; };
    const secilen = ARACLAR.find(a => a.kod === secim), kimlik = a => { const d = taze(a.tani.id, KIMLIK_MS); return d ? a.tani.uygun(d) : null; };
    const uymuyor = !!secilen && kimlik(secilen) === false;
    const arac = uymuyor ? null : secilen ? (secilen.sinyaller.some(s => taze(s.id, TAZE_MS)) ? secilen : null) : ARACLAR.find(a => kimlik(a)) || null;
    if (!arac) return { arac: null, uymuyor, degerler: [] };
    return { arac, uymuyor, degerler: arac.sinyaller.map(s => {
      const d = taze(s.id, TAZE_MS);
      const v = d && d.length === s.dlc ? s.oku(d) : null;   // uzunluk farklıysa başka bir mesajdır
      if (v === null) return { metin: '—', aktif: false };
      if (typeof v === 'string') return { metin: v, aktif: v === s.vurguMetin };
      return typeof v === 'boolean' ? { metin: v ? s.evet : s.hayir, aktif: s.vurguHayir ? !v : v } : { metin: s.binlik ? Math.round(v).toLocaleString('tr-TR') : v.toFixed(s.hane || 0).replace('.', ','), aktif: v < s.dusuk };
    }) };
  }

  /**
   * Kalkış yardımcısı için anlık değerler; 0,5 sn'den eski mesaj null sayılır. Araç tanınmıyorsa null.
   * alindi ve simdi KARTIN saatiyle verilir: bilgisayar ya da telefon bir an takılırsa birikmiş mesajlar eski sayılmasın.
   */
  function kalkisOku(arac, son, simdi) {
    if (!arac || !arac.kalkis) return null;
    return arac.kalkis.oku((id, dlc) => { const f = son(id); return f && simdi - f.alindi <= 500 && f.data.length === dlc ? f.data : null; });
  }

  const disari = { ARACLAR, aracOku, kalkisOku };
  kok.ARAC = disari;
  if (typeof module !== 'undefined' && module.exports) module.exports = disari;
})(typeof window !== 'undefined' ? window : globalThis);
