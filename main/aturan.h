#pragma once
#include <stdbool.h>

// Aturan kipas KipKos. suhu_x10 = suhu DHT x10 (281 = 28.1C).
// true = kipas ON.
bool kipas_putuskan(int suhu_x10);
