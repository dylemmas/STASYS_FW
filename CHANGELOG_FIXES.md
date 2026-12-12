# CHANGELOG_FIXES — STASYS_FW

Catatan perbaikan terverifikasi (terbaru di atas).

### Fix #3 — Konsolidasi repo: hapus firmware Arduino mati + duplikasi konstanta

| Field | Detail |
|-------|--------|
| **Tanggal** | 2026-12-12 |
| **File** | `src/*` (25 file dihapus), `components/system_config.h` (dihapus), `components/system_config/system_config.h`, `components/stasys_analytics/`, `components/stasys_cal/`, `components/stasys_cmd/`, `src/main.cpp`, `CLAUDE.md`, `.gitignore` |
| **Masalah** | Repo berisi dua generasi firmware. `src/` punya 25 file (13 `.cpp` + 12 `.h`, ~5.000 baris) yang semuanya masih `#include <Arduino.h>`; `src/CMakeLists.txt` hanya mendaftarkan `main.cpp`. Selain itu: `system_config.h` ada dua salinan byte-identik, konstanta IMU (`8192`, `65.5`, `DEG2RAD`) didefinisikan di 3 file dengan presisi berbeda (`0.0174533f` vs `0.0174532925f`), `STASYS_AUTH_VERSION`/`SALT_SIZE` didefinisikan di dua header, `STASYS_ICM_ADDR` tidak terpakai dan nilainya salah, serta `send_immediate()` hanya pembungkus `enqueue_packet()`. |
| **Akar** | Migrasi Arduino → ESP-IDF components tidak pernah menyingkirkan tree lama, dan konstanta hardware disalin ke tiap file baru alih-alih dipakai bersama. |
| **Fix** | Hapus 25 file `src/` mati + `components/system_config.h` duplikat; pindahkan konstanta IMU ke `system_config.h`; hapus konstanta ganda/API tak terpakai; inline `send_immediate`; hitung `last_gyro` sekali setelah loop (semantik "sampel terakhir" dipertahankan); perbaiki `0x47` (WHO_AM_I, bukan alamat I2C) di CLAUDE.md; tambah `*.egg-info/` ke `.gitignore`. |
| **Verifikasi** | **Bukti file mati benar-benar tidak dikompilasi: `main.cpp.o` byte-identik (md5 `f4d251935ac79c445c0b3118258456d4`) dengan dan tanpa 25 file tersebut.** Build bersih dari nol: SUCCESS, RAM 53.860 B (16,4%), Flash 903.279 B (57,4%) — RAM sama persis dengan baseline. `python -m unittest discover -s test` → **46 tests OK**. `git ls-files src/` → 2 file; `find -name system_config.h` → 1; `grep -rn Arduino.h src components` → 0. |
| **Pelajaran** | `-Isrc` ada di include path sebelum `components/*`, jadi nama header yang sama bisa ambigu. Jangan menebak urutan resolusi — buktikan dengan hash object file sebelum menghapus. `signature`/`diff` saja tidak cukup; hash `.o` adalah bukti definitif. |
| **Log Keyword** | Arduino.h, main.cpp.o md5, system_config.h duplikat, STASYS_ICM_ADDR, STASYS_AUTH_VERSION, DEG2RAD, send_immediate |
| **Deploy** | Belum di-flash ke perangkat (perubahan tidak mengubah image: flash selisih 24 B dari noise build, RAM identik). Push ke `origin/feat/telemetry-v2-shot-timing` (`2310630`). |

### Fix #2 — Auth Bluetooth SPP v3: challenge-response sebelum streaming

| Field | Detail |
|-------|--------|
| **Tanggal** | 2026-11-22 |
| **File** | `src/main.cpp`, `components/app_protocol/`, `components/system_config*.h`, `tools/stasys_packet.py`, `test/test_stasys_packet.py`, dokumentasi auth |
| **Masalah** | SPP sebelumnya mengirim telemetry tanpa autentikasi aplikasi; host tidak memiliki kontrak challenge-response yang teruji. |
| **Akar** | Firmware dan receiver hanya mengandalkan framing paket, tanpa verifikasi proof per koneksi. |
| **Fix** | Menambahkan handshake HMAC-SHA256 v3 sebelum telemetry, implementasi receiver Python, test vector dan dokumentasi protokol. |
| **Verifikasi** | `python -m unittest discover -s test` → **18 tests OK**; clean PlatformIO build → **SUCCESS**, RAM 50,340 B, flash 893,343 B (56.8%); build memberi warning ukuran flash terdeteksi 2 MB vs konfigurasi 4 MB. |
| **Pelajaran** | Auth protokol aplikasi tidak mengenkripsi link SPP; salt development bersama bukan kredensial produksi dan perlu diganti per batch. |
| **Log Keyword** | `READY v=3`, `AUTH`, `PROOF`, HMAC-SHA256, SPP |
| **Deploy** | Belum di-flash ke perangkat. Ganti development salt sebelum produksi. |

### Fix #1 — Dokumentasi auth v3 Python + koreksi README tools

| Field | Detail |
|-------|--------|
| **Tanggal** | 2026-11-19 |
| **File** | `docs/STASYS_AUTH_PROTOCOL_PYTHON.md` (baru), `tools/README.md`, `docs/STASYS_AUTH_PROTOCOL.md` (pointer) |
| **Masalah** | Tidak ada panduan protokol v3 untuk konsumen Python; `tools/README.md` masih menyatakan firmware mengirim `READY v=2` tanpa proof exchange sehingga host-side guidance salah. |
| **Akar** | Auth v3 ditambahkan ulang di firmware/`stasys_packet.py` tanpa dokumentasi host yang menyertainya; README tools tidak diperbarui. |
| **Fix** | Menambah panduan Python (handshake, crypto, frame 36 byte, snippet, test vector) dan memperbaiki bagian Transport di `tools/README.md` agar selaras dengan `READY v=3` + `AUTH`/`PROOF`/`OK`. |
| **Verifikasi** | `python -m unittest discover -s test` → **18 tests OK** (0.011s); 8 blok Python di dokumen dikompilasi; test vector assert cocok dengan `test/test_stasys_packet.py`; semua simbol yang didokumentasikan dari `tools.stasys_packet` dapat di-import. |
| **Pelajaran** | Saat wire contract berubah, perbarui **semua** panduan transport (Android, Python, tools README) dalam PR yang sama. |
| **Log Keyword** | `READY v=2`, `STASYS_AUTH_PROTOCOL_PYTHON`, `tools/README`, auth v3, HMAC |
| **Deploy** | Dokumen saja — tidak ada perubahan firmware. |
