#pragma once
/**
 * @brief NAR kartındaki ivme sensörü (ICM-42670 ailesi, I2C 0x68, SDA 15 / SCL 14).
 *
 * Yalnız ivme okunur; kalkış yardımcısı eğimi ve geri kaymayı bundan çıkarır.
 * Konum hesabındaki imu_* (ICM-42688, ENABLE_IMU) ile ilgisi yok.
 *
 * ⚠ 0x01 (DEVICE_CONFIG) kaydına YAZMA: bu çipte SPI kipini seçer, I2C'yi güç
 * kesilene kadar kilitler.
 *
 * Besleme: sensörün rayı (AXP2101 ALDO4) fişe takılınca KAPALI başlayabilir ve
 * beslemesiz sensör I2C hattını ~2 V'a kırpar; o hatta güç yongası da cevap
 * vermez. tilt_start() bunu NarRTOS Wear'daki denenmiş yolla açar
 * (hal/i2c_bus.cpp, axp2101_driver.cpp): önce normal yol, olmazsa ACK
 * beklemeden ~5 mA sürüşle "kör yazma".
 */
#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

esp_err_t tilt_start(void);            /**< sensör yoksa hata döner, kart çalışmaya devam eder */
/** Son ivme, mg (kartın eksenlerinde). @return sensör yoksa ya da 200 ms'den eskiyse false */
bool      tilt_read(int16_t mg[3]);
