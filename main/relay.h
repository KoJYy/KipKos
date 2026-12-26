#pragma once
#include <stdbool.h>

// Relay 2-channel. IN1 = kipas (otomatis dari suhu), IN2 = lampu (manual dari web).
// Kedua channel aktif-LOW: 0 = gulungan ON, 1 = OFF.
// Keduanya boot-safe: mati sampai ada yang menyuruh nyala.
void relay_init(void);
void relay_kipas_set(bool nyala);  // IN1 = GPIO16 (D0)
void relay_lampu_set(bool nyala);  // IN2 = GPIO14 (D5)
