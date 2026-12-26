#include "jadwal.h"

#include <stddef.h>

#include "nvs.h"
#include "wifi.h"

// Tabel hasil tools/gen_jadwal.py — 365 baris x 5 kolom, menit sejak
// 00:00 WIB. Konstanta di flash rodata, tidak memakan RAM data.
#include "jadwal_tabel.h"

#define TAHUN_AWAL  2026
#define BULAN_AWAL  10
#define TGL_AWAL    11

static const char *s_nama[SOLAT_JML] = {
    "Subuh", "Zuhur", "Asar", "Maghrib", "Isya"
};

// Toggle per waktu. true = solat ini berbunyi. Default ON — user memang
// minta alarm solat 5 waktu; matikan per-baris dari web kalau perlu.
static bool s_aktif[SOLAT_JML] = { true, true, true, true, true };

// days_from_civil (Howard Hinnant): jumlah hari sejak epoch proleptik.
// Dipakai buat cari indeks baris tabel dari tanggal hari ini tanpa
// tabel bulan kabisat.
static long hari_epoch(int y, unsigned m, unsigned d)
{
    y -= (int)m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (m + (m > 2 ? -3u : 9u)) + 2u) / 5u + d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097L + (long)doe - 719468L;
}

// -1 = belum sync NTP; -2 = di luar rentang tabel; >=0 = indeks baris.
static int indeks_hari_ini(void)
{
    int y, m, d;
    if (!info_tanggal(&y, &m, &d)) {
        return -1;
    }
    long idx = hari_epoch(y, (unsigned)m, (unsigned)d) -
               hari_epoch(TAHUN_AWAL, BULAN_AWAL, TGL_AWAL);
    if (idx < 0 || idx >= JADWAL_HARI) {
        return -2;
    }
    return (int)idx;
}

void solat_muat(void)
{
    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READONLY, &h) != ESP_OK) {
        return;  // belum pernah diset — pakai default (ON semua)
    }
    size_t len = sizeof(s_aktif);
    // Kalau tidak ada / salah ukuran, s_aktif tetap default.
    nvs_get_blob(h, "solat", s_aktif, &len);
    nvs_close(h);
}

const char *solat_nama(int i)
{
    return (i >= 0 && i < SOLAT_JML) ? s_nama[i] : "?";
}

bool solat_waktu(int i, int *jam, int *menit)
{
    if (i < 0 || i >= SOLAT_JML) {
        return false;
    }
    int idx = indeks_hari_ini();
    if (idx < 0) {
        return false;
    }
    *jam = s_jadwal[idx][i] / 60;
    *menit = s_jadwal[idx][i] % 60;
    return true;
}

bool solat_aktif(int i)
{
    return (i >= 0 && i < SOLAT_JML) && s_aktif[i];
}

void solat_set_aktif(int i, bool aktif)
{
    if (i < 0 || i >= SOLAT_JML) {
        return;
    }
    s_aktif[i] = aktif;
    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "solat", s_aktif, sizeof(s_aktif));
        nvs_commit(h);
        nvs_close(h);
    }
}

bool solat_perlu_bunyi(int jam, int menit)
{
    int idx = indeks_hari_ini();
    if (idx < 0) {
        return false;  // belum sync ATAU jadwal kedaluwarsa — diam
    }
    int menit_skrg = jam * 60 + menit;
    for (int i = 0; i < SOLAT_JML; i++) {
        if (s_aktif[i] && s_jadwal[idx][i] == menit_skrg) {
            return true;
        }
    }
    return false;
}

const char *solat_masalah(void)
{
    int idx = indeks_hari_ini();
    if (idx == -1) {
        return "belum sync NTP";
    }
    if (idx == -2) {
        return "jadwal perlu update";
    }
    return NULL;
}
