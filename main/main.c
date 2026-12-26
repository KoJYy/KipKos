#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_system.h"
#include "nvs_flash.h"

#include "app_status.h"
#include "jadwal.h"
#include "relay.h"
#include "setelan.h"
#include "task_alarm.h"
#include "task_buzzer.h"
#include "task_kipas.h"
#include "web.h"
#include "wifi.h"

/* ============================================================
 * KipKos — kipas + lampu + alarm, satu board.
 *
 * Wiring (D1 mini):
 *   D2 / GPIO4  DHT11 DATA      (VCC 3V3, GND)
 *   D0 / GPIO16 relay IN1 kipas (aktif-LOW)
 *   D5 / GPIO14 relay IN2 lampu (aktif-LOW)
 *   D1 / GPIO5  buzzer piezo pasif 2 kaki (kaki panjang -> D1)
 *   D3 / GPIO0  tombol dismiss  (kaki 1 -> D3, kaki 2 -> GND)
 *
 * D6/GPIO12 dan D8/GPIO15 dilarang dipakai (MTDI + strapping).
 * ============================================================ */

void app_main(void)
{
    printf("=== KipKos mulai ===\n");
    printf("DHT=D2, kipas=D0 >=30.0C, lampu=D5 manual, buzzer=D1, tombol=D3\n");

    // NVS dipakai stack WiFi untuk menyimpan kalibrasi & PHY. Kalau belum
    // di-init, esp_wifi_init() bisa gagal — harus sebelum WiFi start.
    ESP_ERROR_CHECK(nvs_flash_init());

    // Setelan user (5 slot alarm multi + toggle solat) dari flash —
    // harus sebelum task_alarm & web mulai membaca.
    setelan_muat();
    solat_muat();

    // Hardware dulu: relay & buzzer harus diam sebelum WiFi menyala,
    // supaya tidak ada kedipan sia-sia sebelum rule jalan.
    relay_init();      // IN1 kipas + IN2 lampu, keduanya mati (boot-safe)
    buzzer_init();

    // Pulihkan lampu dari NVS SEBELUM WiFi: mati listrik lalu nyala lagi
    // -> lampu balik seperti semula dalam ~2 dtk, tanpa nunggu ONT/STB/
    // HP booting. Kipas sengaja tidak — aturan suhu jalan sendiri.
    if (setelan_lampu_terakhir()) {
        relay_lampu_set(true);
        app_lampu_nyala = true;
        printf("Lampu dipulihkan dari NVS: NYALA\n");
    }

    // Mode manual kipas juga: kalau sebelum mati listrik user lagi
    // kunci manual, jangan diam-diam balik ke auto. Mode auto TIDAK
    // dipersist — aturan suhu self-healing tiap boot (task jalan
    // beberapa dtk setelah ini).
    bool kp_manual = false, kp_nyala = false;
    if (setelan_kipas_terakhir(&kp_manual, &kp_nyala) && kp_manual) {
        app_kipas_manual = true;
        relay_kipas_set(kp_nyala);
        app_kipas_nyala = kp_nyala;
        printf("Kipas MANUAL dipulihkan dari NVS: %s\n",
               kp_nyala ? "NYALA" : "mati");
    }

    task_kipas_mulai();
    task_alarm_mulai();

    wifi_dan_ntp_mulai();
    web_mulai();

    // app_main selesai di sini; semua kerja jalan di task terpisah.
    vTaskDelete(NULL);
}