#pragma once

#include <stdbool.h>

// Baca DHT11 sekali. true = sukses. Output x10 (281 = 28.1C, 700 = 70%RH).
// Gagal (timeout/checksum) = false — pemanggil pakai nilai terakhir.
bool dht11_baca(int *suhu_x10, int *lembap_x10);

// DIAGNOSTIK: hasil baca terakhir ("OK" / tahap kegagalan) — utk investigasi akar-cause
const char *dht11_status(void);
