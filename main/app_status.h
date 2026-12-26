#pragma once
#include <stdbool.h>

// State bersama antar task dan web server. Semua ditulis dari satu task
// dan dibaca dari task lain, jadi harus volatile — tanpa itu, compiler boleh
// menyimpan nilai di register dan task pembaca tidak pernah melihat
// perubahan. Setelan alarm multi & solat tidak di sini (lihat setelan.h
// dan jadwal.h — disimpan di NVS).

extern volatile int    app_suhu_x10;      // suhu DHT11 x10, misal 285 = 28.5C
extern volatile int    app_lembap_x10;    // kelembapan x10
extern volatile bool   app_kipas_nyala;   // status relay kipas (auto ATAU manual)
extern volatile bool   app_kipas_manual;  // true = web pegang kendali, aturan suhu diabaikan
extern volatile bool   app_lampu_nyala;   // relay IN2, manual dari web
extern volatile bool   app_dht_valid;     //false = bacaan terakhir gagal
extern volatile bool   app_wifi_nyala;