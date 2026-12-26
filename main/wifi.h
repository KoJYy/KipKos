#pragma once
#include <stdbool.h>
#include <stdint.h>

void wifi_dan_ntp_mulai(void);

// True kalau WiFi sedang terasosiasi ke AP.
bool wifi_nyala(void);

// Tunggu sampai jam dari NTP valid (tahun > 2020). Dipanggil sekali di
// awal task_alarm — sebelum ini, alarm sengaja TIDAK berbunyi (keputusan
// user: NTP gagal = diam, bukan bunyi).
bool tunggu_jam_valid(uint32_t maks_detik);

// Ambil jam lokal (WIB). Return false kalau jam belum valid.
bool info_jam(int *jam, int *menit, int *detik);

// Ambil tanggal lokal (WIB). False kalau belum sync NTP. Dipakai jadwal
// solat buat pilih baris tabel harian.
bool info_tanggal(int *tahun, int *bulan, int *tgl);

const char *wifi_ip_teks(void);

// Kembalikan IP ke .105 kalau berubah (misal habis reconnect). DHCP
// dimatikan, jadi tanpa ini bookmark ke .105 bisa mati diam-diam.
void wifi_jaga_ip(void);