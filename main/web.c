#include "web.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/time.h>

#include "app_status.h"
#include "alarm.h"
#include "jadwal.h"
#include "relay.h"
#include "setelan.h"
#include "task_buzzer.h"
#include "wifi.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "web";

TaskHandle_t s_web_task = NULL;

#define PORT_WEB 80

/* ================= helper HTTP ================= */

// BUFFER di BSS, bukan pointer ke string literal. snprintf ke literal =
// menulis ke flash = panic LoadStoreError. Sudah terbukti di alarm_kamar.
// (Header+body digabung di sini dulu, tapi body multi-alarm ~4.5KB
// lebih besar dari buffer — sekarang header & body dikirim terpisah,
// tidak butuh buffer gabungan sama sekali.)

static void kirim(int fd, const char *header, const char *isi)
{
    char hdr[192];
    int n = snprintf(hdr, sizeof(hdr),
                     "%sContent-Length: %d\r\nConnection: close\r\n\r\n",
                     header, (int)strlen(isi));
    if (n < 0) {
        return;
    }
    if (n > (int)sizeof(hdr)) {
        n = sizeof(hdr);  // mustahil terjadi — header selalu pendek
    }
    send(fd, hdr, n, 0);
    // Body terpisah: TCP menumpuk send() apa adanya, browser rangkai
    // jadi satu response. Tidak perlu buffer 8KB di BSS.
    send(fd, isi, strlen(isi), 0);
}

static void redirect(int fd)
{
    static const char hdr[] =
        "HTTP/1.1 302 Found\r\nLocation: /\r\nContent-Length: 0\r\n"
        "Connection: close\r\n\r\n";
    send(fd, hdr, sizeof(hdr) - 1, 0);
}

static void balas_kode(int fd, const char *kode)
{
    static char body[512];
    static char hdr[128];
    int n = snprintf(body, sizeof(body),
                     "<!DOCTYPE html><meta charset=utf-8><title>%s</title>"
                     "<body style='font-family:sans-serif;max-width:420px;"
                     "margin:18px auto;padding:0 12px'><b>%s</b>"
                     "<p><a href='/'>back</a>", kode, kode);
    if (n < 0 || n >= (int)sizeof(body)) {
        return;
    }
    n = snprintf(hdr, sizeof(hdr),
                 "HTTP/1.1 400 Bad Request\r\nContent-Type: text/html; "
                 "charset=utf-8\r\n");
    if (n < 0 || n >= (int)sizeof(hdr)) {
        return;
    }
    kirim(fd, hdr, body);
}

/* Cari nilai parameter sederhana: ?h=6&m=30 */
static bool ambil_param(const char *path, const char *kunci, int *nilai)
{
    char pola[8];
    snprintf(pola, sizeof(pola), "%s=", kunci);
    const char *p = strstr(path, pola);
    if (!p) {
        return false;
    }
    *nilai = atoi(p + strlen(pola));
    return true;
}

static int heksa(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

/* Nilai parameter teks: ?n=DAH+SUBBUH atau n=DAH%20SUBBUH — browser
 * bergantian pakai dua encoding. Berhenti di '&' atau akhir path. */
static bool ambil_teks(const char *path, const char *kunci,
                       char *keluar, size_t maks)
{
    char pola[8];
    snprintf(pola, sizeof(pola), "%s=", kunci);
    const char *p = strstr(path, pola);
    if (!p) {
        return false;
    }
    p += strlen(pola);
    size_t n = 0;
    while (*p && *p != '&' && n + 1 < maks) {
        char c = *p++;
        if (c == '+') {
            c = ' ';
        } else if (c == '%' && p[0] && p[1]) {
            c = (char)((heksa(p[0]) << 4) | heksa(p[1]));
            p += 2;
        }
        keluar[n++] = c;
    }
    keluar[n] = '\0';
    return true;
}

static void format_jam(char *buf, size_t len)
{
    int jam, menit, detik;
    if (info_jam(&jam, &menit, &detik)) {
        snprintf(buf, len, "%02d:%02d:%02d", jam, menit, detik);
    } else {
        snprintf(buf, len, "no NTP yet");
    }
}

// Nama solat buat UI web (English). Log serial tetap pakai solat_nama().
static const char *solat_en(int i)
{
    static const char *nama[] = { "Fajr", "Dhuhr", "Asr", "Maghrib", "Isha" };
    return (i >= 0 && i < SOLAT_JML) ? nama[i] : "?";
}

static void halaman_utama(int fd)
{
    char jam_teks[24];
    format_jam(jam_teks, sizeof(jam_teks));

    // Buffer besar di BSS (bukan stack) — halaman penuh ~5.3KB karena
    // 5 baris alarm + 5 baris solat (versi "jadwal perlu update" lebih
    // pendek ~400B dan muat di 5120 — versi times yang bikin overflow,
    // terbukti live 2026-10-11). TAMBAH() append dengan cek bound;
    // kalau muat, user lihat pesan error, bukan potongan HTML korup.
    // 7168 → 9216 (2026-10-11): tambah spinner CSS+JS bikin overflow).
    // 9216 → 12288 (2026-10-25): tombol +/× + flag janji/kotor + sync
    // visibilitas nambah ~2.1KB — KEBUKTI LIVE pas verifikasi Task 4
    // (GET / dibalas "Page too large"). Worst-case dihitung 11297 →
    // 12288 muat sisa ≥991B; ukuran asli tiap render dicatat di log
    // "halaman utama" biar kenaikan berikutnya gak nebak.
    static char s_body[12288];
    int n = 0;
#define TAMBAH(...) do { \
    int k = snprintf(s_body + n, sizeof(s_body) - (size_t)n, __VA_ARGS__); \
    if (k < 0 || (size_t)(n + k) >= sizeof(s_body)) { \
        ESP_LOGE(TAG, "halaman kelebihan: butuh %d, buffer %d", \
                 n + k, (int)sizeof(s_body)); \
        balas_kode(fd, "Page too large"); \
        return; \
    } \
    n += k; \
} while (0)

    // Layout ala Clock app Android (Material You dark): jam besar di
    // atas, section label kecil, baris kartu dengan toggle switch di
    // kanan. Satu layout sama untuk HP & laptop (max-width 420px).
    TAMBAH(
        "<!DOCTYPE html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>KipKos</title><style>"
        "body{font-family:system-ui,sans-serif;max-width:420px;margin:0 auto;"
        "padding:16px;background:#000;color:#e8eaed}"
        ".big{font-size:56px;font-weight:300;letter-spacing:-1px;"
        "font-variant-numeric:tabular-nums;margin:4px 0}"
        ".sub{color:#9aa0a6;font-size:14px}"
        ".sec{color:#9aa0a6;font-size:13px;font-weight:500;margin:24px 0 8px}"
        ".card{background:#1e1f22;border-radius:16px;padding:14px 16px;"
        "margin-bottom:8px}"
        ".row{display:flex;align-items:center;gap:12px}"
        ".row .txt{flex:1;min-width:0}"
        ".row .t2{color:#9aa0a6;font-size:13px;margin-top:2px}"
        ".row+.row{margin-top:14px;padding-top:14px;"
        "border-top:1px solid #2d2f33}"
        // Toggle switch ala Material: track + thumb, bukan tombol teks.
        // <a> pembungkus = no-JS tetap jalan (navigate biasa);
        // <button> di dalamnya yang diklik JS (fetch) + spinner.
        ".sw{width:52px;height:32px;border-radius:16px;border:0;flex:none;"
        "padding:0;position:relative;background:#3c4043;cursor:pointer}"
        ".sw::before{content:'';position:absolute;left:4px;top:4px;"
        "width:24px;height:24px;border-radius:50%%;background:#9aa0a6;"
        "transition:left .18s,background .18s}"
        ".sw.on{background:#a8c7fa}"
        ".sw.on::before{left:24px;background:#0b57d0}"
        "button.sw.spin::before{opacity:0}"
        "button.sw.spin::after{border-color:#0b57d0;"
        "border-top-color:transparent}"
        "button.spin{color:transparent}"
        "button.spin::after{content:'';position:absolute;left:50%%;top:50%%;"
        "width:14px;height:14px;margin:-7px 0 0 -7px;border:2px solid #fff;"
        "border-top-color:transparent;border-radius:50%%;"
        "animation:sp .7s linear infinite}"
        "@keyframes sp{to{transform:rotate(360deg)}}"
        "@media(prefers-reduced-motion:reduce){"
        "button.spin::after{animation:none;background:#fff;opacity:.75}"
        ".sw::before{transition:none}}"
        ".act{width:100%%;padding:12px;border-radius:12px;border:0;"
        "font-size:15px;margin:6px 0 0;position:relative;cursor:pointer}"
        ".act.w{background:#2b2d31;color:#e8eaed}"
        ".act.danger{background:#f28b82;color:#3b1d1a}"
        "input{font-size:15px;width:58px;text-align:center;padding:8px;"
        "background:#2d2f33;color:#e8eaed;border:0;border-radius:8px}"
        "input.teks{flex:1;min-width:0;width:auto;text-align:left}"
        "form.baris{display:flex;gap:6px;align-items:center;margin-top:8px}"
        "form.baris button{background:#a8c7fa;color:#0b57d0;border:0;"
        "border-radius:8px;padding:8px 14px;font-size:14px;position:relative}"
        // .baris .del (bukan .del polos) — harus ngalahin spesifitas
        // form.baris button (0,2,0 > 0,1,2), kalau nggak tombol × ikut biru.
        ".baris .del{background:#f28b82;color:#3b1d1a;border:0;"
        "border-radius:8px;padding:8px 12px;font-size:14px;position:relative}"
        "</style></head><body>"
        "<div class=big id=j>%s</div>"
        "<div class=sub>%.19s &middot; <span id=s>%d.%d&deg;C</span> "
        "(<span id=ok>%s</span>)</div>"
        // Kipas & lampu: baris kartu + switch (bukan tombol teks penuh).
        "<div class=sec>Devices</div>"
        "<div class=card>"
        "<div class=row><div class=txt>Fan"
        "<div class=t2 id=km>%s</div></div>"
        "<a id='kbtn' href='/kipas?on=%d'>"
        "<button class='sw %s' aria-label=Fan></button></a></div>"
        "<div class=row><div class=txt>Lamp"
        "<div class=t2 id=l>%s</div></div>"
        "<a id='lbtn' href='/lampu?on=%d'>"
        "<button class='sw %s' aria-label=Lamp></button></a></div>"
        "</div>"
        // Kipas ikuti suhu: cuma muncul saat mode manual (JS toggle).
        "<a id='kauto' href='/kipas?auto=1' style='display:%s'>"
        "<button class='act w'>Follow temperature</button></a>"
        "<a href='/off'><button class='act danger'>Silence alarm</button></a>",
        jam_teks,
        wifi_ip_teks(),
        app_suhu_x10 / 10, (app_suhu_x10 < 0 ? -app_suhu_x10 : app_suhu_x10) % 10,
        app_dht_valid ? "OK" : "FAIL",
        app_kipas_manual ? "Manual" : "Auto",
        app_kipas_nyala ? 0 : 1,
        app_kipas_nyala ? "on" : "",
        app_lampu_nyala ? "On" : "Off",
        app_lampu_nyala ? 0 : 1,
        app_lampu_nyala ? "on" : "",
        app_kipas_manual ? "" : "none");

    // Jadwal solat — baris switch ala Clock app.
    const char *masalah = solat_masalah();
    if (masalah) {
        TAMBAH("<div class=sec>Prayer times</div><div class=card>"
               "<b>%s</b><div class=sub>regenerate tools/gen_jadwal.py "
               "+ reflash after table expires</div></div>",
               masalah);
    } else {
        TAMBAH("<div class=sec>Prayer times &middot; Jember</div>"
               "<div class=card>");
        for (int i = 0; i < SOLAT_JML; i++) {
            int sj = 0, sm = 0;
            solat_waktu(i, &sj, &sm);  // pasti OK — masalah sudah NULL
            bool on = solat_aktif(i);
            TAMBAH("<div class=row><div class=txt>%s</div>"
                   "<div class=sub>%02d:%02d</div>"
                   "<a id='sa%d' href='/solat?i=%d&on=%d'>"
                   "<button class='sw %s' aria-label='%s'></button></a></div>",
                   solat_en(i), sj, sm, i,
                   i, on ? 0 : 1, on ? "on" : "", solat_en(i));
        }
        TAMBAH("</div>");
    }

    // Alarm multi — 5 slot NVS. Baris: label + waktu (toggle switch) +
    // form edit inline (expand via <details>? tetap form biasa ringkas).
    TAMBAH("<div class=sec>Alarms</div><div class=card>");
    for (int i = 0; i < SLOT_JML; i++) {
        slot_t *s = &s_slot[i];
        slot_label_bersih(s->label);  // judes lama dari NVS aman dirender
        // Slot berisi (aktif / ada label / jam bukan 00:00) = tampil;
        // kosong disembunyiin, tombol + di bawah kartu yang nampilin
        // lagi (spec 2026-10-25-alarm-tombol-plus §5.1-5.3).
        bool berisi = s->aktif || s->label[0] || s->jam || s->menit;
        TAMBAH("<div class=slot id='sl%d'%s>", i,
               berisi ? "" : " style=display:none");
        TAMBAH("<div class=row><div class=txt>%s"
               "<div class=t2>%02d:%02d</div></div>"
               "<a id='st%d' href='/alarm?i=%d&on=%d'>"
               "<button class='sw %s' aria-label=Alarm></button></a></div>"
               "<form action=/alarm method=GET class=baris>"
               "<input type=hidden name=i value=%d>"
               "<input type=text class=teks id='n%d' name=n maxlength=%d "
               "value='%s' placeholder=Label>"
               "<input type=number id='h%d' name=h min=0 max=23 value=%d>"
               ":<input type=number id='m%d' name=m min=0 max=59 value=%d>"
               "<button type=submit>Save</button>"
               // × = hapus (JS Task 2: confirm + rantai reset). SESUDAH
               // Save biar f.querySelector('button') lama tetap nunjuk Save.
               "<button type=button id='x%d' class=del>&times;</button>"
               "</form></div>",
               s->label[0] ? s->label : "&mdash;",
               s->jam, s->menit,
               i, i, s->aktif ? 0 : 1, s->aktif ? "on" : "",
               i, i, SLOT_LABEL_MAKS, s->label,
               i, s->jam, i, s->menit, i);
    }
    // + = buka slot kosong berikutnya — server selalu render tersembunyi,
    // JS yang nampilin (tanpa JS: gak ada tombol mati yang kelihatan).
    TAMBAH("<button id=plus class='act w' style=display:none>"
           "+ Add alarm</button></div>");

    // Poll /json tiap 1 dtk — update teks + state switch via DOM,
    // TANPA reload (reload = scroll reset ke atas, form ketikan
    // user hilang). Aksi klik/form dikirim via fetch background;
    // sinkron state datang dari poll berikutnya (maks +1 dtk).
    // Tanpa JS pun tetap jalan — link/form biasa + redirect 302.
    TAMBAH(
        "<script>"
        // janji{} = slot yang dibuka tombol + tapi masih kosong di device
        // — poll jangan sembunyiin lagi sebelum user save (spec §5.3).
        "var janji={};"
        "function u(){fetch('/json').then(r=>r.json()).then(d=>{"
        "j.textContent=d.j;s.textContent=d.s+'\\u00b0C';"
        "ok.textContent=d.ok?'OK':'FAIL';"
        "km.textContent=d.km?'Manual':'Auto';"
        "l.textContent=d.l?'On':'Off';"
        // cls(): ganti class switch tanpa ngehapis class spin — poll 1 dtk
        // jangan matiin spinner yang masih muter (aksi belum selesai).
        "function cls(b,c){b.className=(b.className.indexOf('spin')<0?'':'spin ')+c;}"
        "function sw(id,href,on){var e=document.getElementById(id);"
        "e.href=href;cls(e.querySelector('button'),on?'sw on':'sw');}"
        "sw('lbtn','/lampu?on='+(d.l?0:1),d.l);"
        "sw('kbtn','/kipas?on='+(d.k?0:1),d.k);"
        "document.getElementById('kauto').style.display=d.km?'':'none';"
        "d.sa.forEach(function(v,i){"
        "sw('sa'+i,'/solat?i='+i+'&on='+(v?0:1),v);});"
        "d.sl.forEach(function(x,i){"
        // baris tampil kalo berisi (aktif/label/jam) atau lagi dibuka via
        // + (janji) — sisanya disembunyiin (spec §5.1/§5.3).
        "var r=document.getElementById('sl'+i);"
        "r.style.display=(x.a||x.n||x.h||x.m||janji[i])?'':'none';"
        "var e=document.getElementById('h'+i);"
        // !kotor = fix race poll (audit 2026-10-25: save kekirim 07:32
        // gara-gara poll nimpa jam lama pas user pindah ke kolom menit).
        "if(document.activeElement!==e&&!e.dataset.kotor)e.value=x.h;"
        "e=document.getElementById('m'+i);"
        "if(document.activeElement!==e&&!e.dataset.kotor)e.value=x.m;"
        "e=document.getElementById('n'+i);"
        "if(document.activeElement!==e&&!e.dataset.kotor)e.value=x.n;"
        "sw('st'+i,'/alarm?i='+i+'&on='+(x.a?0:1),x.a);"
        // + cuma tampil kalo masih ada slot kosong yang belum dibuka.
        "var ada=0;for(var q=0;q<d.sl.length;q++){"
        "if(document.getElementById('sl'+q).style.display==='none')ada=1;}"
        "document.getElementById('plus').style.display=ada?'':'none';"
        "});}).catch(()=>{})}"
        // krm(u,b,cb): spinner di tombol → fetch (u bisa array URL,
        // dijalankan BERANTAI via .then) → lepas spinner (min 400ms lewat,
        // ESP respon ~20ms tanpa minimum spinner kedip kecepetan) → cb().
        // Panggilan lama 2 argumen tetap perilaku sama; catch di akhir
        // biar kegagalan jaringan gak ninggalin spinner nyangkut.
        "function krm(u,b,cb){if(b)b.classList.add('spin');var t=Date.now();"
        "var p=Promise.resolve();"
        "(Array.isArray(u)?u:[u]).forEach(function(x){"
        "p=p.then(function(){return fetch(x).catch(function(){});});});"
        "p.then(function(){"
        "setTimeout(function(){if(b)b.classList.remove('spin')},"
        "Math.max(0,400-(Date.now()-t)));if(cb)cb();});}"
        // × = hapus: confirm dulu (ketukan tak sengaja di HP kebukti nyata
        // — audit 2026-10-25), lalu rantai save 00:00 → on=0 ke endpoint
        // lama. BERANTAI bukan paralel: save nyetel aktif=1 (web.c:477),
        // jadi on=0 harus menyusul dan gak boleh keburu ke-poll (§5.4).
        "for(var i=0;i<5;i++){(function(i){"
        "var xb=document.getElementById('x'+i);"
        "if(xb)xb.addEventListener('click',function(){"
        "if(!confirm('Hapus alarm ini?'))return;"
        "krm(['/alarm?i='+i+'&h=0&m=0&n=','/alarm?i='+i+'&on=0'],xb,"
        "function(){delete janji[i];"
        // kotor ikut dibersihin — kalau nggak, buka ulang slot via +
        // nunjukin ketikan lama user yang udah gak ada di device.
        "['n','h','m'].forEach(function(p){"
        "delete document.getElementById(p+i).dataset.kotor;});"
        "document.getElementById('sl'+i).style.display='none';});});})(i);}"
        // + = buka slot kosong pertama urut index (spec §5.6), fokus label.
        "document.getElementById('plus').addEventListener('click',function(){"
        "for(var i=0;i<5;i++){var r=document.getElementById('sl'+i);"
        "if(r.style.display==='none'){janji[i]=1;r.style.display='';"
        "document.getElementById('n'+i).focus();return;}}});"
        "document.addEventListener('click',function(e){"
        "var a=e.target.closest('a[href^=\"/\"]');"
        "if(a){e.preventDefault();"
        "krm(a.getAttribute('href'),a.querySelector('button'));}});"
        "document.querySelectorAll('form.baris').forEach(function(f){"
        "f.addEventListener('submit',function(e){e.preventDefault();"
        "var si=f.querySelector('input[name=i]').value;"
        "krm(f.action+'?'+new URLSearchParams(new FormData(f)),"
        "f.querySelector('button'),function(){delete janji[si];"
        "['n','h','m'].forEach(function(p){"
        "delete document.getElementById(p+si).dataset.kotor;});});});});"
        // kotor: tandai kolom yang PERNAH diketik user (event input cuma
        // fire kalau user ngetik — poll nulis .value diam2, jadi pemisah
        // akurat). Dihapus lagi pas save sukses / slot dihapus (lihat cb
        // di atas); selama kotor, poll gak boleh nimpa kolom itu.
        "['n','h','m'].forEach(function(p){for(var i=0;i<5;i++){"
        "document.getElementById(p+i).addEventListener('input',function(){"
        "this.dataset.kotor='1';});}});"
        "setInterval(u,1000);u()"
        "</script>"
        "</body></html>");

#undef TAMBAH

    ESP_LOGI(TAG, "halaman utama %d/%d byte", n, (int)sizeof(s_body));
    kirim(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n",
          s_body);
}

// JSON buat poll JS. Selain jam/suhu/status, berisi toggle solat (sa)
// dan isi 5 slot alarm (sl) — supaya halaman bisa sinkron state TANPA
// reload (reload = scroll reset ke atas, keluhan user 2026-10-11).
static bool json_tambah(char *buf, size_t maks, int *n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(buf + *n, maks - (size_t)*n, fmt, ap);
    va_end(ap);
    if (k < 0 || (size_t)(*n + k) >= maks) {
        return false;
    }
    *n += k;
    return true;
}

static void api_json(int fd)
{
    static char json[640];
    char jam_teks[24];
    format_jam(jam_teks, sizeof(jam_teks));

    int suhu_x10 = app_suhu_x10;
    int suhu_int = suhu_x10 / 10;
    int suhu_dec = (suhu_x10 < 0 ? -suhu_x10 : suhu_x10) % 10;

    int n = 0;
    bool ok = json_tambah(json, sizeof(json), &n,
        "{\"j\":\"%s\",\"s\":%d.%d,\"ok\":%d,\"k\":%d,\"km\":%d,\"l\":%d,\"b\":%d,"
        "\"sa\":[",
        jam_teks, suhu_int, suhu_dec, app_dht_valid ? 1 : 0,
        app_kipas_nyala ? 1 : 0, app_kipas_manual ? 1 : 0,
        app_lampu_nyala ? 1 : 0,
        // status bunyi buzzer (2026-10-31): biar bisa dicek dari HP
        // tanpa buka port serial (buka serial = reset — gotcha esptool)
        buzzer_lagi_bunyi() ? 1 : 0);
    for (int i = 0; ok && i < SOLAT_JML; i++) {
        ok = json_tambah(json, sizeof(json), &n, "%s%d",
                         i ? "," : "", solat_aktif(i) ? 1 : 0);
    }
    ok = ok && json_tambah(json, sizeof(json), &n, "],\"sl\":[");
    for (int i = 0; ok && i < SLOT_JML; i++) {
        // Label sudah disanitasi (tanpa kutip) waktu disimpan/dimuat.
        ok = json_tambah(json, sizeof(json), &n,
            "%s{\"h\":%d,\"m\":%d,\"a\":%d,\"n\":\"%s\"}",
            i ? "," : "", s_slot[i].jam, s_slot[i].menit,
            s_slot[i].aktif ? 1 : 0, s_slot[i].label);
    }
    ok = ok && json_tambah(json, sizeof(json), &n, "]}");

    if (!ok) {
        balas_kode(fd, "JSON failed");
        return;
    }

    static const char hdr[] =
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n";
    kirim(fd, hdr, json);
}

static void tangani(int fd, char *path)
{
    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        halaman_utama(fd);
        return;
    }

    if (strcmp(path, "/json") == 0) {
        api_json(fd);
        return;
    }

    if (strncmp(path, "/solat", 6) == 0) {
        int i = -1, nyala = 0;
        // /solat?i=N&on=0|1 — toggle per waktu. i di-zona-kan di sini,
        // solat_set_aktif juga cek tapi balas_kode lebih ramah di web.
        ambil_param(path, "i", &i);
        if (i < 0 || i >= SOLAT_JML ||
            !ambil_param(path, "on", &nyala) ||
            (nyala != 0 && nyala != 1)) {
            balas_kode(fd, "Use /solat?i=0..4&on=1 or &on=0");
            return;
        }
        solat_set_aktif(i, nyala == 1);
        // Matiin toggle = buzzer HARUS ikut diam. Tanpa ini, buzzer yang
        // sedang bunyi nyangkut sampai /off / tombol D3 / reboot — bug
        // yang dicurigai user 31 Okt (task_buzzer loop for(;;) tanpa timeout,
        // s_bunyi tetap true walau pemicunya sudah nonaktif).
        if (nyala == 0) {
            buzzer_diam();
        }
        ESP_LOGI(TAG, "Solat %s %s", solat_nama(i),
                 nyala == 1 ? "aktif" : "nonaktif");
        redirect(fd);
        return;
    }

    if (strncmp(path, "/alarm", 6) == 0) {
        int i = -1, nyala = 0, h = -1, m = -1;
        ambil_param(path, "i", &i);
        if (i < 0 || i >= SLOT_JML) {
            balas_kode(fd, "Slot must be 0..4");
            return;
        }
        // /alarm?i=N&on=0|1 — toggle saklar slot.
        if (ambil_param(path, "on", &nyala) && (nyala == 0 || nyala == 1)) {
            s_slot[i].aktif = (uint8_t)(nyala == 1);
            setelan_simpan();
            // Sama seperti /solat: matiin toggle harus mematikan bunyi
            // yang sedang jalan (task_buzzer gak punya timeout mandiri).
            if (nyala == 0) {
                buzzer_diam();
            }
            ESP_LOGI(TAG, "Slot %d %s", i + 1,
                     nyala == 1 ? "aktif" : "nonaktif");
            redirect(fd);
            return;
        }
        // /alarm?i=N&h=&m=&n= — set jam+label, langsung aktif.
        bool ada_h = ambil_param(path, "h", &h);
        bool ada_m = ambil_param(path, "m", &m);
        if (ada_h && ada_m && alarm_set_valid(h, m)) {
            char label[SLOT_LABEL_MAKS + 1] = "";
            if (ambil_teks(path, "n", label, sizeof(label))) {
                slot_label_bersih(label);
                strncpy(s_slot[i].label, label, SLOT_LABEL_MAKS);
            }
            s_slot[i].label[SLOT_LABEL_MAKS] = '\0';
            s_slot[i].jam = (uint8_t)h;
            s_slot[i].menit = (uint8_t)m;
            s_slot[i].aktif = 1;  // simpan dari form = langsung bunyi nanti
            setelan_simpan();
            ESP_LOGI(TAG, "Slot %d = %02d:%02d '%s' aktif",
                     i + 1, h, m, s_slot[i].label);
            redirect(fd);
            return;
        }
        balas_kode(fd, "Invalid time (hour 00-23, minute 00-59)");
        return;
    }

    if (strcmp(path, "/on") == 0 || strncmp(path, "/on?", 4) == 0) {
        // /on?hz=2700 — set frekuensi lalu bunyi. Cari resonansi piezo:
        // di frekuensi resonansi SPL naik banyak tanpa ubah tegangan.
        int hz = 0;
        if (ambil_param(path, "hz", &hz)) {
            buzzer_set_hz(hz);
        }
        buzzer_mulai();
        redirect(fd);
        return;
    }

    if (strcmp(path, "/off") == 0) {
        buzzer_diam();
        redirect(fd);
        return;
    }

    if (strncmp(path, "/kipas", 6) == 0) {
        int nyala = 0, auto_lagi = 0;
        // /kipas?auto=1 — balik ke aturan suhu (task_kipas aktif lagi).
        if (ambil_param(path, "auto", &auto_lagi) && auto_lagi == 1) {
            app_kipas_manual = false;
            setelan_simpan_kipas(false, app_kipas_nyala);  // auto menang di boot
            ESP_LOGI(TAG, "Kipas balik mode AUTO (aturan suhu)");
            redirect(fd);
            return;
        }
        // /kipas?on=1|0 — mode manual, tahan sampai user pilih auto.
        if (ambil_param(path, "on", &nyala) && (nyala == 1 || nyala == 0)) {
            app_kipas_manual = true;
            relay_kipas_set(nyala == 1);
            app_kipas_nyala = (nyala == 1);
            setelan_simpan_kipas(true, nyala == 1);        // ingat di NVS
            ESP_LOGI(TAG, "Kipas MANUAL %s", nyala == 1 ? "NYALA" : "mati");
            redirect(fd);
            return;
        }
        balas_kode(fd, "Use /kipas?on=1, /kipas?on=0, or /kipas?auto=1");
        return;
    }

    if (strncmp(path, "/lampu", 6) == 0) {
        int nyala = 0;
        bool ada = ambil_param(path, "on", &nyala);
        // Satu path, dua nilai: ?on=1 nyala, ?on=0 mati.
        if (ada && (nyala == 1 || nyala == 0)) {
            relay_lampu_set(nyala == 1);
            app_lampu_nyala = (nyala == 1);
            setelan_simpan_lampu(nyala == 1);   // ingat di NVS: reboot/mati listrik balik lagi
            ESP_LOGI(TAG, "Lampu IN2 %s", nyala == 1 ? "NYALA" : "mati");
        } else {
            balas_kode(fd, "Use /lampu?on=1 or /lampu?on=0");
            return;
        }
        redirect(fd);
        return;
    }

    static const char tidak[] =
        "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n"
        "Connection: close\r\n\r\n";
    send(fd, tidak, sizeof(tidak) - 1, 0);
}

static void web_task(void *arg)
{
    (void)arg;
    int listen_fd = -1;

    while (!wifi_nyala()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        ESP_LOGE(TAG, "socket() gagal");
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in addr = { 0 };
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PORT_WEB);
    addr.sin_addr.s_addr = IPADDR_ANY;

    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        listen(listen_fd, 2) < 0) {
        ESP_LOGE(TAG, "bind/listen gagal");
        close(listen_fd);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Web server siap di http://%s (port %d)",
             wifi_ip_teks(), PORT_WEB);

    for (;;) {
        struct sockaddr_in peer = { 0 };
        socklen_t peer_len = sizeof(peer);
        int fd = accept(listen_fd, (struct sockaddr *)&peer, &peer_len);
        if (fd < 0) {
            ESP_LOGW(TAG, "accept() gagal: errno %d", errno);
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        // ACL: cuma 192.168.1.100-105 (STB/laptop/HP/board) + loopback.
        // Request via iot.kojlab.me datang dari cloudflared di STB
        // (.100) — ikut kena izin ini. IP lain: 403, langsung tutup.
        uint32_t ip = ntohl(peer.sin_addr.s_addr);
        bool izin = ((ip & 0xFFFFFF00) == 0xC0A80100 &&   // 192.168.1.x
                     (ip & 0xFF) >= 100 && (ip & 0xFF) <= 105) ||
                    (ip >> 24) == 127;                    // loopback
        if (!izin) {
            static const char tolak[] =
                "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n"
                "Connection: close\r\n\r\n";
            send(fd, tolak, sizeof(tolak) - 1, 0);
            close(fd);
            continue;
        }

        struct timeval rt = { 2, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof(rt));

        static char s_req[512];
        static char s_path[128];

        int len = recv(fd, s_req, sizeof(s_req) - 1, 0);
        s_req[len > 0 ? len : 0] = '\0';

        // Ambil path: "GET /set?h=6&m=30 HTTP/1.1"
        char *path = s_path;
        path[0] = '\0';
        if (len > 4 && strncmp(s_req, "GET ", 4) == 0) {
            char *p = s_req + 4;
            char *sp = strchr(p, ' ');
            if (sp) {
                *sp = '\0';
            }
            strncpy(path, p, sizeof(s_path) - 1);
        }

        if (path[0]) {
            tangani(fd, path);
        } else {
            static const char salah[] =
                "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n"
                "Connection: close\r\n\r\n";
            send(fd, salah, sizeof(salah) - 1, 0);
        }

        // Tutup socket setelah membalas supaya tidak ada sesi nyangkut.
        close(fd);
    }
}

void web_mulai(void)
{
    xTaskCreate(web_task, "web", 8192, NULL, 4, &s_web_task);
}