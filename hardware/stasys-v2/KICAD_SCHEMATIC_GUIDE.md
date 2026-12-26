# STASYS v2 — KiCad 8 Schematic & Layout Agent Guide

**Last updated:** 2026-12-26

**Audience:** Agents or engineers implementing `hardware/stasys-v2/stasys-v2.kicad_pro`  
**BOM:** [BOM.md](./BOM.md)  
**Firmware GPIO:** [components/system_config/system_config.h](../../components/system_config/system_config.h)

---

## 1. Project bootstrap

```text
hardware/stasys-v2/
  stasys-v2.kicad_pro
  stasys-v2.kicad_sch          # root hierarchical
  stasys-v2.kicad_pcb
  sheets/Power.kicad_sch
  sheets/MCU.kicad_sch
  sheets/Sensors.kicad_sch
  sheets/Analog.kicad_sch
  sheets/USB_UART.kicad_sch
  sheets/UI.kicad_sch
  sheets/TestPoints.kicad_sch
  fabrication/                 # BOM.csv, CPL.csv, Gerbers
```

| Parameter | Value |
|-----------|-------|
| KiCad | 8.x |
| Layers | 4, 1.6 mm, ENIG |
| Outline | 38.0 × 28.0 mm, R2 mm corners |
| Min track/space | 0.15 mm (JLC 4L) |

---

## 2. Global nets (exact names)

| Net | ESP32 / function |
|-----|------------------|
| `I2C_SDA` | GPIO21 |
| `I2C_SCL` | GPIO22 |
| `BAT_SENSE` | GPIO39, ADC1_CH3 |
| `PIEZO_ADC` | GPIO35, ADC1_CH7 |
| `LED_STATUS` | GPIO2 |
| `ESP_TXD0` / `ESP_RXD0` | UART0 ↔ CP2102N |
| `ESP_EN` / `ESP_IO0` | Reset / boot |
| `+5V_USB`, `+VBAT`, `+3V3`, `GND` | Power |
| `USB_D+`, `USB_D−` | USB data |

---

## 3. Sheet wiring specs

### 3.1 Power

```text
J1 VBUS → +5V_USB
CC1/CC2 → 5.1k → GND
+5V_USB → D1 → U4 MCP73831 IN
U4 OUT → +VBAT → J2(+)
U4 PROG ← R8 2k
+VBAT → U5 AP2112K IN
U5 OUT → +3V3
```

Battery divider is on **Analog** sheet; sensed `+VBAT` is same as cell after charger.

### 3.2 MCU (U1 ESP32-WROOM-32E)

Connect module pins to global nets per §2. EN: 10k to +3V3, SW2 to GND. IO0: 10k to +3V3, SW1 to GND. 100 nF on 3V3 pins.

**Antenna keep-out:** Top layer, per Espressif WROOM-32E datasheet — no copper or parts.

### 3.3 Sensors

```text
I2C_SDA/SCL → R1,R2 4.7k → +3V3
U2 ICM-42688-P (BV-PROD) or MPU-6050 (BV-BRINGUP): VDD, GND, SDA, SCL, AD0→GND for 0x68
U3 **QMC5883P** (not QMC5883L): VDD, GND, SDA, SCL; 100 nF each; LCSC C2847467
```

Place U2/U3 within 15 mm of module I²C pins. Keep U3 away from charger switcher.

**Future:** Optional 0 Ω pad ICM INT1 → GPIO4 (not in current `main.cpp`).

### 3.4 Analog

**Battery 2:1 (firmware `STASYS_VOLTAGE_DIVIDER_RATIO = 2.0`):**

```text
+VBAT ─ R5 1M ─┬─ BAT_SENSE → GPIO39, C17 100n to GND
               R6 1M
               GND
```

**Piezo:**

```text
PZ1 → U6 MCP6001 buffer
Bias: +3V3 ─ R11 1M ─┬─ U6 IN+ ; R12 100k to GND
U6 OUT ─ R13 100k ─┬─ PIEZO_ADC; C18 1nF to GND
D2 BAT54S clamps OUT to GND and +3V3
```

### 3.5 USB_UART

J1 D+/D− → U8 USBLC6 → U7 CP2102N → `USB_D±`  
CP2102N TXD → ESP_RXD0, RXD → ESP_TXD0  
VBUS from +5V_USB; digital I/O at 3.3 V.

### 3.6 UI

`LED_STATUS` → R7 330 Ω → LED1 → GND (active high).

### 3.7 Test points

TP1 +3V3, TP2 GND, TP3/4 SDA/SCL, TP5 BAT_SENSE, TP6 PIEZO_ADC, TP7/8 UART, TP9 IO0.

---

## 4. PCB layout checklist

- [ ] 4-layer: F signal / GND plane / 3V3 plane / B signal
- [ ] WROOM antenna keep-out empty on top
- [ ] USB 90 Ω diff pair if D+/D− > 20 mm (match lengths)
- [ ] GND vias under module and LDO
- [ ] J1 edge, J2 opposite antenna side
- [ ] No copper pour under antenna

---

## 5. Agent execution order

1. Create hierarchy + symbols from [BOM.md](./BOM.md) footprints  
2. Wire sheets; ERC clean  
3. PCB placement: U1 first, sensors cluster, USB edge  
4. DRC; export fab  
5. Pilot: upload via CP2102, verify I²C `68` + `2c`, SPP packets  
6. Update [SCHEMATICSGUIDE.md](../../SCHEMATICSGUIDE.md) with measured divider

---

## 6. IMU / firmware alignment

| Variant | U2 | Firmware |
|---------|----|-----------|
| BV-BRINGUP | MPU-6050 | Stock `sensor_hal.cpp` |
| BV-PROD | ICM-42688-P | New driver required |

Do not ship BV-PROD without ICM driver and regression tests.

---

## 7. Compliance

Product label: modular FCC ID from ESP32-WROOM-32E module. Maintain antenna keep-out in enclosure plastics.
