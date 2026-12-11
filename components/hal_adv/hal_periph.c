#include "hal_adv.h"
#include <string.h>
#include <stdio.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "soc/sens_struct.h"
#include "soc/rtc_io_struct.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"

static const char *TAG = "hal_periph";

/* Provided by hal_adv.c */
extern i2c_master_bus_handle_t hal_adv_get_i2c_bus(void);
extern bool hal_adv_is_qemu(void);
extern adv_display_cfg_t *hal_adv_display_cfg_mut(void);

/* ============================================================================
 * 1. NVS Display Pin & Rotation Persistence
 * ============================================================================ */
void hal_periph_load_display_cfg_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open("adv_disp", NVS_READONLY, &h) != ESP_OK) return;
    adv_display_cfg_t *cfg = hal_adv_display_cfg_mut();
    int32_t v = 0;
    if (nvs_get_i32(h, "cs", &v) == ESP_OK)     cfg->cs_pin = (int)v;
    if (nvs_get_i32(h, "dc", &v) == ESP_OK)     cfg->dc_pin = (int)v;
    if (nvs_get_i32(h, "rst", &v) == ESP_OK)    cfg->rst_pin = (int)v;
    if (nvs_get_i32(h, "bl", &v) == ESP_OK)     cfg->bl_pin = (int)v;
    if (nvs_get_i32(h, "rot", &v) == ESP_OK)    cfg->rotation = (int)(v & 3);
    if (nvs_get_i32(h, "mhz", &v) == ESP_OK && v >= 4 && v <= 60) cfg->spi_mhz = (int)v;
    if (nvs_get_i32(h, "inv", &v) == ESP_OK)    cfg->invert = (v != 0);
    if (nvs_get_i32(h, "ext", &v) == ESP_OK)    cfg->ext_enabled = (v != 0);
    nvs_close(h);
    ESP_LOGI(TAG, "Loaded NVS display cfg: CS=%d DC=%d RST=%d BL=%d rot=%d inv=%d",
             cfg->cs_pin, cfg->dc_pin, cfg->rst_pin, cfg->bl_pin, cfg->rotation, (int)cfg->invert);
}

bool hal_adv_save_display_cfg_nvs(const adv_display_cfg_t *cfg)
{
    if (!cfg) return false;
    nvs_handle_t h;
    if (nvs_open("adv_disp", NVS_READWRITE, &h) != ESP_OK) return false;
    nvs_set_i32(h, "cs",  cfg->cs_pin);
    nvs_set_i32(h, "dc",  cfg->dc_pin);
    nvs_set_i32(h, "rst", cfg->rst_pin);
    nvs_set_i32(h, "bl",  cfg->bl_pin);
    nvs_set_i32(h, "rot", cfg->rotation & 3);
    nvs_set_i32(h, "mhz", cfg->spi_mhz);
    nvs_set_i32(h, "inv", cfg->invert ? 1 : 0);
    nvs_set_i32(h, "ext", cfg->ext_enabled ? 1 : 0);
    esp_err_t err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        *hal_adv_display_cfg_mut() = *cfg;
        return true;
    }
    return false;
}

/* ============================================================================
 * 2. Battery Voltage / Percentage (Cardputer ADV: GPIO10 = ADC1_CHANNEL_9)
 * ============================================================================ */
static bool s_adc_ready = false;

static void init_battery_adc(void)
{
    if (hal_adv_is_qemu()) return;
    /* Configure SAR ADC1_CH9 (12 dB attenuation, RTC controller) */
    SENS.sar_peri_clk_gate_conf.saradc_clk_en = 1;
    SENS.sar_meas1_mux.sar1_dig_force = 0;
    SENS.sar_atten1 = (SENS.sar_atten1 & ~(3u << (9 * 2))) | (3u << (9 * 2));
    s_adc_ready = true;
}

int hal_battery_percent(void)
{
    if (!s_adc_ready || hal_adv_is_qemu()) return -1;
    SENS.sar_meas1_ctrl2.sar1_en_pad_force = 1;
    SENS.sar_meas1_ctrl2.sar1_en_pad = (1u << 9);
    SENS.sar_meas1_ctrl2.meas1_start_force = 1;
    SENS.sar_meas1_ctrl2.meas1_start_sar = 0;
    SENS.sar_meas1_ctrl2.meas1_start_sar = 1;
    int guard = 10000;
    while (!SENS.sar_meas1_ctrl2.meas1_done_sar && --guard > 0) {}
    if (guard <= 0) return -1;
    int raw = (int)SENS.sar_meas1_ctrl2.meas1_data_sar;
    int mv = (raw * 6600) / 4095;
    if (mv <= 3300) return 0;
    if (mv >= 4180) return 100;
    return ((mv - 3300) * 100) / (4180 - 3300);
}

/* ============================================================================
 * 3. BMI270 6-Axis IMU Tilt-Mouse (I2C0, addr 0x69 or 0x68 on Cardputer ADV)
 * ============================================================================ */
static i2c_master_dev_handle_t s_imu_dev = NULL;

static esp_err_t imu_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_imu_dev, buf, 2, 20);
}

static esp_err_t imu_read_regs(uint8_t reg, uint8_t *dst, size_t len)
{
    return i2c_master_transmit_receive(s_imu_dev, &reg, 1, dst, len, 20);
}

static void init_bmi270(void)
{
    i2c_master_bus_handle_t bus = hal_adv_get_i2c_bus();
    if (!bus || hal_adv_is_qemu()) return;

    const uint8_t addrs[2] = { 0x69, 0x68 };
    for (int i = 0; i < 2; i++) {
        i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addrs[i],
            .scl_speed_hz = 400000,
        };
        if (i2c_master_bus_add_device(bus, &cfg, &s_imu_dev) == ESP_OK) {
            uint8_t chip_id = 0;
            if (imu_read_regs(0x00, &chip_id, 1) == ESP_OK && chip_id == 0x24) {
                /* Disable advanced power save & enable accelerometer */
                imu_write_reg(0x7C, 0x00); /* PWR_CONF */
                vTaskDelay(pdMS_TO_TICKS(1));
                imu_write_reg(0x7D, 0x04); /* PWR_CTRL: ACC_EN */
                imu_write_reg(0x40, 0xA8); /* ACC_CONF: 100Hz */
                ESP_LOGI(TAG, "BMI270 IMU detected at 0x%02X (tilt-mouse ready)", addrs[i]);
                return;
            }
            i2c_master_bus_rm_device(s_imu_dev);
            s_imu_dev = NULL;
        }
    }
}

bool hal_imu_available(void) { return s_imu_dev != NULL; }

bool hal_imu_read_tilt(int16_t *out_dx, int16_t *out_dy)
{
    if (!s_imu_dev || !out_dx || !out_dy) return false;
    uint8_t raw[6] = {0};
    if (imu_read_regs(0x0C, raw, 6) != ESP_OK) return false;
    int16_t ax = (int16_t)((uint16_t)raw[0] | ((uint16_t)raw[1] << 8));
    int16_t ay = (int16_t)((uint16_t)raw[2] | ((uint16_t)raw[3] << 8));
    /* Deadzone +/- 1600 (~0.1g), map tilt to cursor delta */
    const int dead = 1600;
    int dx = 0, dy = 0;
    if (ax > dead)       dx =  (ax - dead) / 900;
    else if (ax < -dead) dx =  (ax + dead) / 900;
    if (ay > dead)       dy = -(ay - dead) / 900;
    else if (ay < -dead) dy = -(ay + dead) / 900;
    if (dx > 12) dx = 12; else if (dx < -12) dx = -12;
    if (dy > 12) dy = 12; else if (dy < -12) dy = -12;
    *out_dx = (int16_t)dx;
    *out_dy = (int16_t)dy;
    return (dx != 0 || dy != 0);
}

/* ============================================================================
 * 4. ES8311 Audio Codec (I2C0 0x18) + I2S0 PC Speaker Generator
 *    Cardputer ADV I2S pins: BCLK=41, DOUT=42, WS/LRCLK=43
 * ============================================================================ */
#define ES8311_I2C_ADDR 0x18
#define PIN_I2S_BCLK    41
#define PIN_I2S_DOUT    42
#define PIN_I2S_WS      43
#define AUDIO_SR        22050

static i2c_master_dev_handle_t s_es8311 = NULL;
static i2s_chan_handle_t s_i2s_tx = NULL;
static volatile bool     s_tone_on = false;
static volatile uint32_t s_tone_hz = 0;
static volatile int      s_audio_vol = 70;
static volatile int32_t  s_audio_env = 0;

#define AUDIO_TASK_STACK_WORDS 1024
static StackType_t  s_audio_stack[AUDIO_TASK_STACK_WORDS];
static StaticTask_t s_audio_tcb;

static esp_err_t es8311_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_es8311, buf, 2, 20);
}

static void audio_speaker_task(void *arg)
{
    (void)arg;
    int16_t pcm[128];
    uint32_t phase = 0;
    for (;;) {
        if (!s_tone_on || s_tone_hz < 20 || s_tone_hz > 10000 || !s_i2s_tx) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        uint32_t half_period = AUDIO_SR / (s_tone_hz * 2);
        if (half_period == 0) half_period = 1;
        int32_t target_amp = (s_audio_vol * 48); /* 0..4800 */
        for (int i = 0; i < 128; i++) {
            if (s_audio_env < target_amp) s_audio_env += 64;
            else if (s_audio_env > target_amp) s_audio_env -= 64;
            int16_t s = (int16_t)(((phase / half_period) & 1u) ? s_audio_env : -s_audio_env);
            pcm[i] = s;
            phase++;
        }
        size_t written = 0;
        i2s_channel_write(s_i2s_tx, pcm, sizeof(pcm), &written, pdMS_TO_TICKS(50));
    }
}

static void init_es8311_audio(void)
{
    /* Load saved volume from NVS (default 70%) */
    nvs_handle_t nh;
    if (nvs_open("adv_audio", NVS_READONLY, &nh) == ESP_OK) {
        int32_t v = 70;
        if (nvs_get_i32(nh, "vol", &v) == ESP_OK && v >= 0 && v <= 100) s_audio_vol = (int)v;
        nvs_close(nh);
    }

    i2c_master_bus_handle_t bus = hal_adv_get_i2c_bus();
    if (!bus || hal_adv_is_qemu()) return;

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = ES8311_I2C_ADDR,
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(bus, &dev_cfg, &s_es8311) != ESP_OK) return;

    /* Probe ES8311 and configure slave I2S 16-bit DAC with SCLK as clock source */
    if (es8311_write(0x00, 0x80) != ESP_OK) {
        i2c_master_bus_rm_device(s_es8311);
        s_es8311 = NULL;
        return;
    }
    es8311_write(0x01, 0xBF); /* Clock from BCLK, enable DAC/digital clk */
    es8311_write(0x02, 0x10);
    es8311_write(0x09, 0x0C); /* SDP IN: 16-bit I2S */
    es8311_write(0x0D, 0x01); /* Power up analog */
    es8311_write(0x0E, 0x02); /* Enable analog PGA/DAC */
    es8311_write(0x12, 0x00); /* Power up DAC */
    es8311_write(0x13, 0x10); /* Enable output drive */
    es8311_write(0x32, (uint8_t)((s_audio_vol * 220) / 100)); /* DAC volume */

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    if (i2s_new_channel(&chan_cfg, &s_i2s_tx, NULL) == ESP_OK) {
        i2s_std_config_t std_cfg = {
            .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SR),
            .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
            .gpio_cfg = {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = (gpio_num_t)PIN_I2S_BCLK,
                .ws   = (gpio_num_t)PIN_I2S_WS,
                .dout = (gpio_num_t)PIN_I2S_DOUT,
                .din  = I2S_GPIO_UNUSED,
            },
        };
        if (i2s_channel_init_std_mode(s_i2s_tx, &std_cfg) == ESP_OK &&
            i2s_channel_enable(s_i2s_tx) == ESP_OK) {
            xTaskCreateStaticPinnedToCore(audio_speaker_task, "pc_spk", AUDIO_TASK_STACK_WORDS,
                                          NULL, 3, s_audio_stack, &s_audio_tcb, 0);
            ESP_LOGI(TAG, "ES8311 + I2S0 PC Speaker ready (vol=%d%%)", s_audio_vol);
        }
    }
}

void hal_audio_set_tone(bool enable, uint32_t freq_hz)
{
    s_tone_hz = freq_hz;
    s_tone_on = enable && (freq_hz >= 20 && freq_hz <= 10000);
    if (!s_tone_on) s_audio_env = 0;
}

void hal_audio_set_volume(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    s_audio_vol = pct;
    if (s_es8311) {
        es8311_write(0x32, (uint8_t)((s_audio_vol * 220) / 100));
    }
    nvs_handle_t nh;
    if (nvs_open("adv_audio", NVS_READWRITE, &nh) == ESP_OK) {
        nvs_set_i32(nh, "vol", (int32_t)s_audio_vol);
        nvs_commit(nh);
        nvs_close(nh);
    }
}

int hal_audio_get_volume(void) { return s_audio_vol; }

void hal_periph_init(void)
{
    init_battery_adc();
    init_bmi270();
    init_es8311_audio();
}

#else /* Host simulator stubs */
static int s_sim_vol = 70;
void hal_periph_load_display_cfg_nvs(void) {}
void hal_periph_init(void) {}
bool hal_adv_save_display_cfg_nvs(const adv_display_cfg_t *cfg) { (void)cfg; return true; }
int  hal_battery_percent(void) { return 88; }
bool hal_imu_available(void) { return false; }
bool hal_imu_read_tilt(int16_t *out_dx, int16_t *out_dy) { (void)out_dx; (void)out_dy; return false; }
void hal_audio_set_tone(bool enable, uint32_t freq_hz) { (void)enable; (void)freq_hz; }
void hal_audio_set_volume(int pct) { s_sim_vol = (pct < 0) ? 0 : (pct > 100 ? 100 : pct); }
int  hal_audio_get_volume(void) { return s_sim_vol; }
#endif
