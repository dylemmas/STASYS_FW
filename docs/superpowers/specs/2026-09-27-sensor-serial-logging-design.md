# Sensor Serial Logging Design

**Last updated:** 2026-12-26

## Goal

Add readable serial diagnostics for the accelerometer, gyroscope, and magnetometer after Bluetooth authentication.

## Behavior

The existing authenticated `sensor_task` will emit one diagnostic line every 500 ms. The log will not appear before authentication and will not change the Bluetooth packet format or authentication protocol.

Each line will contain:

- Accelerometer X/Y/Z in m/s², using the existing peak acceleration values.
- Gyroscope X/Y/Z in rad/s, using the existing averaged and converted values.
- Magnetometer X/Y/Z as raw sensor counts.

The output format will be:

```text
SENS accel[m/s2]=(x,y,z) gyro[rad/s]=(x,y,z) mag[raw]=(x,y,z)
```

## Implementation

Reuse the values already calculated for each sensor packet in `sensor_task`. Track elapsed diagnostic time with the existing microsecond timer and print after the first completed 500 ms interval. This avoids a second I2C reader and prevents sensor-bus contention.

Use the existing ESP-IDF logging facility with the `stasys` tag. Logging will occur independently of whether a packet is transmitted successfully, provided the sensor read completed.

## Error handling

If the MPU read fails, the existing task behavior remains unchanged and no diagnostic line is emitted for that cycle. If the magnetometer is unavailable, its existing zero values are logged, preserving the current packet behavior.

## Validation

- Build the firmware successfully.
- Confirm the generated binary contains the change and flashes successfully if a board is connected.
- Confirm the serial monitor prints one `SENS` line approximately every 500 ms after authentication.
- Confirm each line contains three accelerometer, three gyroscope, and three magnetometer values.
- Confirm no `SENS` lines appear before authentication and Bluetooth packet serialization remains unchanged.
