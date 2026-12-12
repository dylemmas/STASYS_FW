#pragma once

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"

#define STASYS_BATTERY_GPIO GPIO_NUM_39
#define STASYS_PIEZO_GPIO GPIO_NUM_35
#define STASYS_I2C_SDA GPIO_NUM_21
#define STASYS_I2C_SCL GPIO_NUM_22
#define STASYS_MPU_ADDR 0x68
#define STASYS_ICM_WHOAMI 0x47
#define STASYS_MPU_WHOAMI 0x68
#define STASYS_QMC_ADDR 0x2c
#define STASYS_HMC_ADDR 0x1e
#define STASYS_OVERSAMPLE_LOOPS 10
#define STASYS_PACKET_PERIOD_US 10000
#define STASYS_SENSOR_DELAY_US 400
#define STASYS_BATTERY_MIN_VOLTAGE 3.0f
#define STASYS_BATTERY_MAX_VOLTAGE 4.2f
#define STASYS_VOLTAGE_DIVIDER_RATIO 2.0f

/* IMU full-scale scaling: accel ±4 g, gyro ±500 dps (see sensor_hal.cpp). */
#define STASYS_ACCEL_LSB_PER_G 8192.0f
#define STASYS_GYRO_LSB_PER_DPS 65.5f
#define STASYS_DEG2RAD 0.0174532925f
#define STASYS_GRAVITY_MPS2 9.81f

typedef struct {
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t mpu;
    i2c_master_dev_handle_t qmc;
    i2c_master_dev_handle_t hmc;
    adc_oneshot_unit_handle_t adc1;
    adc_channel_t battery_channel;
    adc_channel_t piezo_channel;
    bool initialized;
    bool mpu_ready;
    bool icm_present;
    uint8_t imu_whoami;
    bool qmc_present;
    bool hmc_present;
} staysys_hal_t;
