#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Handle dipakai task_alarm untuk mengukur sisa stack (diagnosa).
extern TaskHandle_t s_kipas_task;

// Task baca DHT11 tiap 1 detik lalu memutuskan kipas lewat aturan suhu.
void task_kipas_mulai(void);