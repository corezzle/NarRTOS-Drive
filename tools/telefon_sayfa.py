#!/usr/bin/env python3
"""web/ altındaki telefon sayfasını tek dosyada birleştirip src/services/phone_page.h üretir.
   arac.js ve kalkis.js Corezzle CAN'den gelir: python3 tools/telefon_sayfa.py [corezzle-can klasörü] ile tazelenir."""
import gzip, pathlib, shutil, sys
K = pathlib.Path(__file__).resolve().parent.parent
if len(sys.argv) > 1:
    for f in ('arac.js', 'kalkis.js'): shutil.copy(pathlib.Path(sys.argv[1]) / 'src' / f, K / 'web' / f)
s = (K / 'web/telefon.html').read_text()
for ad, f in (('/*ARAC*/', 'arac.js'), ('/*KALKIS*/', 'kalkis.js')):
    js = (K / 'web' / f).read_text(); assert s.count(ad) == 1 and '</script' not in js
    s = s.replace(ad, js)
z = gzip.compress(s.encode(), 9, mtime=0)
satir = '\n'.join('    ' + ','.join(f'0x{b:02x}' for b in z[i:i+20]) + ',' for i in range(0, len(z), 20))
(K / 'src/services/phone_page.h').write_text(
    '#pragma once\n/* ÜRETİLDİ: tools/telefon_sayfa.py — elle düzenlemeyin (kaynak: web/). gzip. */\n#include <stdint.h>\n'
    f'static const uint8_t PHONE_PAGE_GZ[{len(z)}] = {{\n{satir}\n}};\n')
print(f'{len(s.encode())} bayt sayfa -> {len(z)} bayt gzip')
