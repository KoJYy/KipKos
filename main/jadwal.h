#pragma once
#include <stdbool.h>

// Jadwal solat Jember (Kemenag RI, Asr Syafi'i) — tabel harian di
// jadwal_tabel.h, rentang 2026-10-11 s/d 2027-10-10. Lewat tanggal
// akhir tabel DIAM (konsisten keputusan A: bunyi salah waktu lebih
// buruk daripada tidak bunyi); web menampilkan "perlu update".
//
// Toggle per waktu disimpan di NVS (namespace "kipkos", key "solat").

#define SOLAT_JML 5
// Urutan kolom tabel: 0 Subuh, 1 Zuhur, 2 Asar, 3 Maghrib, 4 Isya

// Load toggle dari NVS. Panggil sekali setelah nvs_flash_init,
// sebelum task_alarm & web jalan.
void solat_muat(void);

// Nama tampilan: "Subuh", "Zuhur", "Asar", "Maghrib", "Isya".
const char *solat_nama(int i);

// Jam:menit solat ke-i HARI INI. False = belum sync NTP ATAU di luar
// rentang tabel.
bool solat_waktu(int i, int *jam, int *menit);

// Status toggle (NVS).
bool solat_aktif(int i);
void solat_set_aktif(int i, bool aktif);

// True = ada solat aktif yang waktunya persis jam:menit sekarang.
// Pemanggil (task_alarm) yang pegang latch per-menit.
bool solat_perlu_bunyi(int jam, int menit);

// Alasan tampilan web kosong: "belum sync NTP" atau "jadwal perlu
// update". NULL = tabel valid untuk hari ini.
const char *solat_masalah(void);
