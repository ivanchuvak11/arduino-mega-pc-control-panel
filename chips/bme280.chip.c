// Wokwi Custom Chip: BME280 Environmental Sensor (I2C 0x76)
#include "wokwi-api.h"
#include <stdint.h>
#include <stdbool.h>

typedef struct {
  uint32_t temp_attr;
  uint32_t hum_attr;
  uint32_t press_attr;
  uint8_t reg_addr;
  bool got_reg_addr;
} bme280_state_t;

static bme280_state_t state;

static bool on_i2c_connect(void *user_data, uint32_t address, bool read) {
  (void)user_data;
  (void)address;
  if (!read) {
    state.got_reg_addr = false;
  }
  return true;
}

static uint8_t on_i2c_read(void *user_data) {
  (void)user_data;
  uint8_t reg = state.reg_addr++;
  int32_t temp_c = (int32_t)attr_read(state.temp_attr);
  int32_t hum_pct = (int32_t)attr_read(state.hum_attr);
  int32_t press_hpa = (int32_t)attr_read(state.press_attr);

  uint32_t adc_T = (uint32_t)(262144 + temp_c * 5120);
  uint32_t adc_P = (uint32_t)(1048576 - press_hpa * 500);
  uint32_t adc_H = (uint32_t)(hum_pct * 128);

  switch (reg) {
    case 0xD0: return 0x60; // BME280 CHIP ID
    case 0xF3: return 0x00; // Status ready
    // dig_T1 = 0x4000 (16384)
    case 0x88: return 0x00;
    case 0x89: return 0x40;
    // dig_T2 = 0x4000 (16384)
    case 0x8A: return 0x00;
    case 0x8B: return 0x40;
    // dig_P1 = 31250 (0x7A12)
    case 0x8E: return 0x12;
    case 0x8F: return 0x7A;
    // dig_H2 = 512 (0x0200)
    case 0xE1: return 0x00;
    case 0xE2: return 0x02;
    // Pressure raw (0xF7..0xF9)
    case 0xF7: return (uint8_t)((adc_P >> 12) & 0xFF);
    case 0xF8: return (uint8_t)((adc_P >> 4) & 0xFF);
    case 0xF9: return (uint8_t)((adc_P & 0x0F) << 4);
    // Temperature raw (0xFA..0xFC)
    case 0xFA: return (uint8_t)((adc_T >> 12) & 0xFF);
    case 0xFB: return (uint8_t)((adc_T >> 4) & 0xFF);
    case 0xFC: return (uint8_t)((adc_T & 0x0F) << 4);
    // Humidity raw (0xFD..0xFE)
    case 0xFD: return (uint8_t)((adc_H >> 8) & 0xFF);
    case 0xFE: return (uint8_t)(adc_H & 0xFF);
    default: return 0x00;
  }
}

static bool on_i2c_write(void *user_data, uint8_t data) {
  (void)user_data;
  if (!state.got_reg_addr) {
    state.reg_addr = data;
    state.got_reg_addr = true;
  }
  return true;
}

static void on_i2c_disconnect(void *user_data) {
  (void)user_data;
}

void chip_init(void) {
  state.temp_attr = attr_init("temperature", 23);
  state.hum_attr = attr_init("humidity", 48);
  state.press_attr = attr_init("pressure", 1013);
  state.reg_addr = 0;
  state.got_reg_addr = false;

  const i2c_config_t i2c_config = {
    .user_data = &state,
    .address = 0x76,
    .scl = pin_init("SCL", INPUT_PULLUP),
    .sda = pin_init("SDA", INPUT_PULLUP),
    .connect = on_i2c_connect,
    .read = on_i2c_read,
    .write = on_i2c_write,
    .disconnect = on_i2c_disconnect,
  };
  i2c_init(&i2c_config);
}
