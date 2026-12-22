/**
 * @file
 * @brief The power control module for VN7040ASTR switch.
 * @internal
 *
 * @copyright (C) 2025 Melexis N.V.
 *
 * Melexis N.V. is supplying this code for use with Melexis N.V. processor based microcontrollers only.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS".  NO WARRANTIES, WHETHER EXPRESS, IMPLIED OR STATUTORY,
 * INCLUDING, BUT NOT LIMITED TO, IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE APPLY TO THIS SOFTWARE.  MELEXIS N.V. SHALL NOT IN ANY CIRCUMSTANCES,
 * BE LIABLE FOR SPECIAL, INCIDENTAL, OR CONSEQUENTIAL DAMAGES, FOR ANY REASON WHATSOEVER.
 *
 * @endinternal
 *
 * @ingroup application
 *
 * @details This file contains the implementations of the power control module for VN7040ASTR switch.
 */
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "sdkconfig.h"

#include "power_ctrl.h"

static const char *TAG = "slpwr";

#if (CONFIG_SLAVE_POWER_SENSE != 4)
#error "slave power adc channel is wrong"
#endif

adc_oneshot_unit_handle_t adc1_handle = NULL;
adc_oneshot_unit_handle_t adc2_handle = NULL;
static portMUX_TYPE slpwr_spinlock = portMUX_INITIALIZER_UNLOCKED;

/** SLAVE_CUR adc channel (GPIO4=ADC1_3) */
#define ADC_CHANNEL_CUR_SENSE ADC_CHANNEL_3

/** MEAS_VS adc channel (GPIO18=ADC2_7) */
#define ADC_CHANNEL_VSUPPLY ADC_CHANNEL_7

/** MEAS_VOUT adc channel (GPIO17=ADC2_6) */
#define ADC_CHANNEL_VBUS ADC_CHANNEL_6

void powerctrl_init(void) {
    gpio_reset_pin((gpio_num_t)CONFIG_SLAVE_POWER_CTRL);
    gpio_set_level((gpio_num_t)CONFIG_SLAVE_POWER_CTRL, 0u);
    gpio_set_direction((gpio_num_t)CONFIG_SLAVE_POWER_CTRL, GPIO_MODE_INPUT_OUTPUT);

    adc_oneshot_unit_init_cfg_t init_adc1 = {
        .unit_id = ADC_UNIT_1,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_adc1, &adc1_handle));

    adc_oneshot_unit_init_cfg_t init_adc2 = {
        .unit_id = ADC_UNIT_2,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_adc2, &adc2_handle));

    adc_oneshot_chan_cfg_t config = {
        .bitwidth = ADC_BITWIDTH_12,
        .atten = ADC_ATTEN_DB_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, ADC_CHANNEL_CUR_SENSE, &config));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc2_handle, ADC_CHANNEL_VSUPPLY, &config));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc2_handle, ADC_CHANNEL_VBUS, &config));
}

void powerctrl_slaveEnable(void) {
    if (powerctrl_slaveEnabled()) {
        return;
    }

    int32_t vsup = powerctrl_getSupplyVoltage();
    int32_t vbus = powerctrl_getBusVoltage();
    int32_t max_dv = 0;
    uint32_t max_ton = 0u;
    int steps_run = 0;

    if ((vsup > 3000) && (vbus < (vsup - 500))) {
        uint32_t ton_us = 16u;
        for (int step = 0; step < 30; step++) {
            steps_run = step + 1;
            int32_t vbus_prev = vbus;

            for (int p = 0; p < 5; p++) {
                portENTER_CRITICAL(&slpwr_spinlock);
                gpio_set_level((gpio_num_t)CONFIG_SLAVE_POWER_CTRL, 1u);
                esp_rom_delay_us(ton_us);
                gpio_set_level((gpio_num_t)CONFIG_SLAVE_POWER_CTRL, 0u);
                portEXIT_CRITICAL(&slpwr_spinlock);

                esp_rom_delay_us(200u);
            }

            vbus = powerctrl_getBusVoltage();
            if (ton_us > max_ton) {
                max_ton = ton_us;
            }

            int32_t dv = vbus - vbus_prev;
            if (dv > max_dv) {
                max_dv = dv;
            }

            if (vbus >= (vsup - 500)) {
                break;
            }

            if (dv < 300) {
                if (ton_us < 32u) {
                    ton_us += 1u;
                }
            } else if (dv > 900) {
                if (ton_us > 12u) {
                    ton_us -= 2u;
                }
            } else if (dv > 600) {
                if (ton_us > 12u) {
                    ton_us -= 1u;
                }
            }
        }
    }

    gpio_set_level((gpio_num_t)CONFIG_SLAVE_POWER_CTRL, 1u);
    ESP_LOGD(TAG, "slaveEnable done: steps=%d max_ton=%u max_dv=%d vbus=%d",
             steps_run, (unsigned)max_ton, (int)max_dv, (int)powerctrl_getBusVoltage());
}

void powerctrl_slaveDisable(void) {
    gpio_set_level((gpio_num_t)CONFIG_SLAVE_POWER_CTRL, 0u);
}

bool powerctrl_slaveEnabled(void) {
    return gpio_get_level((gpio_num_t)CONFIG_SLAVE_POWER_CTRL) == 1u;
}

int32_t powerctrl_getOutputCurrent(void) {
    int32_t voltage = -1;
    int adc_raw;
    if (adc_oneshot_read(adc1_handle, ADC_CHANNEL_CUR_SENSE, &adc_raw) == ESP_OK) {
        voltage = adc_raw * 3100 / 4095;   /* TODO use eFuse calibrations */
        voltage = (int32_t)(((int64_t)voltage * (160 + 430)) / 430);
    }
    return voltage;
}

int32_t powerctrl_getSupplyVoltage(void) {
    int32_t voltage = -1;
    int adc_raw;
    if (adc_oneshot_read(adc2_handle, ADC_CHANNEL_VSUPPLY, &adc_raw) == ESP_OK) {
        voltage = adc_raw * 3100 / 4095;   /* TODO use eFuse calibrations */
        voltage = (int32_t)(((int64_t)voltage * (9090 + 1000)) / 1000);
    }
    return voltage;
}

int32_t powerctrl_getBusVoltage(void) {
    int32_t voltage = -1;
    int adc_raw;
    if (adc_oneshot_read(adc2_handle, ADC_CHANNEL_VBUS, &adc_raw) == ESP_OK) {
        voltage = adc_raw * 3100 / 4095;   /* TODO use eFuse calibrations */
        voltage = (int32_t)(((int64_t)voltage * (9090 + 1000)) / 1000);
    }
    return voltage;
}

void ppmbtl_chipPower(bool enable) {
    if (enable) {
        powerctrl_slaveEnable();
    } else {
        powerctrl_slaveDisable();
    }
}

bool ppmbtl_chipPowered(void) {
    return powerctrl_slaveEnabled();
}

int32_t ppmbtl_getVSupply(void) {
    return powerctrl_getSupplyVoltage();
}

int32_t ppmbtl_getVChip(void) {
    return powerctrl_getBusVoltage();
}

void mlxldr_chipPower(bool enable) {
    if (enable) {
        if (!powerctrl_slaveEnabled()) {
            int32_t vbus_prev = powerctrl_getBusVoltage();
            for (int i = 0; (i < 40) && (vbus_prev >= 650); i++) {
                vTaskDelay(pdMS_TO_TICKS(25));
                int32_t vbus_now = powerctrl_getBusVoltage();
                if (vbus_now >= (vbus_prev - 50)) {
                    break;
                }
                vbus_prev = vbus_now;
            }
        }
        powerctrl_slaveEnable();
    } else {
        powerctrl_slaveDisable();
    }
}

bool mlxldr_chipPowered(void) {
    return powerctrl_slaveEnabled();
}

int32_t mlxldr_getVSupply(void) {
    return powerctrl_getSupplyVoltage();
}
