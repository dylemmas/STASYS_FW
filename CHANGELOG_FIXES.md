# CHANGELOG_FIXES — STASYS_FW

**Last updated:** 2026-12-26

Catatan perbaikan terverifikasi (terbaru di atas).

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
