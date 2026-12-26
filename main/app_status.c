#include "app_status.h"

// Definisi global. Semua mulai dari keadaan aman: kipas & lampu mati,
// sensor belum pernah dibaca.
volatile int   app_suhu_x10 = 0;
volatile int   app_lembap_x10 = 0;
volatile bool  app_kipas_nyala = false;
volatile bool  app_kipas_manual = false;
volatile bool  app_lampu_nyala = false;
volatile bool  app_dht_valid = false;
volatile bool  app_wifi_nyala = false;