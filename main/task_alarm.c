#include "task_alarm.h"

#include "alarm.h"
#include "app_status.h"
#include "jadwal.h"
#include "setelan.h"
#include "task_buzzer.h"
#include "task_kipas.h"
#include "web.h"
#include "wifi.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_wifi.h"

static const char *TAG = "alarm";

// Tombol dismiss eksternal, paralel dengan tombol FLASH onboard (D3).
// Aktif-LOW: DMC internal pull-up menyala saat tombol dilepas, LOW saat ditekan.
#define TOMBOL_GPIO GPIO_NUM_0

#define POLL_JEDA_MS     250
#define DETEK_TEKAN_MS   50   // tombol harus LOW selama ini supaya dihitung ditekan
#define MAKS_TUNGGU_SNTP 20

// Latch: sudah bunyi di menit ini? Di-reset begitu menit berganti, supaya
// besok bunyi lagi.
static bool s_sudah_bunyi = false;

static void setup_tombol(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << TOMBOL_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,  // aktif-LOW
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
}

static bool tombol_ditekan(void)
{
    // Butuh LOW terus selama DETEK_TEKAN_MS. Bounce tombol mekanis bisa
    // beberapa milidetik, tanpa ini satu sentuhan bisa jadi dua.
    if (gpio_get_level(TOMBOL_GPIO) != 0) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(DETEK_TEKAN_MS));
    return gpio_get_level(TOMBOL_GPIO) == 0;
}

static void loop_alarm(void *arg)
{
    (void)arg;
    uint32_t n = 0;

    setup_tombol();
    printf("Menunggu sinkron jam...\n");

    // Keputusan user A: kalau NTP gagal, alarm DIAM — tidak bunyi. Bunyi
    // karena jam tak terduga lebih buruk daripada tidak bunyi sama sekali.
    // task_sntp (di wifi.c) yang menangani sinkron + percobaan ulang; di sini
    // kita cukup menunggu, bukan mengulang sendiri.
    if (tunggu_jam_valid(MAKS_TUNGGU_SNTP)) {
        ESP_LOGI(TAG, "Jam siap, %d slot alarm + jadwal solat siap",
                 SLOT_JML);
    } else {
        ESP_LOGW(TAG, "Jam belum valid setelah %d detik. Alarm TIDAK akan "
                      "bunyi (butuh WiFi + akses internet).", MAKS_TUNGGU_SNTP);
    }

    int menit_lalu = -1;

    for (;;) {
        // Poll tombol dulu, tiap loop. Tidak perlu task/queue terpisah —
        // dismiss cukup sering, dan task ini sudah poll tiap 250 ms.
        if (tombol_ditekan()) {
            buzzer_diam();
            ESP_LOGI(TAG, "Tombol ditekan, bunyi dimatikan");
            s_sudah_bunyi = true;  // supaya tidak bunyi lagi di menit yang sama
        }

        int jam, menit, detik;
        bool valid = info_jam(&jam, &menit, &detik);

        if (!valid) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        wifi_jaga_ip();

        // WiFi putus? connect ulang. Lolosan: asosiasi bisa hilang tanpa event
// DISCONNECTED (mis. AP restart diam-diam), jadi dicek tiap loop.
        if (!wifi_nyala()) {
            esp_wifi_connect();
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        // Reset latch begitu menit berganti.
        if (menit != menit_lalu) {
            menit_lalu = menit;
            s_sudah_bunyi = false;
        }

        // Cek semua sumber alarm menit ini: 5 slot multi + 5 solat.
        // Latch s_sudah_bunyi (reset tiap menit ganti) dipegang di sini —
        // sama seperti single alarm sebelumnya.
        if (!s_sudah_bunyi) {
            bool perlu = false;
            for (int i = 0; i < SLOT_JML; i++) {
                // slot_perlu_bunyi sudah cek aktif + jam/menit cocok.
                if (slot_perlu_bunyi(i, jam, menit)) {
                    perlu = true;
                    ESP_LOGI(TAG, "ALARM slot %d '%s' %02d:%02d — "
                              "bunyi tanpa henti, tekan D3 untuk diam",
                             i + 1, s_slot[i].label, jam, menit);
                    break;  // satu buzzer cukup walau slot lain sama menit
                }
            }
            if (!perlu && solat_perlu_bunyi(jam, menit)) {
                perlu = true;
                ESP_LOGI(TAG, "SOLAT %02d:%02d — bunyi tanpa henti, "
                          "tekan D3 untuk diam", jam, menit);
            }
            if (perlu) {
                s_sudah_bunyi = true;
                buzzer_mulai();
            }
        }

        // Poll 250 ms supaya tombol tetap responsif tanpa spawn task baru.
        vTaskDelay(pdMS_TO_TICKS(POLL_JEDA_MS));

        // Diagnosa stack tiap ~10 detik. Sisa stack terkecil = task yang
        // paling hampir overflow; angka itu tinggal dikurangi dari ukuran
        // stack yang dideklarasikan.
        if (++n % 40 == 0) {
            printf("stack sisa: kipas=%u alarm=%u web=%u buzzer=%u byte\n",
                   (unsigned)uxTaskGetStackHighWaterMark(s_kipas_task),
                   (unsigned)uxTaskGetStackHighWaterMark(NULL),
                   (unsigned)uxTaskGetStackHighWaterMark(s_web_task),
                   (unsigned)uxTaskGetStackHighWaterMark(s_buzzer_task));
        }
    }
}

void task_alarm_mulai(void)
{
    xTaskCreate(loop_alarm, "alarm", 4096, NULL, 5, NULL);
}