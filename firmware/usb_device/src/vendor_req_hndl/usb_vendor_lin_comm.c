/**
 * @file
 * @brief vendor device class - LIN communication interface.
 * @internal
 *
 * @copyright (C) 2025 Melexis N.V.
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
 * @details Implementations of the vendor device class for the LIN communication interface.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "tinyusb.h"

#include "sdkconfig.h"
#include "bus_manager.h"
#include "lin_master.h"
#include "lin_tl.h"
#include "lin_err.h"
#include "mlx_err.h"
#include "power_ctrl.h"
#include "usb_vendor_bulk.h"

#include "usb_vendor_lin_comm.h"

static const char *TAG = "usb-vendor-lin";

#define LIN_TL_MAX_DELAY_SEG_MS 50u

static portMUX_TYPE lin_comm_spinlock = portMUX_INITIALIZER_UNLOCKED;
static volatile bool lin_mode_enabled = false;
static volatile bool lin_in_command = false;
static volatile bool lin_stop_pending = false;

typedef enum vendor_request_lin_comm_e {
    /* (MCM_VENDOR_REQUEST_LIN_COMM << 8) + [0x00..0xFF] */
    MCM_LIN_COMM_SEND_WAKEUP = 0x2200,
    MCM_LIN_COMM_HANDLE_MESSAGE = 0x2201,
    MCM_LIN_COMM_LD_SEND_MESSAGE = 0x2202,
    MCM_LIN_COMM_LD_RECEIVE_MESSAGE = 0x2203,
    MCM_LIN_COMM_LD_DIAGNOSTIC = 0x2204,
    /* MCM_BULK_MSG_ERROR_REPORT = 0xFFFF, */
} vendor_request_lin_comm_t;

typedef struct bulk_lin_transfer_message_s {
    uint16_t baudrate;
    uint8_t datalength;
    uint8_t m2s;
    uint8_t enhanced_crc;
    uint8_t frameid;
    uint8_t payload[8];
} bulk_lin_transfer_message_t;

typedef struct bulk_lin_tl_header_s {
    uint16_t baudrate;
    uint16_t delay_seg;
    uint8_t nad;
    uint8_t reserved[3];
} bulk_lin_tl_header_t;

static bool bulk_lin_command_handler(uint16_t command, const uint8_t * data, uint16_t datalen) {
    bool handled = false;
    bool active = false;

    portENTER_CRITICAL(&lin_comm_spinlock);
    if (lin_mode_enabled && !lin_stop_pending) {
        lin_in_command = true;
        active = true;
    }
    portEXIT_CRITICAL(&lin_comm_spinlock);

    if (!active) {
        usb_vendor_bulk_write_error(command,
                                    MLX_FAIL_INTERFACE_NOT_FREE,
                                    mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
        return true;
    }

    switch ((vendor_request_lin_comm_t)command) {
        case MCM_LIN_COMM_SEND_WAKEUP:
            if ((datalen == sizeof(uint16_t)) && (*((const uint16_t*)data) > 0u)) {
                lin_err_t error = linmaster_send_wakeup(*((const uint16_t*)data));
                if (error == LIN_OK) {
                    usb_vendor_bulk_write_response(command, NULL, 0u);
                } else {
                    usb_vendor_bulk_write_error(command, error, lin_err_to_string(error));
                }
            } else {
                usb_vendor_bulk_write_error(command,
                                            MLX_FAIL_INV_DATA_LEN,
                                            mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
            }
            handled = true;
            break;

        case MCM_LIN_COMM_HANDLE_MESSAGE:
        {
            if (datalen >= 6u) {
                const bulk_lin_transfer_message_t * message = (const bulk_lin_transfer_message_t*)data;
                if (message->baudrate == 0u) {
                    usb_vendor_bulk_write_error(command,
                                                MLX_FAIL_INV_DATA_LEN,
                                                mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
                    handled = true;
                } else if (message->m2s != 0u) {
                    /* M2S message */
                    if ((message->datalength > 0u) &&
                        (message->datalength <= sizeof(message->payload)) &&
                        (datalen >= (6u + message->datalength))) {
                        lin_err_t error = linmaster_send_m2s(message->baudrate,
                                                             message->enhanced_crc != 0u,
                                                             message->frameid,
                                                             message->payload,
                                                             message->datalength);

                        if (error == LIN_OK) {
                            usb_vendor_bulk_write_response(command, NULL, 0u);
                        } else {
                            usb_vendor_bulk_write_error(command, error, lin_err_to_string(error));
                        }
                    } else {
                        usb_vendor_bulk_write_error(command,
                                                    MLX_FAIL_INV_DATA_LEN,
                                                    mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
                    }
                    handled = true;
                } else {
                    /* S2M message */
                    if ((message->datalength > 0u) && (message->datalength <= sizeof(message->payload))) {
                        uint8_t *resp = calloc(message->datalength, sizeof(uint8_t));
                        if (resp != NULL) {
                            lin_err_t error = linmaster_send_s2m(message->baudrate,
                                                                 message->enhanced_crc != 0u,
                                                                 message->frameid,
                                                                 resp,
                                                                 message->datalength);

                            if (error == LIN_OK) {
                                /* Report the received message */
                                usb_vendor_bulk_write_response(command, resp, message->datalength);
                            } else {
                                usb_vendor_bulk_write_error(command, error, lin_err_to_string(error));
                            }
                            handled = true;
                            free(resp);
                        }
                    } else {
                        usb_vendor_bulk_write_error(command,
                                                    MLX_FAIL_INV_DATA_LEN,
                                                    mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
                        handled = true;
                    }
                }
            } else {
                usb_vendor_bulk_write_error(command,
                                            MLX_FAIL_INV_DATA_LEN,
                                            mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
                handled = true;
            }
            break;
        }

        case MCM_LIN_COMM_LD_SEND_MESSAGE:
        {
            if (datalen > sizeof(bulk_lin_tl_header_t)) {
                const bulk_lin_tl_header_t * hdr = (const bulk_lin_tl_header_t*)data;
                if ((hdr->baudrate > 0u) && (hdr->delay_seg <= LIN_TL_MAX_DELAY_SEG_MS)) {
                    size_t payload_len = datalen - sizeof(bulk_lin_tl_header_t);
                    lin_err_t error = ld_send_message(hdr->nad,
                                                      &data[sizeof(bulk_lin_tl_header_t)],
                                                      payload_len,
                                                      hdr->baudrate,
                                                      hdr->delay_seg);
                    if (error == LIN_OK) {
                        usb_vendor_bulk_write_response(command, NULL, 0u);
                    } else {
                        usb_vendor_bulk_write_error(command, error, lin_err_to_string(error));
                    }
                } else {
                    usb_vendor_bulk_write_error(command,
                                                MLX_FAIL_INV_DATA_LEN,
                                                mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
                }
            } else {
                usb_vendor_bulk_write_error(command,
                                            MLX_FAIL_INV_DATA_LEN,
                                            mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
            }
            handled = true;
            break;
        }

        case MCM_LIN_COMM_LD_RECEIVE_MESSAGE:
        {
            if (datalen == sizeof(bulk_lin_tl_header_t)) {
                const bulk_lin_tl_header_t * hdr = (const bulk_lin_tl_header_t*)data;
                if ((hdr->baudrate > 0u) && (hdr->delay_seg <= LIN_TL_MAX_DELAY_SEG_MS)) {
                    uint8_t rx_nad = hdr->nad;
                    uint8_t *rx_data = NULL;
                    size_t rx_len = 0u;
                    lin_err_t error = ld_receive_message(&rx_nad,
                                                         &rx_data,
                                                         &rx_len,
                                                         hdr->baudrate,
                                                         hdr->delay_seg);
                    if (error == LIN_OK) {
                        usb_vendor_bulk_write_response(command, rx_data, (uint16_t)rx_len);
                    } else {
                        usb_vendor_bulk_write_error(command, error, lin_err_to_string(error));
                    }
                    free(rx_data);
                } else {
                    usb_vendor_bulk_write_error(command,
                                                MLX_FAIL_INV_DATA_LEN,
                                                mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
                }
            } else {
                usb_vendor_bulk_write_error(command,
                                            MLX_FAIL_INV_DATA_LEN,
                                            mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
            }
            handled = true;
            break;
        }

        case MCM_LIN_COMM_LD_DIAGNOSTIC:
        {
            if (datalen > sizeof(bulk_lin_tl_header_t)) {
                const bulk_lin_tl_header_t * hdr = (const bulk_lin_tl_header_t*)data;
                if ((hdr->baudrate > 0u) && (hdr->delay_seg <= LIN_TL_MAX_DELAY_SEG_MS)) {
                    size_t payload_len = datalen - sizeof(bulk_lin_tl_header_t);
                    lin_err_t error = ld_send_message(hdr->nad,
                                                      &data[sizeof(bulk_lin_tl_header_t)],
                                                      payload_len,
                                                      hdr->baudrate,
                                                      hdr->delay_seg);
                    if (error == LIN_OK) {
                        bool can_receive = false;
                        portENTER_CRITICAL(&lin_comm_spinlock);
                        can_receive = lin_mode_enabled && !lin_stop_pending;
                        portEXIT_CRITICAL(&lin_comm_spinlock);

                        if (can_receive &&
                            busmngr_CheckClaim(USER_USB_VENDOR, MODE_APPLICATION) &&
                            powerctrl_slaveEnabled()) {
                            uint8_t rx_nad = hdr->nad;
                            uint8_t *rx_data = NULL;
                            size_t rx_len = 0u;
                            error = ld_receive_message(&rx_nad,
                                                       &rx_data,
                                                       &rx_len,
                                                       hdr->baudrate,
                                                       hdr->delay_seg);
                            if (error == LIN_OK) {
                                usb_vendor_bulk_write_response(command, rx_data, (uint16_t)rx_len);
                            } else {
                                usb_vendor_bulk_write_error(command, error, lin_err_to_string(error));
                            }
                            free(rx_data);
                        } else {
                            usb_vendor_bulk_write_error(command,
                                                        MLX_FAIL_INTERFACE_NOT_FREE,
                                                        mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
                        }
                    } else {
                        usb_vendor_bulk_write_error(command, error, lin_err_to_string(error));
                    }
                } else {
                    usb_vendor_bulk_write_error(command,
                                                MLX_FAIL_INV_DATA_LEN,
                                                mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
                }
            } else {
                usb_vendor_bulk_write_error(command,
                                            MLX_FAIL_INV_DATA_LEN,
                                            mlxerr_ErrorCodeToName(MLX_FAIL_INV_DATA_LEN));
            }
            handled = true;
            break;
        }

        default:
            break;
    }

    bool do_cleanup = false;
    portENTER_CRITICAL(&lin_comm_spinlock);
    lin_in_command = false;
    if (lin_stop_pending) {
        lin_stop_pending = false;
        do_cleanup = true;
    }
    portEXIT_CRITICAL(&lin_comm_spinlock);

    if (do_cleanup) {
        (void)busmngr_ReleaseInterface(USER_USB_VENDOR, MODE_APPLICATION);
        powerctrl_slaveDisable();
    }

    return handled;
}


bool vendor_handle_class_control_request_lin_comm(uint8_t rhport,
                                                  uint8_t stage,
                                                  tusb_control_request_t const * request,
                                                  uint8_t * buffer) {
    (void)buffer;

    if (request->bmRequestType_bit.direction == TUSB_DIR_OUT) {
        if ((stage == CONTROL_STAGE_SETUP) && (request->wLength == 0)) {
            if (request->wValue == 1) {
                ESP_LOGI(TAG, "enable lin mode");
                if (usb_vendor_bulk_start_command(bulk_lin_command_handler) != ESP_OK) {
                    return false;
                }
                if (busmngr_ClaimInterface(USER_USB_VENDOR, MODE_APPLICATION) != ESP_OK) {
                    (void)usb_vendor_bulk_stop();
                    return false;
                }
                powerctrl_slaveEnable();
                portENTER_CRITICAL(&lin_comm_spinlock);
                lin_mode_enabled = true;
                lin_stop_pending = false;
                portEXIT_CRITICAL(&lin_comm_spinlock);
                return tud_control_xfer(rhport, request, NULL, 0);
            } else {
                ESP_LOGI(TAG, "disable lin mode");
                bool release_now = false;
                portENTER_CRITICAL(&lin_comm_spinlock);
                lin_mode_enabled = false;
                if (lin_in_command) {
                    lin_stop_pending = true;
                } else {
                    lin_stop_pending = false;
                    release_now = true;
                }
                portEXIT_CRITICAL(&lin_comm_spinlock);
                (void)usb_vendor_bulk_stop();
                if (release_now) {
                    (void)busmngr_ReleaseInterface(USER_USB_VENDOR, MODE_APPLICATION);
                    powerctrl_slaveDisable();
                }
                return tud_control_status(rhport, request);
            }
        }
    }

    /* stall unknown request */
    return false;
}

