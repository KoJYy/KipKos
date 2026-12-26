#pragma once
#include <stdbool.h>

// Validasi input jam alarm dari web. jam 0..23, menit 0..59.
// Tanpa ini, set salah = alarm diam-diam tidak akan pernah bunyi
// (misal user ketik 25, web diam-diam terima, alarm gak nyala).
bool alarm_set_valid(int jam, int menit);

// True = harus bunyi sekarang. Exact match jam+menit, DAN belum pernah bunyi
// untuk menit itu (latch). Pemanggil me-reset latch begitu menit berubah.
bool alarm_perlu_bunyi(int jam_skrg, int menit_skrg,
                       int jam_set, int menit_set,
                       bool sudah_bunyi);
