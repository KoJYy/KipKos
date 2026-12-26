#!/usr/bin/env python3
"""Lampu otomatis: HP keluar WiFi → matikan lampu KipKos.

Pantau MAC HP lewat ONT FiberHome (get_lan_status) tiap 15 dtk:
  - HP hilang 6x berturut (90 dtk) + jam 22:00-06:00 + lampu nyala
    -> POST /lampu?on=0, set flag (yang matiin daemon)
  - HP balik + flag terpasang -> restore /lampu?on=1
  - Poll/login gagal = DIAM (jangan ubah miss/flag, jangan nebak)
  - Manual web menang: setelah daemon matiin, dia gak maksa lagi
    sampai HP balik (flag mencegah off-berulang)

Env wajib: LAMPU_MAC (MAC HP, format AA:BB:CC:DD:EE:FF),
LAMPU_ONT_USER + LAMPU_ONT_PW (akun admin ONT FiberHome).
Opsional: LAMPU_ONT_URL (default http://192.168.1.1/cgi-bin/ajax),
LAMPU_ESP_URL (default http://192.168.1.105), LAMPU_POLL (dtk, default 15),
LAMPU_MISSES (default 6), LAMPU_FORCE_WINDOW=1 (jam malam dipaksa).

Jalankan: python3 lampu_hadir.py   (systemd: lampu-hadir.service)
Deps: requests, cryptography
"""
import os
import random
import time
from datetime import datetime

import requests
from cryptography.hazmat.primitives import padding as sym_padding
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

ONT = os.environ.get("LAMPU_ONT_URL", "http://192.168.1.1/cgi-bin/ajax")
ESP = os.environ.get("LAMPU_ESP_URL", "http://192.168.1.105")
USER = os.environ.get("LAMPU_ONT_USER", "")
PW = os.environ.get("LAMPU_ONT_PW", "")
KEY = b"opqrstuvwxyz{|}~"

MAC_HP = os.environ.get("LAMPU_MAC", "").upper()
POLL = int(os.environ.get("LAMPU_POLL", "15"))
MISSES = int(os.environ.get("LAMPU_MISSES", "6"))
FORCE_WINDOW = os.environ.get("LAMPU_FORCE_WINDOW") == "1"
# Flag "daemon yg matiin lampu" disimpan ke DISK biar reboot STB
# (mis. mati listrik) tidak melupakannya — tanpa ini, sesudah reboot
# daemon cuma bisa matiin, gak akan pernah restore on=1 lagi.
FLAG_PATH = os.environ.get("LAMPU_FLAG", "/var/lib/lampu-hadir/flag")


def ts() -> str:
    return datetime.now().strftime("%Y-%m-%d %H:%M:%S")


def log(pesan: str) -> None:
    print(f"[{ts()}] {pesan}", flush=True)


def fhencrypt(s: str) -> str:
    """AES-CBC key=IV, hex uppercase — sama persis kayak try_login.py."""
    padder = sym_padding.PKCS7(128).padder()
    data = padder.update(s.encode()) + padder.finalize()
    enc = Cipher(algorithms.AES(KEY), modes.CBC(KEY)).encryptor()
    return (enc.update(data) + enc.finalize()).hex().upper()


def _acak() -> int:
    return random.randint(1, 10**9)


def login() -> str:
    """Login ONT, return sessionid.

    Perilaku ONT ini (terukur 2026-10-11): begitu ADA sesi admin aktif,
    sid segar dari get_refresh_sessionid langsung valid buat GET (termasuk
    get_lan_status) tanpa do_login. login_result=1 = sudah ada sesi orang
    lain — JANGAN logout (nyikut sesi aktif, mis. browsing admin) dan
    jangan retry do_login (403/lockout). Langsung pakai sid segar itu.
    login_result=0 = kita yang buat sesi baru (ONT lagi kosong).
    """
    r = requests.get(ONT, params={"ajaxmethod": "get_refresh_sessionid",
                                  "_": _acak()}, timeout=8)
    sid = r.json().get("sessionid")
    if not sid:
        raise RuntimeError("gagal dapat sessionid")

    body = {"ajaxmethod": "do_login", "username": USER, "loginpd": fhencrypt(PW),
            "port": "0", "sessionid": sid, "_": _acak()}
    try:
        res = requests.post(ONT, data=body, timeout=8).json().get("login_result")
    except ValueError:
        # 403 body kosong = rate-limit login — sid segar tetap dipakai
        # (kalau memang sudah ada sesi aktif); kalau tidak, poll berikutnya
        # akan gagal dan dicoba lagi.
        res = 1
    if res not in (0, 1):
        # 2=lockout, 3=disabled, 4=salah — jangan nekat retry
        raise RuntimeError(f"login_result={res}")
    return sid


def poll_hadir(sid: str) -> bool | None:
    """True=HP Active, False=tidak, None=sesi mati (perlu re-login)."""
    r = requests.get(ONT, params={"ajaxmethod": "get_lan_status",
                                  "sessionid": sid, "_": _acak()}, timeout=8)
    d = r.json()
    if d.get("session_valid") != 1:
        return None
    for c in d.get("lan_status", {}).get("data", []):
        if str(c.get("MACAddress", "")).upper() == MAC_HP:
            # Active kadang string "1" kadang number 1
            return str(c.get("Active")) == "1"
    return False  # MAC gak ada di daftar = hilang


def langkah(hadir: bool, malam: bool, lampu: bool, miss: int, flag: bool,
            perlu: int):
    """State machine murni (di-test terpisah).

    Return (miss_baru, flag_baru, aksi) — aksi: None | "off" | "on".
    - hadir: reset miss; kalau flag (daemon tadi yg matiin) -> restore "on"
    - hilang: naikkan miss; cukup + malam + lampu nyala + belum flag -> "off"
    - flag=1 setelah off: gak off lagi (manual web menang sampai HP balik)
    """
    if hadir:
        if flag:
            return 0, False, "on"
        return 0, False, None
    miss += 1
    if miss >= perlu and malam and lampu and not flag:
        return miss, True, "off"
    return miss, flag, None


def lampu_nyala() -> bool:
    return requests.get(ESP + "/json", timeout=5).json().get("l") == 1


def flag_muat() -> bool:
    """Baca flag dari disk — dipanggil sekali saat startup."""
    try:
        with open(FLAG_PATH) as f:
            return f.read().strip() == "1"
    except OSError:
        return False


def flag_simpan(v: bool) -> None:
    """Sinkronkan flag ke disk. Gagal tulis = tetap jalan (in-memory)."""
    try:
        if v:
            os.makedirs(os.path.dirname(FLAG_PATH), exist_ok=True)
            with open(FLAG_PATH, "w") as f:
                f.write("1\n")
        else:
            os.remove(FLAG_PATH)
    except OSError as e:
        log(f"flag file gagal ({'tulis' if v else 'hapus'}): {e}")


def lampu_set(nyala: bool) -> None:
    requests.get(f"{ESP}/lampu?on={1 if nyala else 0}", timeout=5)


def jam_malam() -> bool:
    if FORCE_WINDOW:
        return True
    h = datetime.now().hour
    return h >= 22 or h < 6


def main() -> None:
    if not MAC_HP or not USER or not PW:
        raise SystemExit(
            "Set LAMPU_MAC, LAMPU_ONT_USER, dan LAMPU_ONT_PW dulu "
            "(lihat docstring/README).")
    # flag in-memory: kalau STB restart pas daemon lagi ngatur lampu,
    # restore hilang (ceiling: lampu bisa nyangkut mati — aman, toh
    # user bisa nyalain manual). ponytail: pindah ke file kalau sering kena.
    sid = login()
    log(f"login OK, pantau {MAC_HP} tiap {POLL}s, miss threshold {MISSES}")
    miss, flag = 0, flag_muat()
    if flag:
        log("flag dari disk: lampu pernah dimatikan daemon, "
            "akan restore saat HP balik")

    while True:
        mulai = time.time()
        try:
            hadir = poll_hadir(sid)
            if hadir is None:
                sid = login()
                hadir = poll_hadir(sid)
                if hadir is None:
                    raise RuntimeError("sesi tetap mati setelah re-login")
        except Exception as e:
            # poll gagal = diam: miss/flag gak diubah
            log(f"poll gagal (diam): {e}")
            time.sleep(POLL)
            continue

        try:
            lampu = lampu_nyala() if not hadir else False
        except Exception as e:
            log(f"ESP /json gagal (diam): {e}")
            time.sleep(POLL)
            continue

        miss_baru, flag_baru, aksi = langkah(
            hadir, jam_malam(), lampu, miss, flag, MISSES)

        if not hadir and miss == 0:
            log("HP hilang dari WiFi")
        if aksi == "on":
            try:
                lampu_set(True)
                log("HP balik -> restore lampu on=1")
            except Exception as e:
                log(f"restore gagal: {e}")
                flag_baru = True  # coba lagi cycle berikut
        elif aksi == "off":
            try:
                lampu_set(False)
                log(f"HP hilang {miss_baru}x + jam malam + lampu nyala "
                    "-> matikan lampu")
            except Exception as e:
                log(f"matikan lampu gagal: {e}")
                flag_baru = False

        if flag_baru != flag:
            flag_simpan(flag_baru)   # persist sebelum dipakai cycle berikut
        miss, flag = miss_baru, flag_baru
        time.sleep(max(0.0, POLL - (time.time() - mulai)))


if __name__ == "__main__":
    main()
