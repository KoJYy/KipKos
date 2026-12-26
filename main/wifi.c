#include "wifi.h"
#include "wifi_credentials.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include "app_status.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"
#include "lwip/apps/sntp.h"
#include "tcpip_adapter.h"

static const char *TAG = "wifi";

static void task_sntp(void *arg);

// Kredensial WiFi ada di wifi_credentials.h (gitignored). Web dashboard
// berjalan tanpa login dan hanya dibatasi ACL IP — jangan diekspos ke
// internet tanpa tunnel/auth tambahan. Lihat catatan keamanan di README.
#define ZONA_WAKTU  "WIB-7"
#define SERVER_NTP  "id.pool.ntp.org"

// Pin BSSID opsional: kalau jaringan punya beberapa AP dengan SSID sama
// (2.4G + repeater), pin ke BSSID terkuat. Isi 6 byte MAC AP-mu lalu ubah
// PAKAI_BSSID_PIN ke 1. Nilai di bawah cuma placeholder (locally administered).
#define PAKAI_BSSID_PIN 0
#define WIFI_BSSID      {0x02, 0x00, 0x00, 0x00, 0x00, 0x01}

// IP statis .105 supaya alamat web tidak berubah tiap DHCP lease.
#define PAKAI_IP_STATIS 1
#define OKTET_TERAKHIR   105

static EventGroupHandle_t s_wifi_event;
static char s_ip_teks[20] = "0.0.0.0";

static ip4_addr_t s_ip_statis;
static ip4_addr_t s_netmask;
static ip4_addr_t s_gw;
static bool s_pakai_statis = false;
static bool s_sntp_aktif = false;

static void terapkan_ip_statis(void)
{
    if (!netif_default) {
        return;
    }
    LOCK_TCPIP_CORE();
    netif_set_addr(netif_default, &s_ip_statis, &s_netmask, &s_gw);
    netif_set_up(netif_default);
    UNLOCK_TCPIP_CORE();

    snprintf(s_ip_teks, sizeof(s_ip_teks), "%.19s", ip4addr_ntoa(&s_ip_statis));
}

static void pasang_ip_statis(void)
{
    tcpip_adapter_ip_info_t info;

    if (tcpip_adapter_get_ip_info(TCPIP_ADAPTER_IF_STA, &info) != ESP_OK ||
        info.ip.addr == 0) {
        return;
    }

    // Ganti oktak terakhir dengan 105, subnet & gateway ikut DHCP.
    uint32_t v = ntohl(ip4_addr_get_u32(&info.ip));
    v = (v & 0xFFFFFF00u) | OKTET_TERAKHIR;
    ip4_addr_set_u32(&s_ip_statis, htonl(v));
    s_netmask = info.netmask;
    s_gw = info.gw;
    s_pakai_statis = true;

    // DHCP dimatikan supaya IP statis tidak ditimpa.
    tcpip_adapter_dhcpc_stop(TCPIP_ADAPTER_IF_STA);

    terapkan_ip_statis();
    ESP_LOGI(TAG, "IP statis: %s (gw %s)", s_ip_teks, ip4addr_ntoa(&s_gw));
}

// Kalau IP berubah (misal habis reconnect), balikin ke IP statis.
// Dipanggil dari loop task_alarm — DHCP sudah dimatikan, jadi tanpa ini
// IP bisa hilang diam-diam dan bookmark ke .105 jadi tidak nyambung.
void wifi_jaga_ip(void)
{
    if (!s_pakai_statis || !netif_default) {
        return;
    }
    if (!ip4_addr_cmp(&netif_default->ip_addr, &s_ip_statis)) {
        terapkan_ip_statis();
        ESP_LOGI(TAG, "IP dikembalikan ke %s", s_ip_teks);
    }
}

static void event_handler(void *arg, esp_event_base_t event_base,
                          int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT &&
               event_id == WIFI_EVENT_STA_CONNECTED) {
        // DHCP sudah dimatikan, jadi tidak akan ada event GOT_IP lagi —
        // "nyala" begitu asosiasi ke AP berhasil.
        if (s_pakai_statis) {
            terapkan_ip_statis();
            app_wifi_nyala = true;
            xEventGroupSetBits(s_wifi_event, BIT0);
            ESP_LOGI(TAG, "WiFi nyala lagi, IP %s", s_ip_teks);
        }
    } else if (event_base == WIFI_EVENT &&
               event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (app_wifi_nyala) {
            ESP_LOGW(TAG, "WiFi putus, connect ulang");
        }
        app_wifi_nyala = false;
        xEventGroupClearBits(s_wifi_event, BIT0);
        // Retry langsung. Tanpa ini board tidak pernah konek lagi —
        // state 3 -> 0 sekali saja sudah cukup untuk menggantungkan
        // NTP dan web selamanya.
        esp_wifi_connect();
    } else if (event_base == IP_EVENT &&
               event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "WiFi OK, IP dari DHCP: %s",
                 ip4addr_ntoa(&event->ip_info.ip));
        pasang_ip_statis();
        app_wifi_nyala = true;
        xEventGroupSetBits(s_wifi_event, BIT0);
    }
}

void wifi_dan_ntp_mulai(void)
{
    // Zona waktu newlib default = UTC. NTP sudah benar (epoch), tapi
    // localtime_r tanpa TZ ini = jam dunia, bukan WIB.
    //
    // JANGAN pakai "<+7>-7": newlib toolchain ESP8266 (esp-2020r3) salah
    // tafsir nama berkurung siku -> offset "+7" dibaca mentah, hasilnya
    // UTC-7 (terbukti live 24 Nov 2026: ESP 04:38 saat UTC 11:38).
    // Format yang didukung = nama 3 huruf + offset POSIX, seperti contoh
    // resmi SDK: "CST-8" untuk UTC+8. "WIB-7" = UTC+7, tanpa DST.
    setenv("TZ", "WIB-7", 1);
    tzset();

    s_wifi_event = xEventGroupCreate();

    tcpip_adapter_init();
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               &event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,
                                               IP_EVENT_STA_GOT_IP,
                                               &event_handler, NULL));

    wifi_config_t wc = { 0 };
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    strncpy((char *)wc.sta.ssid, WIFI_SSID, sizeof(wc.sta.ssid) - 1);
    strncpy((char *)wc.sta.password, WIFI_PASS, sizeof(wc.sta.password) - 1);
    if (strlen(WIFI_PASS)) {
        wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    }
#if PAKAI_BSSID_PIN
    {
        uint8_t bssid[] = WIFI_BSSID;
        memcpy(wc.sta.bssid, bssid, sizeof(bssid));
    }
#endif

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(ESP_IF_WIFI_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());

    // Settingan buat koneksi lebih stabil.
    esp_wifi_set_ps(WIFI_PS_NONE);            // jangan power save
    esp_wifi_set_storage(WIFI_STORAGE_RAM);  // config di RAM, hemat flash
    esp_wifi_set_max_tx_power(127);          // tx maksimal (skala 0-127)
    ESP_LOGI(TAG, "Mencoba konek ke SSID: %s", WIFI_SSID);

    // sntp_init() dipanggil SETELAH WiFi konek, bukan di sini. Dipanggil
    // sebelum ada koneksi = request pertama gagal dan tidak ada yang
    // memicu percobaan lagi; jam tidak akan pernah sync. Itu sebabnya
    // alarm_kamar memanggil sntp_restart() dari loop.
    xTaskCreate(task_sntp, "sntp", 3072, NULL, 3, NULL);
}

// Berjalan sendiri: tunggu WiFi konek, baru sntp_init(). Kalau NTP belum
// berhasil dalam 30 detik, ulangi dengan sntp_restart() — router kadang
// butuh waktu lebih lama mengizinkan trafik UDP keluar.
static void task_sntp(void *arg)
{
    (void)arg;

    for (;;) {
        if (!app_wifi_nyala) {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        if (s_sntp_aktif) {
            sntp_restart();
            ESP_LOGW(TAG, "Belum dapat jam, ulang sinkron NTP");
        } else {
            sntp_setoperatingmode(SNTP_OPMODE_POLL);
            sntp_setservername(0, SERVER_NTP);
            sntp_init();
            ESP_LOGI(TAG, "Sinkron jam dengan %s (%s)", SERVER_NTP, ZONA_WAKTU);
            s_sntp_aktif = true;
        }

        if (tunggu_jam_valid(30)) {
            ESP_LOGI(TAG, "Jam siap setelah sinkron NTP");
            // Task FreeRTOS TIDAK BOLEH return — return dari body task =
            // lompat ke return address semu → crash PC=0x0 (InstrFetch-
            // Prohibited). Akar crash 2026-10-11. Hapus task sendiri.
            vTaskDelete(NULL);
        }
    }
}

bool wifi_nyala(void)
{
    return app_wifi_nyala;
}

const char *wifi_ip_teks(void)
{
    return s_ip_teks;
}

bool tunggu_jam_valid(uint32_t maks_detik)
{
    for (uint32_t d = 0; d < maks_detik; d++) {
        int j, m, dd;
        if (info_jam(&j, &m, &dd)) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    return false;
}

bool info_jam(int *jam, int *menit, int *detik)
{
    time_t now = time(NULL);
    struct tm wkt;
    localtime_r(&now, &wkt);
    if (wkt.tm_year <= (2020 - 1900)) {
        return false;  // belum sync NTP
    }
    *jam = wkt.tm_hour;
    *menit = wkt.tm_min;
    *detik = wkt.tm_sec;
    return true;
}

bool info_tanggal(int *tahun, int *bulan, int *tgl)
{
    time_t now = time(NULL);
    struct tm wkt;
    localtime_r(&now, &wkt);
    if (wkt.tm_year <= (2020 - 1900)) {
        return false;  // belum sync NTP
    }
    *tahun = wkt.tm_year + 1900;
    *bulan = wkt.tm_mon + 1;   // tm_mon 0-11
    *tgl = wkt.tm_mday;
    return true;
}