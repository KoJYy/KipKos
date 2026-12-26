#include "relay.h"

#include "driver/gpio.h"

#define RELAY_KIPAS GPIO_NUM_16  // D0 = IN1. 2026-10-07 pindah dari D5/GPIO14:
                                // saat tes D5/D6/D7 ketemu "mati" dan dicurigai
                                // soket rusak. D0 yang teruji (IN di-GND = klik).
                                // JANGAN D8/GPIO15 (strapping, LOW saat boot = board gagal boot).
#define RELAY_LAMPU GPIO_NUM_14  // D5 = IN2. GPIO14 BUKAN strapping pin ESP8266
                                // (strapping cuma GPIO0/2/12/15) — jadi aman dipindah
                                // ke sini. Uji K-10 yang akan membuktikan soket D5 ini
                                // hidup; kalau tetap mati, barulah dugaan "soket
                                // rusak" itu yang benar.
#define RELAY_ON_LEVEL 0        // modul aktif-LOW (terverifikasi 2026-10-07: IN di-GND = klik)

void relay_init(void)
{
    // URUTAN WAJIB — set level DULU, baru gpio_config().
    //
    // gpio_set_level() cuma nulis ke latch output (GPIO.out_w1ts / out_w1tc).
    // Latch itu ada di register sejak reset, value reset = LOW — dan LOW
    // artinya NYALA untuk modul aktif-low.
    //
    // Sementara gpio_config() -> gpio_set_direction() -> gpio_output_enable()
    // baru menyalakan bit "pin ini sekarang jadi output" (GPIO.enable_w1ts).
    //
    // Kalau gpio_config() jalan duluan, register output masih LOW dari reset dan
    // relay baru aktif pas baris enable dieksekusi = kipas/lampu nyala sendiri
    // sebentar tiap boot. Persis yang harus ditolak uji K-11.
    //
    // Nulis level dulu menutup jendela itu: latch = HIGH (OFF) sebelum pin jadi
    // output, jadi pas enable pertama kali relay sudah dalam keadaan mati.
    gpio_set_level(RELAY_KIPAS, !RELAY_ON_LEVEL);
    gpio_set_level(RELAY_LAMPU, !RELAY_ON_LEVEL);

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << RELAY_KIPAS) | (1ULL << RELAY_LAMPU),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
}

void relay_kipas_set(bool nyala)
{
    gpio_set_level(RELAY_KIPAS, nyala ? RELAY_ON_LEVEL : !RELAY_ON_LEVEL);
}

void relay_lampu_set(bool nyala)
{
    gpio_set_level(RELAY_LAMPU, nyala ? RELAY_ON_LEVEL : !RELAY_ON_LEVEL);
}