#!/usr/bin/env python3
"""Generate tabel jadwal solat Jember 1 tahun -> main/jadwal_tabel.h

Jember -8.14, 113.69. Metode Kemenag RI (aladhan method=20), Asr Syafi'i
(school=0). Rentang: 2026-10-11 s/d 2027-10-10 (365 hari) — hari kepasang
firmware. Lewat tanggal akhir, firmware bilang "jadwal perlu update";
regenerate ulang script ini + flash.

Pakai: python3 tools/gen_jadwal.py  (butuh internet, stdlib saja)
"""
import json
import sys
import urllib.request

LAT, LON = -8.14, 113.69
TAHUN_AWAL, BULAN_AWAL, TGL_AWAL = 2026, 10, 11
NAMA = ["SUBUH", "ZUHUR", "ASAR", "MAGHRIB", "ISYA"]
KUNCI = ["Fajr", "Dhuhr", "Asr", "Maghrib", "Isha"]


def fetch_month(year, month):
    url = (f"https://api.aladhan.com/v1/calendar/{year}/{month}"
           f"?latitude={LAT}&longitude={LON}&method=20&school=0")
    with urllib.request.urlopen(url, timeout=30) as r:
        data = json.load(r)
    if data.get("code") != 200:
        sys.exit(f"API gagal {year}-{month}: {data}")
    return data["data"]  # list hari, bukan {days: ...}


def ke_menit(teks):
    # "03:46 (WIB)" -> 226
    hm = teks.strip().split()[0].split(":")
    return int(hm[0]) * 60 + int(hm[1])


def main():
    baris = []  # (tanggal_label, [5 menit])
    for tahun, bulan in [(2026, 10), (2026, 11), (2026, 12)] + [
            (2027, b) for b in range(1, 13)]:
        days = fetch_month(tahun, bulan)
        for d in days:
            g = d["date"]["gregorian"]  # "11-10-2026" DD-MM-YYYY
            tgl, bln, thn = (int(x) for x in g["date"].split("-"))
            if (thn, bln, tgl) < (TAHUN_AWAL, BULAN_AWAL, TGL_AWAL):
                continue
            menit = [ke_menit(d["timings"][k]) for k in KUNCI]
            baris.append((f"{thn:04d}-{bln:02d}-{tgl:02d}", menit))
            if len(baris) == 365:
                break
        if len(baris) == 365:
            break

    if len(baris) != 365:
        sys.exit(f"baru {len(baris)} hari, harus 365")

    out = ["// DIHASILKAN tools/gen_jadwal.py — JANGAN edit tangan.",
           f"// Jember ({LAT},{LON}) Kemenag RI, Asr Syafi'i.",
           f"// Rentang {baris[0][0]} s/d {baris[-1][0]} (365 hari).",
           f"// Kolom: {', '.join(NAMA)} — menit sejak 00:00 WIB.",
           "#define JADWAL_HARI 365",
           "static const uint16_t s_jadwal[JADWAL_HARI][5] = {"]
    for tgl, m in baris:
        out.append("    {" + ", ".join(f"{x:4d}" for x in m) + "},  // " + tgl)
    out.append("};")

    path = "main/jadwal_tabel.h"
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")
    print(f"OK {path}: {baris[0][0]} .. {baris[-1][0]}")


if __name__ == "__main__":
    main()
