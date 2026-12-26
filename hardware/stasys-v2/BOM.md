# STASYS v2 — Bill of Materials

**Last updated:** 2026-12-26

**Board:** `stasys-v2` wearable sensor pod  
**Revision:** 1.1  
**Date:** 2026-11-28  
**Deep research:** [BOM_COMPONENT_RESEARCH.md](./BOM_COMPONENT_RESEARCH.md)  
**Firmware contract:** [components/system_config/system_config.h](../../components/system_config/system_config.h), [SCHEMATICSGUIDE.md](../../SCHEMATICSGUIDE.md)

| Build variant | MCU | IMU | Mag | Use when |
|---------------|-----|-----|-----|----------|
| **BV-PROD** (default) | ESP32-WROOM-32E-**N16** | **ICM-42688-P** | **QMC5883P** | Produk; port driver ICM |
| **BV-PROD-PSRAM** | ESP32-WROOM-32E-**N16R2** | ICM-42688-P | QMC5883P | Burst IMU 1 kHz + buffer (importer) |
| **BV-BRINGUP** | ESP32-WROOM-32E-**N4** | **MPU-6050** | **QMC5883P** | Spin pertama dengan `sensor_hal.cpp` unchanged |

> **Bluetooth:** Hanya **ESP32 Classic (WROOM-32E/D)** — **bukan** ESP32-S3/C3/C6.  
> **Magnetometer:** Firmware mengunci **QMC5883P @ 0x2C** — **jangan** memasang QMC5883L (alamat 0x0D, register lain).  
> **MCU suffix:** **N16R8 tidak ada** pada WROOM-32E; gunakan **N16** atau **N16R2** (2 MB PSRAM).

---

## Active parts (SMT assembly)

| Ref | Qty | Value | MPN | Manufacturer | Footprint (KiCad) | LCSC (verify stock) | Notes |
|-----|-----|-------|-----|--------------|-------------------|---------------------|-------|
| U1 | 1 | ESP32-WROOM-32E | See variant | Espressif | `Espressif:ESP32-WROOM-32E` | C701343 (N16), C701341 (N4) | Classic BT SPP |
| U2 | 1 | IMU | ICM-42688-P **or** MPU-6050 | TDK / TDK-InvenSense | QFN-24 4×4 | C1881415 / **C24112** | BV-PROD vs BRINGUP |
| U3 | 1 | **QMC5883P** | QMC5883P | QST | LGA-16 3×3 | **C2847467** | I²C 0x2C; ID 0x80 @0x00 — **not QMC5883L** |
| U4 | 1 | Li-ion charger | MCP73831T-2ACI/OT | Microchip | SOT-23-5 | C14879 | PROG 2 kΩ → ~500 mA |
| U5 | 1 | 3.3 V LDO | AP2112K-3.3TRG1 | Diodes Inc | SOT-23-5 | C51118 | ≥600 mA |
| U6 | 1 | Piezo buffer | MCP6001T-I/OT | Microchip | SOT-23-5 | C327663 | Rail-to-rail in |
| U7 | 1 | USB-UART | CP2102N-A02-GQFN28R | Silicon Labs | QFN-28 | C169112 | Factory flash |
| U8 | 1 | USB ESD | USBLC6-2SC6 | STMicro | SOT-23-6 | C8963 | D+/D− |
| D1 | 1 | Schottky | SS34 | — | SMA | C8678 | VBUS |
| D2 | 1 | Dual diode | BAT54S | — | SOT-23 | C523999 | Piezo ADC clamp |
| D3 | 1 | LED green | LTST-C190KGKT | Lite-On | 0603 | C125099 | Charge STAT (opt) |
| LED1 | 1 | LED green | LTST-C190KGKT | Lite-On | 0603 | C125099 | GPIO2 |
| J1 | 1 | USB-C 16P | TYPE-C-31-M-12 | HRO | USB-C SMD | C2765186 | USB2 + VBUS |
| J2 | 1 | LiPo | B2B-PH-SM4-TB | JST | PH-2 | C131337 | 1S |
| SW1 | 1 | BOOT | TS-1187A class | — | SMD 4.6×4.5 | — | GPIO0 |
| SW2 | 1 | RESET | TS-1187A class | — | same | — | EN |

### Resistors (0402, 1%)

| Ref | Qty | Value | LCSC | Function |
|-----|-----|-------|------|----------|
| R1,R2 | 2 | 4.7 kΩ | C25900 | I²C SDA/SCL pull-up |
| R3,R4 | 2 | 5.1 kΩ | C25905 | USB-C CC1/CC2 |
| R5,R6 | 2 | 1 MΩ | C25940 | Battery divider 2:1 → GPIO39 |
| R7 | 1 | 330 Ω | C25904 | LED1 (GPIO2) |
| R8 | 1 | 2 kΩ | C25775 | MCP73831 PROG |
| R9,R10 | 2 | 10 kΩ | C25744 | EN / IO0 pull-up |
| R11,R12 | 1+1 | 1 MΩ, 100 kΩ | C25940, C25741 | Piezo bias |
| R13 | 1 | 100 kΩ | C25741 | Piezo LPF |
| R14 | 1 | 0 Ω | C17168 | IMU AD0 / ADDR strap (optional) |

### Capacitors (0402, X5R 16 V)

| Ref | Qty | Value | LCSC | Notes |
|-----|-----|-------|------|-------|
| C1–C4 | 4 | 10 µF | C15525 | VBUS / VBAT / 3V3 bulk |
| C5–C16 | 12 | 100 nF | C1525 | Per-IC decoupling |
| C17 | 1 | 100 nF | C1525 | BAT_SENSE filter |
| C18 | 1 | 1 nF | C1583 | Piezo LPF |
| C19 | 1 | 4.7 µF | C23733 | CP2102N |

### Mechanical

| Ref | Qty | Description |
|-----|-----|-------------|
| PZ1 | 1 | Piezo ceramic disc ~20 mm (wired to PCB) |
| BAT1 | 1 | LiPo 1S JST-PH 150–500 mAh |

---

## Optional / future (DNP default)

| Ref | MPN | Reason |
|-----|-----|--------|
| U4-alt | BQ24072 | Power-path charge + run BT simultaneously — see research §4 |
| U3-alt | HMC5883L | Firmware fallback 0x1E — **do not populate** if QMC5883P present |
| U2-alt | BMI270 | Proto IMU di Indonesia sebelum lock ICM — needs driver |

---

## Indonesia sourcing (prototype modules)

| Part | Channel | Search / catatan |
|------|---------|------------------|
| WROOM-32E-N16/N4 | EasyWare, Shopee | Cetakan modul + FCC label |
| WROOM-32E-N16R2 | Importer, DigiKey | Jarang stok LCSC |
| BMI270 module | [Folf Labs](https://store.folflabs.com/) | Driver dev |
| QMC5883P chip | LCSC/JLC atau modul GY-271 | Pastikan **P**, bukan L |
| ICM-42688-P | LCSC C1881415 atau modul GY-601xx | |

---

## DNP / population by variant

| Ref | BV-BRINGUP | BV-PROD |
|-----|------------|---------|
| U2 | MPU-6050 | ICM-42688-P |
| U1 | N4 | N16 |
| U3 | QMC5883P only | QMC5883P only |

---

## Fabrication outputs

KiCad agents: `fabrication/BOM.csv`, `fabrication/CPL.csv`, Gerbers — isi LCSC dari tabel di atas per spin.

Wiring: [KICAD_SCHEMATIC_GUIDE.md](./KICAD_SCHEMATIC_GUIDE.md).
