#include "task_kipas.h"

#include "app_status.h"
#include "aturan.h"
#include "dht11.h"
#include "relay.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define JEDA_MS 1000

// Handle dipakai task_alarm untuk mengukur sisa stack (diagnosa).
TaskHandle_t s_kipas_task = NULL;

static void loop_kipas(void *arg)
{
    (void)arg;
    int suhu_x10 = 0;
    int lembap_x10 = 0;
    bool nyala_lama = false;

    for (;;) {
        if (dht11_baca(&suhu_x10, &lembap_x10)) {
            app_suhu_x10 = suhu_x10;
            app_lembap_x10 = lembap_x10;
            app_dht_valid = true;

            // Mode manual (web /kipas?on=N): keputusan dipegang user,
            // aturan suhu diabaikan sampai /kipas?auto=1. Sensor tetap
            // dibaca supaya tampilan suhu di web hidup.
            if (!app_kipas_manual) {
                bool nyala = kipas_putuskan(suhu_x10);
                relay_kipas_set(nyala);
                app_kipas_nyala = nyala;
                if (nyala != nyala_lama) {
                    printf("kipas %s (suhu %d.%d C)\n",
                           nyala ? "NYALA" : "mati", suhu_x10 / 10,
                           (suhu_x10 < 0 ? -suhu_x10 : suhu_x10) % 10);
                }
                nyala_lama = nyala;
            }
        } else {
            // Bacaan gagal: pakai nilai lama, JANGAN matiin kipas. Kalau
            // sensor loose sebentar, kipas yang sedang dingin tetap jalan.
            app_dht_valid = false;
            printf("DHT gagal: %s\n", dht11_status());
        }

        // pdMS_TO_TICKS wajib, bukan angka mentah: CONFIG_FREERTOS_HZ=100
        // jadi vTaskDelay(1000) = 10 detik, bukan 1.
        vTaskDelay(pdMS_TO_TICKS(JEDA_MS));
    }
}

void task_kipas_mulai(void)
{
    xTaskCreate(loop_kipas, "kipas", 4096, NULL, 5, &s_kipas_task);
}