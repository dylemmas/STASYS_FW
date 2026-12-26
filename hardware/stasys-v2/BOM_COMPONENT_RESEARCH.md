# STASYS v2 — Component Selection Research (Rev 1.1)

**Last updated:** 2026-12-26

Deep engineering notes untuk memilih dan membeli komponen. **Firmware adalah arbiter akhir** — lihat [sensor_hal.cpp](../../components/sensors/sensor_hal.cpp) dan [CLAUDE.md](../../CLAUDE.md).

---

## 1. Mikrokontroler (U1)

### Persyaratan produk STASYS

- **Bluetooth Classic BR/EDR + SPP** (bukan BLE saja).
- **ESP32-S3 / C3 / C6 tidak memenuhi** tanpa rewrite protokol host.
- Arus TX BT ~**240 mA** (datasheet WROOM); LDO 600 mA masih cukup dengan margin sensor.
- **IO16** terpakai internal pada modul **R2** (PSRAM); jangan routing GPIO16 keluar pada varian NxR2.

### Varian modul yang valid (Espressif datasheet v2.1)

| MPN | Flash | PSRAM | LCSC (contoh) | Cocok untuk |
|-----|-------|-------|---------------|-------------|
| ESP32-WROOM-32E-**N4** | 4 MB | — | **C701341** | BV-BRINGUP, firmware saat ini |
| ESP32-WROOM-32E-**N16** | 16 MB | — | **C701343** | OTA + log besar, **tanpa** buffer IMU 1 kHz di PSRAM |
| ESP32-WROOM-32E-**N16R2** | 16 MB | **2 MB** | import / DigiKey (jarang stok LCSC) | **Rekomendasi roadmap** burst IMU |
| ESP32-WROVER-E-**N16R8** | 16 MB | **8 MB** | import | Hanya jika benar-benar butuh PSRAM besar; **paket lebih tinggi (31 mm)** — sulit wearable 28 mm |

**Koreksi BOM v1.0:** **ESP32-WROOM-32E-N16R8 tidak ada** pada keluarga WROOM-32E. Suffix R8 pada ESP32 ada di **WROVER-E** / **ESP32-S3**, bukan WROOM-32E.

### Rekomendasi pemilihan

| Tier | Pilih | Alasan |
|------|-------|--------|
| **Produksi v1 (firmware existing)** | **WROOM-32E-N16** (C701343) | 16 MB flash untuk dual OTA nanti; stok LCSC bagus; cukup untuk streaming 100 Hz |
| **Produksi v2 (burst 1 kHz)** | **WROOM-32E-N16R2** | 2 MB PSRAM untuk ring buffer; beli via EasyWare/Shopee/importer |
| **Bringup** | **WROOM-32E-N4** (C701341) | Murah, partition table saat ini |

### Indonesia

- Modul: EasyWare Bandung, Shopee "WROOM-32E", Freelab — verifikasi cetakan chip **ESP32-D0WD-V3**.
- Hindari modul “ESP-32” generik tanpa FCC/CE path jika produk dijual komersial.

---

## 2. IMU (U2)

### Konteks aplikasi

- Deteksi tembakan: **jerk accel + piezo**; gyro untuk hold/recoil.
- Paper wearable racquet: fusio accel+gyro mengalahkan accel saja pada gerakan lemah.
- **MPU-6050**: driver ada, noise tinggi vs generasi baru.

### Perbandingan (publikasi pabrikan, setara bandwidth)

| Sensor | Gyro noise (typ.) | Accel noise (typ.) | ODR max (I²C) | Driver STASYS | Indonesia proto |
|--------|-------------------|--------------------|---------------|---------------|-----------------|
| **MPU-6050** | ~dps-level lama | ~mg-level lama | 1 kHz | **Siap** | Modul murah di mana-mana |
| **BMI270** | &lt;7 mdps/√Hz (perf) | 160 µg/√Hz | 6.4 kHz gyro | Port driver | **Folf Labs** modul I²C |
| **ICM-42688-P** | **2.8 mdps/√Hz** | **70 µg/√Hz** | 32 kHz (datasheet) | Port driver | Chip LCSC; modul import |

### Rekomendasi

| Variant | U2 | Catatan |
|---------|----|---------|
| **BV-BRINGUP** | **MPU-6050** | LCSC **C24112** (verifikasi stok); footprint QFN-24 |
| **BV-PROD** | **ICM-42688-P** | LCSC **C1881415**; target ODR 1 kHz, accel ±8 g / gyro ±500–2000 dps |
| **Jembatan risiko rendah** | **BMI270** | Validasi algoritme di **modul Folf** sebelum lock PCB ICM |

### Layout

- Tempatkan U2 **&lt;10 mm** dari U1; ground pad solid; 100 nF dekat VDD.
- Hindari getaran langsung ke BGA/LGA tanpa pad solder penuh.

---

## 3. Magnetometer (U3) — **Kritis**

### Yang diharapkan firmware (bukan pilihan opsional)

Dari `staysys_sensors_init` / `staysys_qmc_read`:

| Parameter | Nilai |
|-----------|-------|
| Alamat I²C 7-bit | **0x2C** |
| CHIP_ID @ reg **0x00** | **0x80** |
| Init reg **0x0B** = 0x00, **0x0A** = **0x55** | mode normal ~50 Hz |
| Data @ reg **0x01–0x06** | LSB first per axis (implementasi saat ini) |

Ini adalah protokol **QMC5883P**, bukan QMC5883L.

### QMC5883L vs QMC5883P

| | **QMC5883L** (lama) | **QMC5883P** (yang dipakai) |
|--|---------------------|-----------------------------|
| Alamat | **0x0D** | **0x2C** |
| Chip ID | **0xFF** @ reg 0x0D | **0x80** @ reg 0x00 |
| Map register | Data mulai 0x00 | Data mulai 0x01 |
| Status LCSC | C194404 (EOL diganti P) | **C2847467** |

**Kesimpulan:** BOM **tidak boleh** memasang **QMC5883L** pada PCB produksi — probe firmware **gagal**, magnetometer kosong.

### Pasar Indonesia & modul palsu

- Banyak **GY-273** tertulis HMC5883L tetapi isi **QMC5883P** @ 0x2C — ini yang sudah diverifikasi di [CLAUDE.md](../../CLAUDE.md).
- PCB produksi: pasang chip **QMC5883P** (LGA-16 3×3) dari distribusi resmi.
- **HMC5883L** @ 0x1E hanya fallback software; jangan dijadikan satu-satunya part di BOM.

### Alternatif (butuh firmware baru)

| Part | Catatan |
|------|---------|
| **MMC5983MA** | I²C, range lebih besar; driver baru |
| **IST8308** | Murah; kalibrasi besi |
| **LIS2MDL** | ST; tidak drop-in |

---

## 4. Power path (U4, U5)

### Perkiraan arus (puncak)

| Blok | mA |
|------|-----|
| ESP32 BT TX | ~240 |
| Sensor I²C + LDO quiescent | ~50 |
| CP2102N (jika USB aktif) | ~25 |
| **Total** | **~320** (margin ke 600 mA OK) |

### Charger: MCP73831 vs BQ24072

| | **MCP73831** | **BQ24072** |
|--|--------------|-------------|
| Package | SOT-23-5 | QFN-20 |
| I_charge max | 500 mA | 1.5 A |
| **Charge sambil streaming BT** | Beban sistem menarik arus dari cell → termination bisa ambigu | **Power path** — system fed dari USB |
| Wearable STASYS | OK untuk v1 (streaming &lt;500 mA, idle charge) | **Revisi v1.1** jika lapangan: charge + latihan + BT |

**Rekomendasi v1.0 BOM:** tetap **MCP73831T-2ACI/OT** (LCSC C14879), PROG **2 kΩ → ~500 mA**.

**Upgrade terdokumentasi:** BQ24072 + OR path 3.3 V dari OUT charger.

### LDO: AP2112K-3.3

- Dropout ~200 mV @ 600 mA; pada ~3.4 V battery masih stabil.
- Alternatif setara: XC6220B332MR, RT9080-33GJ5.

---

## 5. USB / UART (U7, U8, J1)

| Part | Alasan |
|------|--------|
| **CP2102N-A02** | Driver stabil Windows; auto-reset DTR/RTS ke EN/IO0 (routing di PCB) |
| **CH340C** | Alternatif murah Indonesia; perhatikan phantom enumeration |
| **USBLC6-2SC6** | ESD universal USB2 |
| **HRO TYPE-C-31-M-12** | Umum di JLC; **CC 5.1 kΩ×2** wajib |

**D1 SS34:** OR / proteksi reverse dari VBUS — pastikan tidak menurunkan headroom charger di bawah 4.5 V.

---

## 6. Piezo analog (U6, PZ1, D2)

- **MCP6001**: rail-to-rail, single-supply, murah, cukup untuk buffering (bukan gain tinggi).
- Bias ~**VDD/2** → ADC ESP32 membaca AC riding on 1.65 V.
- **BAT54S** clamp wajib — piezo bisa >3.3 V.
- Footprint **PZ1**: pad solder + relief strain; disc 20 mm di enclosure, bukan rigid SMT.

Kalibrasi: tuning **R11–R13, C18** setelah 50 tembakan uji — firmware hanya lihat ADC mentah.

---

## 7. Passives & kesalahan BOM umum

| Item | Rekomendasi |
|------|-------------|
| I²C pull-up | **4.7 kΩ** ke 3V3 (bukan hanya internal ESP) |
| Divider baterai | **R5=R6=1 MΩ** → ratio 2.0; ukur dengan DMM sebelum production |
| **LCSC C25905** | Jangan dipakai untuk 330 Ω dan 5.1 kΩ sekaligus — **pisahkan part number per nilai** |
| Decoupling | 100 nF per VDD IC + 10 µF bulk dekat U5 |

---

## 8. Matriks keputusan ringkas (untuk pembeli / KiCad agent)

```
                    BV-BRINGUP          BV-PROD v1
U1 MCU              WROOM-32E-N4        WROOM-32E-N16 (bukan N16R8)
U2 IMU              MPU-6050            ICM-42688-P
U3 MAG              QMC5883P            QMC5883P (NEVER QMC5883L)
U4 Charger          MCP73831            MCP73831 (BQ24072 = rev B)
```

---

## 9. Checklist verifikasi setelah SMT

1. I²C scan: **0x68** (IMU), **0x2C** (mag); **bukan** 0x0D.
2. Log: `mag probe: qmc@0x2c present=1` dan dump register.
3. `0x0A` written 0x55 → mag non-zero on SENS line.
4. GPIO39 divider: battery % ~ match DMM pada cell.
5. Piezo tap: raw naik tanpa ADC mentok 4095.

---

## Referensi

- Espressif ESP32-WROOM-32E datasheet (series comparison, PSRAM R2)
- QST QMC5883P / QMC5883L datasheets (alamat & register)
- TDK ICM-42688-P datasheet; Bosch BMI270 datasheet
- LCSC: C2847467 (QMC5883P), C701343 (WROOM-32E-N16), C701341 (N4)
