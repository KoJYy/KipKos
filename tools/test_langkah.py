#!/usr/bin/env python3
"""Host test state machine lampu_hadir.langkah (tanpa ONT/ESP).

Jalankan: python3 test_langkah.py
"""
import sys

from lampu_hadir import langkah

N = 6  # threshold default


def titik(nama, kondisi, harap):
    ok = kondisi == harap
    print(f"{'PASS' if ok else 'FAIL'} {nama}: {kondisi} (harap {harap})")
    return ok


def main() -> int:
    ok = True

    # 1. HP hadir, flag bersih -> diam
    ok &= titik("hadir bersih",
                langkah(True, False, False, 0, False, N), (0, False, None))

    # 2. HP hilang 5x berturut -> belum off (miss naik, aksi None)
    m, f = 0, False
    for i in range(5):
        m, f, a = langkah(False, True, True, m, f, N)
        ok &= titik(f"miss {i+1}", (m, f, a), (i + 1, False, None))

    # 3. miss ke-6, malam + lampu nyala -> off + flag
    ok &= titik("miss ke-6 off",
                langkah(False, True, True, m, f, N), (6, True, "off"))

    # 4. siang -> gak off walau miss sudah cukup
    ok &= titik("siang no-off",
                langkah(False, False, True, 6, False, N), (7, False, None))

    # 5. lampu sudah mati -> gak off (gak buang flag)
    ok &= titik("lampu mati no-op",
                langkah(False, True, False, 6, False, N), (7, False, None))

    # 6. flag terpasang -> gak off-berulang (manual web menang)
    ok &= titik("flag cegah re-off",
                langkah(False, True, True, 9, True, N), (10, True, None))

    # 7. HP balik + flag -> restore on, flag dilepas
    ok &= titik("hadir restore",
                langkah(True, False, False, 3, True, N), (0, False, "on"))

    # 8. HP balik, flag bersih -> diam
    ok &= titik("hadir bersih 2",
                langkah(True, False, False, 3, False, N), (0, False, None))

    # 9. pulih dari off: HP hilang lagi dari nol (flag sudah dilepas)
    ok &= titik("cycle ulang",
                langkah(False, True, True, 0, False, N), (1, False, None))

    print("ALL PASS" if ok else "ADA GAGAL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
