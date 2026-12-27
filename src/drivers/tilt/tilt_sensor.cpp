/** @file tilt_sensor.cpp  (bkz. header) */
#include "tilt_sensor.h"
#include "../../core/os_config.h"

#if TILT_SENSOR

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <esp_rom_sys.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

static const char* TAG = "tilt";
#define REG_ACCEL_X1      0x0B
#define REG_PWR_MGMT0     0x1F
#define REG_ACCEL_CONFIG0 0x21
#define REG_WHO_AM_I      0x75
#define WHO_AM_I_VAL      0x67

static i2c_master_dev_handle_t s_dev = NULL;
static portMUX_TYPE     s_mux = portMUX_INITIALIZER_UNLOCKED;
static int16_t          s_mg[3];
static int64_t          s_us = 0;

static esp_err_t yaz(uint8_t r, uint8_t v) { uint8_t b[2] = { r, v }; return i2c_master_transmit(s_dev, b, 2, 20); }
static esp_err_t oku(uint8_t r, uint8_t* b, size_t n) { return i2c_master_transmit_receive(s_dev, &r, 1, b, n, 20); }

static void tilt_task(void*)
{
    TickType_t son = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&son, pdMS_TO_TICKS(20));
        uint8_t b[6];
        if (oku(REG_ACCEL_X1, b, 6) != ESP_OK) { vTaskDelay(pdMS_TO_TICKS(500)); son = xTaskGetTickCount(); continue; }
        int16_t mg[3];
        for (int i = 0; i < 3; i++) mg[i] = (int16_t)((int32_t)(int16_t)(b[2*i] << 8 | b[2*i + 1]) * 1000 / 16384);   /* ±2 g */
        portENTER_CRITICAL(&s_mux);
        memcpy(s_mg, mg, sizeof(mg)); s_us = esp_timer_get_time();
        portEXIT_CRITICAL(&s_mux);
    }
}

/* ── Sensör beslemesi (AXP2101) ────────────────────────────────────────────── */
#define PMIC_ADDR   0x34
#define PMIC_ID     0x03      /* 0x4A ya da 0x47 (lineer sürüm) */
#define PMIC_LDO    0x90      /* bit0 ALDO1, bit3 ALDO4 */
#define PMIC_ALDO1  0x92      /* I2C pull-up rayı */
#define PMIC_ALDO4  0x95      /* sensör VDDIO */
#define V3V3        0x1C
static const gpio_num_t SDA = (gpio_num_t)PIN_TILT_SDA, SCL = (gpio_num_t)PIN_TILT_SCL;

static void kor_bit(int v)
{
    gpio_set_level(SDA, v); esp_rom_delay_us(100);
    gpio_set_level(SCL, 1); esp_rom_delay_us(200);
    gpio_set_level(SCL, 0); esp_rom_delay_us(100);
}

static void kor_bayt(uint8_t b)
{
    for (int i = 7; i >= 0; i--) kor_bit((b >> i) & 1);
    gpio_set_direction(SDA, GPIO_MODE_INPUT); gpio_set_pull_mode(SDA, GPIO_PULLUP_ONLY);   /* ACK yuvası: çekişme yok */
    esp_rom_delay_us(100);
    gpio_set_level(SCL, 1); esp_rom_delay_us(200);
    gpio_set_level(SCL, 0); esp_rom_delay_us(50);
    gpio_set_direction(SDA, GPIO_MODE_OUTPUT); gpio_set_level(SDA, 1); esp_rom_delay_us(50);
}

static void kor_yaz(uint8_t reg, uint8_t v)
{
    gpio_set_level(SDA, 0); esp_rom_delay_us(200); gpio_set_level(SCL, 0); esp_rom_delay_us(100);
    kor_bayt(PMIC_ADDR << 1); kor_bayt(reg); kor_bayt(v);
    gpio_set_level(SDA, 0); esp_rom_delay_us(100); gpio_set_level(SCL, 1); esp_rom_delay_us(200);
    gpio_set_level(SDA, 1); esp_rom_delay_us(2000);
}

/* Sürüş gücü CAP_0 (~5 mA): daha yükseği beslemesiz çiplerin pinlerine zarar verdi, yükseltme. */
static void kor_besleme_ac(void)
{
    gpio_reset_pin(SDA); gpio_reset_pin(SCL);
    gpio_set_direction(SDA, GPIO_MODE_OUTPUT); gpio_set_drive_capability(SDA, GPIO_DRIVE_CAP_0);
    gpio_set_direction(SCL, GPIO_MODE_OUTPUT); gpio_set_drive_capability(SCL, GPIO_DRIVE_CAP_0);
    gpio_set_level(SDA, 1); gpio_set_level(SCL, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
    for (int i = 0; i < 9; i++) { gpio_set_level(SCL, 0); esp_rom_delay_us(100); gpio_set_level(SCL, 1); esp_rom_delay_us(100); }
    gpio_set_level(SDA, 0); esp_rom_delay_us(100); gpio_set_level(SDA, 1); esp_rom_delay_us(500);
    kor_yaz(PMIC_ALDO1, V3V3);
    kor_yaz(PMIC_LDO, 0xFF);
    gpio_reset_pin(SDA); gpio_reset_pin(SCL);
    vTaskDelay(pdMS_TO_TICKS(300));
}

static esp_err_t hat_kur(i2c_master_bus_handle_t* bus, i2c_master_dev_handle_t* pmic)
{
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_1; bc.sda_io_num = SDA; bc.scl_io_num = SCL;
    bc.clk_source = I2C_CLK_SRC_DEFAULT; bc.glitch_ignore_cnt = 7; bc.flags.enable_internal_pullup = true;
    esp_err_t e = i2c_new_master_bus(&bc, bus);
    if (e != ESP_OK) return e;
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7; dc.device_address = PMIC_ADDR; dc.scl_speed_hz = 100000;
    e = i2c_master_bus_add_device(*bus, &dc, pmic);
    if (e != ESP_OK) i2c_del_master_bus(*bus);
    return e;
}

static esp_err_t pmic_oku(i2c_master_dev_handle_t d, uint8_t r, uint8_t* v) { return i2c_master_transmit_receive(d, &r, 1, v, 1, 50); }
static esp_err_t pmic_yaz(i2c_master_dev_handle_t d, uint8_t r, uint8_t v) { uint8_t b[2] = { r, v }; return i2c_master_transmit(d, b, 2, 50); }

/* Hattı kurar, sensörün rayını 3,3 V'ta açar. Dönen hat kullanıma hazırdır. */
static esp_err_t besle(i2c_master_bus_handle_t* bus)
{
    i2c_master_dev_handle_t pmic;
    uint8_t id = 0, ldo = 0;
    for (int d = 0; d <= 8; d++) {
        if (d) kor_besleme_ac();
        esp_err_t e = hat_kur(bus, &pmic);
        if (e != ESP_OK) return e;
        if (pmic_oku(pmic, PMIC_ID, &id) == ESP_OK && (id == 0x4A || id == 0x47)) {
            if (d) ESP_LOGW(TAG, "sensör beslemesi kapalıydı, %d. denemede açıldı", d);
            /* Sıra önemli: VDDIO, hattın 3,3 V'luk pull-up rayından ÖNCE. */
            e = pmic_yaz(pmic, PMIC_ALDO4, V3V3);
            if (e == ESP_OK) e = pmic_oku(pmic, PMIC_LDO, &ldo);
            if (e == ESP_OK) e = pmic_yaz(pmic, PMIC_LDO, ldo | 1 << 3);
            vTaskDelay(pdMS_TO_TICKS(5));
            if (e == ESP_OK) e = pmic_yaz(pmic, PMIC_ALDO1, V3V3);
            if (e == ESP_OK) e = pmic_yaz(pmic, PMIC_LDO, ldo | 1 << 3 | 1);
            vTaskDelay(pdMS_TO_TICKS(50));
            i2c_master_bus_rm_device(pmic);
            if (e != ESP_OK) i2c_del_master_bus(*bus);
            return e;
        }
        i2c_master_bus_rm_device(pmic);
        i2c_del_master_bus(*bus);
    }
    ESP_LOGW(TAG, "güç yongası cevap vermiyor (kimlik 0x%02X)", id);
    return ESP_ERR_TIMEOUT;
}

esp_err_t tilt_start(void)
{
    if (s_dev) return ESP_OK;
    i2c_master_bus_handle_t bus;
    esp_err_t e = besle(&bus);
    if (e != ESP_OK) { ESP_LOGW(TAG, "ivme sensörü beslenemedi (%s) — eğim ölçülemez", esp_err_to_name(e)); return e; }
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7; dc.device_address = 0x68; dc.scl_speed_hz = 400000;
    if ((e = i2c_master_bus_add_device(bus, &dc, &s_dev)) != ESP_OK) { i2c_del_master_bus(bus); return e; }

    uint8_t w = 0;
    e = oku(REG_WHO_AM_I, &w, 1);
    if (e == ESP_OK && w != WHO_AM_I_VAL) e = ESP_ERR_NOT_FOUND;
    if (e == ESP_OK) e = yaz(REG_ACCEL_CONFIG0, 0x69);      /* ±2 g, 100 Hz */
    if (e == ESP_OK) e = yaz(REG_PWR_MGMT0, 0x03);          /* ivme düşük gürültü, jiroskop kapalı */
    if (e == ESP_OK && xTaskCreatePinnedToCore(tilt_task, "tilt", 3072, NULL, 3, NULL, NET_TASK_CORE) != pdPASS) e = ESP_FAIL;
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "ivme sensörü yok (%s, kimlik 0x%02X) — eğim ölçülemez", esp_err_to_name(e), w);
        i2c_master_bus_rm_device(s_dev); i2c_del_master_bus(bus); s_dev = NULL;
        return e;
    }
    ESP_LOGI(TAG, "init OK (ICM-42670, ±2 g, 50 Hz)");
    return ESP_OK;
}

bool tilt_read(int16_t mg[3])
{
    portENTER_CRITICAL(&s_mux);
    int64_t us = s_us; memcpy(mg, s_mg, sizeof(s_mg));
    portEXIT_CRITICAL(&s_mux);
    return us && esp_timer_get_time() - us < 200000;
}

#else
esp_err_t tilt_start(void)     { return ESP_ERR_NOT_SUPPORTED; }
bool      tilt_read(int16_t*)  { return false; }
#endif
