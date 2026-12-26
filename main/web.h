#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Handle dipakai task_alarm untuk mengukur sisa stack (diagnosa).
extern TaskHandle_t s_web_task;

// Mulai socket HTTP di port 80. Menunggu WiFi nyala dulu, jadi aman dipanggil
// dari app_main tanpa urutan khusus.
void web_mulai(void);