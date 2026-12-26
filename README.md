# KipKos — Kipas Otomatis, Lampu, Alarm & Jadwal Solat (ESP8266)

Firmware ESP8266 (D1 mini) berbasis ESP8266_RTOS_SDK: membaca DHT11 tiap
1 detik, mengendalikan kipas otomatis menurut suhu, lampu via relay, buzzer
alarm, 5 slot alarm, dan 5 jadwal solat Jember. Semua setelan tersimpan di
NVS, dan ada dashboard web lokal (HTTP) dengan polling JSON 1 detik.

## Fitur

- **Kipas otomatis** — DHT11 dibaca tiap 1 detik; relay kipas ON saat
  suhu ≥ 30,0 °C dan OFF di bawahnya. Dari web bisa dikunci manual
  (`/kipas?on=0|1`) lalu dikembalikan ke auto (`/kipas?auto=1`). Mode
  manual terakhir dipulihkan setelah reboot; sensor gagal baca = nilai
  lama dipakai, kipas yang sedang jalan tidak dimatikan.
- **Lampu** — relay kedua, kontrol manual dari web (`/lampu?on=0|1`),
  status disimpan di NVS sehingga kembali seperti semula setelah mati listrik.
- **Alarm** — 5 slot (jam, menit, label, saklar on/off) di NVS. Saat
  waktunya, buzzer bunyi terus sampai dimatikan lewat tombol fisik D3,
  `/off`, atau saklar slot dimatikan.
- **Jadwal solat Jember** — tabel 1 tahun (2026-10-11 s/d 2027-10-10,
  Kemenag RI, Asr Syafi'i) di `main/jadwal_tabel.h`; toggle per waktu
  (Subuh/Zuhur/Asar/Maghrib/Isya) disimpan di NVS. Di luar rentang tabel,
  web menampilkan "perlu update" dan tidak bunyi.
- **Web lokal** — halaman dashboard + endpoint JSON; hanya melayani
  `192.168.1.100–105` dan loopback (respons lain 403).
- **Waktu** — SNTP (`id.pool.ntp.org`) dengan zona `WIB-7`.

## Wiring (D1 mini)

| Fungsi | Pin |
|---|---|
| DHT11 DATA | D2 / GPIO4 (VCC 3V3, GND) |
| Relay kipas IN1 | D0 / GPIO16 (aktif-LOW) |
| Relay lampu IN2 | D5 / GPIO14 (aktif-LOW) |
| Buzzer piezo pasif | D1 / GPIO5 |
| Tombol dismiss | D3 / GPIO0 ke GND |

D6/GPIO12 dan D8/GPIO15 jangan dipakai (strapping/MTDI). Beban kipas/lampu
di sisi relay memakai supply terpisah dari ESP.

## Struktur

```
main/
  main.c          boot, NVS, pulihkan lampu/kipas, mulai task
  task_kipas.c    baca DHT11 tiap 1 dtk + aturan suhu (aturan.c)
  task_alarm.c    jam NTP, cek 5 slot alarm + 5 jadwal solat, tombol D3
  task_buzzer.c   buzzer piezo (bisa set frekuensi)
  web.c           HTTP server: halaman, /json, endpoint kontrol
  wifi.c          koneksi WiFi (kredensial lokal), IP statis opsional, SNTP
  setelan.c/h     simpan/muat alarm, lampu, mode kipas di NVS
  jadwal.c/h      tabel & toggle jadwal solat
  relay.c dht11.c alarm.c aturan.c app_status.c
  wifi_credentials.example.h   contoh kredensial (salin ke wifi_credentials.h)
test/host_test.c   unit test logika kipas + validasi/trigger alarm (host gcc)
tools/
  lampu_hadir.py   daemon: matikan lampu saat HP keluar WiFi malam hari
  test_langkah.py  host test state machine daemon lampu
  gen_jadwal.py    regenerate jadwal_tabel.h (aladhan.com, method=20)
sdkconfig          konfigurasi build (tanpa kredensial)
```

## Build & flash

Butuh ESP8266_RTOS_SDK + toolchain xtensa-lx106-elf:

```sh
export IDF_PATH=$HOME/esp/ESP8266_RTOS_SDK
export PATH=$HOME/esp/xtensa-lx106-elf/bin:$PATH
export CMAKE_POLICY_VERSION_MINIMUM=3.5   # CMake >= 4
python3 $IDF_PATH/tools/idf.py build
python3 $IDF_PATH/tools/idf.py -p /dev/ttyUSB0 flash monitor
```

Log serial keluar di **74880 baud** (bukan 115200). Untuk keluar dari
monitor: `Ctrl+]`.

## Konfigurasi lokal (tidak di-commit)

```sh
cp main/wifi_credentials.example.h main/wifi_credentials.h
# isi WIFI_SSID dan WIFI_PASS
```

`main/wifi_credentials.h` ada di `.gitignore` — jangan pernah di-commit.

Opsional di `main/wifi.c`:

- `PAKAI_IP_STATIS 1` + `OKTET_TERAKHIR 105` → IP statis `.105` (subnet dan
  gateway ikut DHCP).
- `PAKAI_BSSID_PIN 1` + `WIFI_BSSID` → pin ke BSSID AP tertentu kalau ada
  beberapa AP dengan SSID sama. Default mati dan isinya placeholder.

## HTTP API

| Path | Fungsi |
|---|---|
| `GET /` | dashboard |
| `GET /json` | state (dipoll tiap 1 dtk oleh dashboard) |
| `GET /lampu?on=1\|0` | lampu relay on/off (disimpan NVS) |
| `GET /kipas?on=1\|0` | kipas manual on/off |
| `GET /kipas?auto=1` | kembalikan kipas ke aturan suhu |
| `GET /alarm?i=0..4&on=1\|0` | saklar slot alarm |
| `GET /alarm?i=0..4&h=HH&m=MM&n=label` | set jam + label slot (langsung aktif) |
| `GET /solat?i=0..4&on=1\|0` | toggle jadwal solat (0=Subuh … 4=Isya) |
| `GET /on?hz=2700` | bunyikan buzzer (opsional set frekuensi) |
| `GET /off` | diamkan buzzer |

Format `/json`:

```json
{"j":"HH:MM:SS","s":28.5,"ok":1,"k":0,"km":0,"l":1,"b":0,"sa":[0,0,0,0,0],"sl":[{"h":6,"m":30,"a":0,"n":""}, "..."]}
```

`ok` = bacaan DHT valid, `k` = kipas nyala, `km` = kipas manual,
`l` = lampu, `b` = buzzer sedang bunyi, `sa` = toggle solat, `sl` = 5 slot alarm.

## Daemon lampu (`tools/lampu_hadir.py`)

Memantau MAC HP lewat API ONT FiberHome (`get_lan_status`). Jika HP hilang
dari WiFi 6 poll berturut-turut pada jam 22:00–06:00 dan lampu sedang nyala,
daemon memanggil `/lampu?on=0`; saat HP kembali, lampu dinyalakan lagi.
Poll/login gagal = diam (tidak mengubah state). Flag disimpan di
`/var/lib/lampu-hadir/flag` supaya bertahan setelah reboot.

```sh
export LAMPU_MAC="AA:BB:CC:DD:EE:FF"
export LAMPU_ONT_USER="admin"
export LAMPU_ONT_PW="password-ont"
python3 tools/lampu_hadir.py
```

Opsional: `LAMPU_ONT_URL`, `LAMPU_ESP_URL`, `LAMPU_POLL` (default 15 dtk),
`LAMPU_MISSES` (default 6), `LAMPU_FORCE_WINDOW=1`. Deps: `requests`,
`cryptography`. Kriteria lampu menyala memakai field `l` dari `/json`.

## Tes host

```sh
gcc -I main test/host_test.c main/aturan.c main/alarm.c -o /tmp/kipkos_test && /tmp/kipkos_test
python3 tools/test_langkah.py   # butuh requests + cryptography terpasang
```

## Catatan keamanan

- Dashboard dan endpoint kontrol **tanpa autentikasi** dan lewat HTTP biasa.
  Akses dibatasi ACL IP sumber di `web.c` (hanya `192.168.1.100–105` +
  loopback); jangan diekspos ke internet tanpa tunnel/auth tambahan.
- Kredensial WiFi hanya di `main/wifi_credentials.h` (gitignored).
- Kredensial admin ONT dibaca dari environment variable di daemon lampu —
  jangan ditulis di source atau unit file yang di-commit.
- Jadwal solat statis berlaku sampai 2027-10-10; regenerate dengan
  `python3 tools/gen_jadwal.py` lalu flash ulang.
