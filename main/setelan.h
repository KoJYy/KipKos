#pragma once
#include <stdbool.h>
#include <stdint.h>

// Alarm multi kayak aplikasi HP: 5 slot, masing-masing jam+menit+label
// + saklar on/off. Disimpan di NVS (namespace "kipkos", key "slot")
// supaya reboot tidak menghapus setelan.

#define SLOT_JML         5
#define SLOT_LABEL_MAKS 15

typedef struct {
    uint8_t jam;                         // 0..23
    uint8_t menit;                       // 0..59
    uint8_t aktif;                       // 0/1 — saklar on/off slot
    char label[SLOT_LABEL_MAKS + 1];     // nama, mis. "DAH SUBBUH"
} slot_t;

// State bersama: web menulis, task_alarm membaca. Perubahan hanya dari
// web task (satu writer), aman tanpa lock selama struct tidak di-
// tambal (ukuran blob NVS = sizeof).
extern slot_t s_slot[SLOT_JML];

// Load dari NVS. Panggil sekali setelah nvs_flash_init. Kalau belum
// pernah disimpan, semua slot mati jam 00:00 label kosong.
void setelan_muat(void);

// Simpan isi s_slot ke NVS (dipanggil web setiap kali user ubah slot).
void setelan_simpan(void);

// True = slot ke-i aktif dan waktunya persis jam:menit sekarang.
// Latch per-menit dipegang pemanggil (task_alarm).
bool slot_perlu_bunyi(int i, int jam, int menit);

// Status lampu terakhir (key "lampu" di NVS yang sama). Dipanggil web
// tiap /lampu?on=X — nulis jarang (cuma pas ganti), aman buat flash.
void setelan_simpan_lampu(bool nyala);

// Baca status lampu terakhir. Belum pernah disimpan = false (mati).
// Dipanggil main.c pas boot biar mati listrik lalu nyala -> lampu
// balik seperti semula, tanpa nunggu HP/STB/router booting.
bool setelan_lampu_terakhir(void);

// Mode kipas terakhir dari /kipas (keys "kipas_m" + "kipas_n").
// Cuma dipanggil web saat user pilih manual/auto — mode auto TIDAK
// disimpan tiap siklus suhu (boros flash), dan memang gak perlu:
// setelah boot, aturan suhu jalan sendiri (self-healing).
void setelan_simpan_kipas(bool manual, bool nyala);

// Baca catatan terakhir /kipas. false = belum pernah disimpan (= auto).
// *nyala cuma bermakna kalau *manual true.
bool setelan_kipas_terakhir(bool *manual, bool *nyala);

// Ganti karakter berbahaya HTML (& ' " < > dan kontrol) jadi '_'.
// Dipakai web saat menyimpan label baru DAN saat membaca label lama
// dari NVS — supaya label tidak bisa nutupin tag di halaman.
void slot_label_bersih(char *s);
