#include "task_buzzer.h"

#include "driver/pwm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BUZZER_GPIO 5  // D1

// Piezo pasif butuh square wave. Versi lama membalik GPIO dari task
// (spin 250 us per setengah periode) — WiFi mempreempt task tiap kali
// ada beacon/IRQ, jadi setengah periode sering memanjang -> bunyi
// sember/warble. PWM hardware di SDK (timer WDEV, ISR di IRAM) tetap
// presisi walau CPU sibuk WiFi.
//
// 2700 Hz = titik resonansi piezo unit ini (sweep 2026-10-11:
// 2000/2700/3500/4096, nomor 2 paling loud). Di luar resonansi SPL
// jatuh banyak walau tegangan sama.
#define PERIODE_US     370  // ~2700 Hz
#define DUTY_SETENGAH  185  // 50% -> square wave

#define DURASI_BUNYI_MS 400
#define JEDA_MS         300

static volatile bool s_bunyi;
// Period aktif, bisa diubah dari web (/on?hz=N) buat nyari frekuensi
// resonansi piezo — di resonansi, SPL naik banyak tanpa ubah tegangan.
static uint32_t s_periode_us = PERIODE_US;
TaskHandle_t s_buzzer_task = NULL;

static void task_buzzer(void *arg)
{
    (void)arg;

    for (;;) {
        if (!s_bunyi) {
            vTaskDelay(pdMS_TO_TICKS(100));  // idle, tidak membakar CPU
            continue;
        }

        // Satu burst 400 ms. Sambil berbunyi, s_bunyi dicek tiap 10 ms,
        // jadi tombol dismiss terasa cepat. Pola bunyi 400/300 dipertahankan
        // (sama seperti driver bit-bang sebelumnya).
        pwm_start();
        for (int sisa = DURASI_BUNYI_MS; sisa > 0 && s_bunyi; sisa -= 10) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        pwm_stop(0);  // 0 = semua channel output LOW = diam

        // Jeda 300 ms, dipecah supaya buzzer_mulai() di tengah jeda
        // tetap tertangkap dan bunyi lanjut tanpa jeda tambahan.
        for (int sisa = JEDA_MS; sisa > 0 && s_bunyi; sisa -= 10) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

void buzzer_init(void)
{
    // Init sekali di awal: period 500 us, duty 250 (50%), 1 channel, GPIO5.
    // pwm_init sudah meng-configure GPIO sebagai output.
    uint32_t duties = DUTY_SETENGAH;
    const uint32_t pin = BUZZER_GPIO;
    pwm_init(PERIODE_US, &duties, 1, &pin);
    pwm_stop(0);  // pastikan diam sampai diminta

    xTaskCreate(task_buzzer, "buzzer", 2048, NULL, 6, &s_buzzer_task);
}

void buzzer_set_hz(int hz)
{
    if (hz < 100 || hz > 8000) {
        return;  // di luar range piezo wajar, abaikan
    }
    s_periode_us = 1000000 / (uint32_t)hz;
    pwm_stop(0);
    pwm_set_period(s_periode_us);
    pwm_set_duty(0, s_periode_us / 2);
}

void buzzer_mulai(void)
{
    s_bunyi = true;
}

void buzzer_diam(void)
{
    s_bunyi = false;
    pwm_stop(0);
}

bool buzzer_lagi_bunyi(void)
{
    return s_bunyi;
}
