/**
 * @file
 * @brief vendor device class - LIN bootloader interface.
 * @internal
 *
 * @copyright (C) 2026 Melexis N.V.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @endinternal
 *
 * @ingroup lib_usb_device
 *
 * @details Implementations of the vendor device class for the LIN bootloader interface.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_system.h"

#include "tinyusb.h"

#include "sdkconfig.h"
#include "bus_manager.h"
#include "mlx_err.h"
#include "mlx_loader.h"
#include "usb_vendor_bulk.h"
#include "usb_vendor_hex_transfer.h"

#include "usb_vendor_btl_lin.h"

static const char *TAG = "usb-vendor-btl-lin";

typedef enum vendor_request_bulk_msg_e {
    /* (MCM_VENDOR_REQUEST_BOOTLOADER_LIN << 8) + [0x00..0xFF] */
    LIN_DO_BTL_ACTION = 0x3400,
    LIN_READ_PROJECT_INFO = 0x3401,
    /* MCM_BULK_MSG_ERROR_REPORT = 0xFFFF */
} vendor_request_bulk_msg_t;

typedef struct vendor_btl_lin_request_s {
    uint32_t fast_baudrate;   /**< FAST baudrate to be used during bootloader operations */
    uint16_t lin_baudrate;    /**< LIN baudrate to be used during bootloader operations */
    uint16_t flash_keys[4];   /**< flash protection keys for the chip */
    uint8_t unlock_key_len;   /**< length of unlock key in bytes (0: none, 8: use flash_keys) */
    uint8_t nad;              /**< slave node address */
    uint8_t platform;         /**< target platform (0: auto, 1: mulan2, 2: mulan3, 3: camcu, 4: mlx812xy) */
    uint8_t fast_protocol;    /**< 1: bootloading shall be done using FAST protocol */
    uint8_t memory;           /**< memory type to perform action on (0: NVRAM; 1: flash) */
    uint8_t action;           /**< action type to perform (0: program; 1: verify; 2: verify_crc) */
} vendor_btl_lin_request_t;

typedef struct vendor_btl_lin_info_request_s {
    uint16_t lin_baudrate;    /**< LIN baudrate to be used during bootloader operations */
    uint8_t nad;              /**< slave node address */
    uint8_t reserved;         /**< reserved for alignment */
} vendor_btl_lin_info_request_t;


static bool bulk_btl_lin_command_handler(uint16_t command, const uint8_t * data, uint16_t datalen) {
    bool handled = false;
    mlx_err_t result = MLX_FAIL_COMMAND_UNKNOWN;
    int ldrstat = 0;

    if (busmngr_ClaimInterface(USER_USB_VENDOR, MODE_BOOTLOADER_LIN) == ESP_OK) {
        switch ((vendor_request_bulk_msg_t)command) {
            case LIN_DO_BTL_ACTION:
                if (datalen == sizeof(vendor_btl_lin_request_t)) {
                    const vendor_btl_lin_request_t *req_data = (const vendor_btl_lin_request_t*)data;

                    mlxldr_memory_t memory = MLXLDR_MEM_INVALID;
                    if (req_data->memory == 0u) {
                        memory = MLXLDR_MEM_NVRAM;
                    } else if (req_data->memory == 1u) {
                        memory = MLXLDR_MEM_FLASH;
                    }

                    mlxldr_action_t action = MLXLDR_ACT_INVALID;
                    if (req_data->action == 0u) {
                        action = MLXLDR_ACT_PROGRAM;
                    } else if (req_data->action == 1u) {
                        action = MLXLDR_ACT_VERIFY;
                    } else if (req_data->action == 2u) {
                        action = MLXLDR_ACT_VERIFY_CRC;
                    }

                    size_t key_len = req_data->unlock_key_len;
                    if (key_len > sizeof(req_data->flash_keys)) {
                        key_len = sizeof(req_data->flash_keys);
                    }

                    mlxldr_platform_t platform = MLXLDR_PLTF_AUTO;
                    if (req_data->platform <= (uint8_t)MLXLDR_PLTF_812XY) {
                        platform = (mlxldr_platform_t)req_data->platform;
                    }

                    ldrstat = mlxldr_doAction(req_data->nad,
                                              req_data->lin_baudrate,
                                              req_data->fast_protocol != 0u,
                                              req_data->fast_baudrate,
                                              (const uint8_t *)req_data->flash_keys,
                                              key_len,
                                              platform,
                                              memory,
                                              action,
                                              usb_vendor_hex_transfer_get_container(),
                                              usb_vendor_hex_transfer_get_loader_container());
                    if (ldrstat >= 0) {
                        usb_vendor_bulk_write_response(command, NULL, 0u);
                        handled = true;
                        result = MLX_OK;
                    } else {
                        result = MLX_FAIL_UNKNOWN_ERROR;
                    }
                } else {
                    result = MLX_FAIL_INV_DATA_LEN;
                }
                break;

            case LIN_READ_PROJECT_INFO:
                if ((datalen == sizeof(vendor_btl_lin_info_request_t)) || (datalen == 3u) || (datalen == 0u)) {
                    uint8_t nad = 0x7Fu;
                    uint16_t lin_baudrate = 19200u;

                    if (datalen >= 3u) {
                        const vendor_btl_lin_info_request_t *info_req = (const vendor_btl_lin_info_request_t*)data;
                        nad = info_req->nad;
                        lin_baudrate = info_req->lin_baudrate;
                    }

                    uint16_t project_info[4] = { 0 };
                    ldrstat = mlxldr_readChipInfo(nad, lin_baudrate, project_info, 4u);
                    if (ldrstat >= 0) {
                        usb_vendor_bulk_write_response(command,
                                                       (const uint8_t *)project_info,
                                                       ldrstat * sizeof(uint16_t));
                        handled = true;
                        result = MLX_OK;
                    } else {
                        result = MLX_FAIL_UNKNOWN_ERROR;
                    }
                } else {
                    result = MLX_FAIL_INV_DATA_LEN;
                }
                break;

            default:
                break;
        }
    } else {
        result = MLX_FAIL_INTERFACE_NOT_FREE;
    }

    if (result < MLX_OK) {
        if (ldrstat < 0) {
            char err_msg[128];
            (void)snprintf(err_msg, sizeof(err_msg), "Bootloader error: %s", mlxldr_err_to_string(ldrstat));
            usb_vendor_bulk_write_error(command,
                                        ldrstat,
                                        err_msg);
        } else {
            usb_vendor_bulk_write_error(command,
                                        result,
                                        mlxerr_ErrorCodeToName(result));
        }
        handled = true;
    }

    return handled;
}


bool vendor_handle_class_control_request_btl_lin(uint8_t rhport,
                                                 uint8_t stage,
                                                 tusb_control_request_t const * request,
                                                 uint8_t * buffer) {
    (void)buffer;

    if (request->bmRequestType_bit.direction == TUSB_DIR_OUT) {
        if ((stage == CONTROL_STAGE_SETUP) && (request->wLength == 0)) {
            if (request->wValue == 1) {
                ESP_LOGI(TAG, "request btl lin mode");
                if (usb_vendor_bulk_start_command(bulk_btl_lin_command_handler) != ESP_OK) {
                    return false;
                }
                return tud_control_xfer(rhport, request, NULL, 0);
            } else {
                ESP_LOGI(TAG, "stop btl lin mode");
                (void)usb_vendor_bulk_stop();
                (void)busmngr_ReleaseInterface(USER_USB_VENDOR, MODE_BOOTLOADER_LIN);
                return tud_control_status(rhport, request);
            }
        }
    }

    /* stall unknown request */
    return false;
}
