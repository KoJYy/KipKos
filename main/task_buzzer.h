#pragma once
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Handle dipakai task_alarm untuk mengukur sisa stack (diagnosa).
extern TaskHandle_t s_buzzer_task;

// Buzzer = piezo PASIF 2 kaki (bukan modul aktif 3 pin). Piezo butuh
// tegangan bolak-balik; diberi tegangan DC statis dia cuma "pop" sekali
// lalu diam. Karena itu driver memutar square wave 2700 Hz (resonansi
// unit ini) via PWM hardware SDK (driver/pwm.h) — bit-bang dari task
// bunyinya sember karena WiFi mempreempt task tiap beacon.
//
// Polaritas piezo tidak seragam antar komponen, tapi square wave 2 kHz
// berbunyi di kedua polaritas — jadi aman tanpa perlu tahu kaki mana
// yang positif.

void buzzer_init(void);

// Ganti frekuensi bunyi (100-8000 Hz). Piezo punya frekuensi resonansi —
// di situ SPL jauh lebih besar. Default 2700 Hz (resonansi unit ini);
// /on?hz=N dari web tetap bisa buat sweep unit lain.
void buzzer_set_hz(int hz);

// Bunyi tanpa henti (user: "C iya gak ada auto stop, gas"). Satu-satunya
// cara berhenti adalah buzzer_diam() dari task_alarm saat tombol ditekan.
// Berjalan di task terpisah supaya pemanggil tidak ikut terblokir 400 ms.
void buzzer_mulai(void);

// Hentikan bunyi. Aman dipanggil kapan saja, termasuk sebelum mulai.
void buzzer_diam(void);

// True kalau sedang berbunyi — dipakai halaman web untuk menampilkan
// status alarm.
bool buzzer_lagi_bunyi(void);