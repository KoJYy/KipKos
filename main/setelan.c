#include "setelan.h"

#include <string.h>

#include "nvs.h"

slot_t s_slot[SLOT_JML];

void setelan_muat(void)
{
    // Default: semua mati jam 00:00 — tidak ada kejutan bunyi setelah
    // flash pertama; user set dari web.
    memset(s_slot, 0, sizeof(s_slot));

    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t len = sizeof(s_slot);
    // Salah ukuran (beda versi firmware) -> biarkan default.
    nvs_get_blob(h, "slot", s_slot, &len);
    if (len != sizeof(s_slot)) {
        memset(s_slot, 0, sizeof(s_slot));
    }
    nvs_close(h);

    // Pastikan label selalu NUL-terminated walau isi NVS aneh, dan
    // bersihkan karakter yang bisa nutupin tag HTML.
    for (int i = 0; i < SLOT_JML; i++) {
        s_slot[i].label[SLOT_LABEL_MAKS] = '\0';
        slot_label_bersih(s_slot[i].label);
        if (s_slot[i].jam > 23) {
            s_slot[i].jam = 0;
        }
        if (s_slot[i].menit > 59) {
            s_slot[i].menit = 0;
        }
    }
}

void setelan_simpan(void)
{
    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "slot", s_slot, sizeof(s_slot));
        nvs_commit(h);
        nvs_close(h);
    }
}

void setelan_simpan_lampu(bool nyala)
{
    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "lampu", nyala ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool setelan_lampu_terakhir(void)
{
    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    uint8_t v = 0;
    nvs_get_u8(h, "lampu", &v);   // belum pernah disimpan -> tetap 0
    nvs_close(h);
    return v == 1;
}

void setelan_simpan_kipas(bool manual, bool nyala)
{
    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "kipas_m", manual ? 1 : 0);
        nvs_set_u8(h, "kipas_n", nyala ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool setelan_kipas_terakhir(bool *manual, bool *nyala)
{
    nvs_handle_t h;
    if (nvs_open("kipkos", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    uint8_t m = 0, n = 0;
    esp_err_t ada = nvs_get_u8(h, "kipas_m", &m);
    nvs_get_u8(h, "kipas_n", &n);
    nvs_close(h);
    if (ada != ESP_OK) {
        return false;             // belum pernah user pakai /kipas
    }
    *manual = m == 1;
    *nyala = n == 1;
    return true;
}

void slot_label_bersih(char *s)
{
    for (; *s; s++) {
        // 32 = spasi, tetap boleh. Selebihnya yang berbahaya di-HTML.
        if ((unsigned char)*s < 32 || (unsigned char)*s > 126 ||
            *s == '&' || *s == '\'' || *s == '"' || *s == '<' || *s == '>') {
            *s = '_';
        }
    }
}

bool slot_perlu_bunyi(int i, int jam, int menit)
{
    if (i < 0 || i >= SLOT_JML || !s_slot[i].aktif) {
        return false;
    }
    return s_slot[i].jam == jam && s_slot[i].menit == menit;
}
