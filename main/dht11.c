#include "dht11.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "esp_timer.h"     // esp_timer_get_time (diag)
#include "rom/ets_sys.h"  // ets_delay_us
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"  // portENTER_CRITICAL / portEXIT_CRITICAL

// DIAGNOSTIK: tahap kegagalan baca terakhir — BUFFER RAM (bukan pointer literal!
// snprintf ke literal = menulis flash = LoadStoreError — root cause panic)
static char s_status[48] = "belum dicoba";

const char *dht11_status(void)
{
    return s_status;
}

#define DHT_GPIO GPIO_NUM_4  // D2

static void data_output(void)
{
    // OPEN-DRAIN (pola esp-idf-lib yang terbukti): level1 = LEPAS garis (lewat
    // pull-up), BUKAN digerak tinggi — push-pull berebutan dengan sensor saat
    // dia menarik LOW, sensor bisa nganggap bus error lalu diam.
    gpio_set_direction(DHT_GPIO, GPIO_MODE_OUTPUT_OD);
}

static void data_input(void)
{
    gpio_set_direction(DHT_GPIO, GPIO_MODE_INPUT);
}

static int data_read(void)
{
    return gpio_get_level(DHT_GPIO);
}

// Delay µs berbasis clock HW (esp_timer) — ets_delay_us di SDK ini terukur ~10x
// terlalu cepat (10ms → 992us), start-signal DHT gak pernah valid. Fix akar-cause.
static void delay_us_benar(uint32_t us)
{
    int64_t t = esp_timer_get_time();
    while (esp_timer_get_time() - t < (int64_t)us) {
        // spin
    }
}

// tunggu garis = level; timeout µs kasar (1 iterasi ≈ 1µs + overhead). false = timeout
static bool tunggu(int level, uint32_t timeout_us)
{
    while (timeout_us--) {
        if (data_read() == level) {
            return true;
        }
        delay_us_benar(1);
    }
    return false;
}

bool dht11_baca(int *suhu_x10, int *lembap_x10)
{
    uint8_t b[5] = {0};
    bool gagal = false;

    // CRITICAL SECTION — WAJIB, bukan opsional.
    // Selama belum ada WiFi, preemption nyaris tak mungkin terjadi di tengah
    // frame, jadi Kipkos lama kebetulan aman. Begitu WiFi nyala, task switch /
    // ISR bisa menyela di tengah 40 bit → checksum korup → "DHT gagal"
    // (bug yang sudah 5x di-debug). Pola sama driver esp-idf-lib yang
    // terbukti (managed_components/esp-idf-lib__dht/dht.c:90-91).
    //
    // Panjang ~25 ms. UART @74880 = 9360 byte/s → ~230 byte. Itu mendekati
    // batas FIFO, makanya TIDAK ADA printf/snprintf di dalam section ini —
    // semua penulisan status ditunda ke SETELAH exiting (lihat bawah).
    portENTER_CRITICAL();

    // start-signal: host tarik LOW >=18ms, HIGH sebentar, lalu lepas
    data_output();
    gpio_set_level(DHT_GPIO, 0);
    delay_us_benar(20000);   // TANPA printf di sini — printf74880 =3.5ms = merusak timing protokol
    gpio_set_level(DHT_GPIO, 1);
    delay_us_benar(30);
    data_input();

    // jawaban sensor: LOW ~80us + HIGH ~80us (tak ada = gagal)
    if (!tunggu(0, 120)) {
        gagal = true;
    } else if (!tunggu(1, 120)) {
        gagal = true;
    }

    // 40 bit: tiap bit = jeda LOW (~50us) + HIGH (26-28us = 0, ~70us = 1)
    // TANPA printf di dalam loop ini — printf74880 ≈3.5ms melewati puluhan bit
    for (int i = 0; i < 40 && !gagal; i++) {
        if (!tunggu(0, 80) || !tunggu(1, 100)) {
            gagal = true;
            break;
        }
        // Durasi HIGH diukur dengan jam mikrodetik asli (kebalungan overhead
        // iterasi yang bikin ambang lama salah): bit0≈28us=0, bit1≈70us=1
        int64_t t_hi = esp_timer_get_time();
        while (data_read() == 1) {
            if (esp_timer_get_time() - t_hi > 150) {
                break;  // jaring keamanan kalau garis nyangkut tinggi
            }
        }
        int dur = (int)(esp_timer_get_time() - t_hi);
        b[i / 8] = (uint8_t)((b[i / 8] << 1) | (dur > 45 ? 1 : 0));
    }

    portEXIT_CRITICAL();  // ← semua kerja lambat (snprintf) baru boleh di sini

    if (gagal) {
        snprintf(s_status, sizeof(s_status), "%s", "sensor tak jawab / timeout");
        return false;  // nilai lama dipakai pemanggil
    }
    if ((uint8_t)(b[0] + b[1] + b[2] + b[3]) != b[4]) {
        snprintf(s_status, sizeof(s_status), "%s", "checksum salah (data korup)");
        return false;
    }
    int lembap = b[0] * 10 + b[1];
    int suhu = ((b[2] & 0x7F) * 10) + b[3];
    if (b[2] & 0x80) {
        suhu = -suhu;
    }
    *suhu_x10 = suhu;
    *lembap_x10 = lembap;
    snprintf(s_status, sizeof(s_status), "%s", "OK");
    return true;
}
