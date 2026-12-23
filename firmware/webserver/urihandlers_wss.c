/**
 * @file
 * @brief Websocket handlers.
 * @internal
 *
 * @copyright (C) 2023-2025 Melexis N.V.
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
 * @details This file contains the implementations of the websocket handlers.
 */
#include <string.h>
#include <fcntl.h>

#include "sdkconfig.h"

#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "bus_manager.h"
#include "device_info.h"
#include "lin_master.h"
#include "lin_tl.h"
#include "mlx_err.h"
#include "mlx_loader.h"
#include "power_ctrl.h"
#include "ppm_bootloader.h"
#include "wifi.h"

#include "webserver.h"

#include "urihandlers_wss.h"

#if !CONFIG_HTTPD_WS_SUPPORT
#error This project cannot be used unless HTTPD_WS_SUPPORT is enabled in esp-http-server component configuration
#endif

static const char *TAG = "wss";

struct async_resp_arg {
    httpd_handle_t hd;
    int fd;
};

typedef struct wss_client_info_s {
    int sockfd;                                 /**< socket fd of the client connection */
    uint8_t *message;                           /**< pointer to buffer where the fragmented message is stored */
    size_t message_len;                         /**< length of the message */
} wss_client_info_t;

wss_client_info_t open_clients[MAX_WWW_CLIENTS];  // todo this should be 2 dimensional including httpd_handle_t

/** wss handler error code enum */
typedef enum wss_error_code_e {
    WSS_ERR_NONE,                               /**< wss handler: task was handled successful */
    WSS_ERR_ENDPOINT_UNKNOWN,                   /**< wss handler: received unknown endpoint */
    WSS_ERR_COMMAND_UNKNOWN,                    /**< wss handler: received unknown command */
    WSS_ERR_ALREADY_SET,                        /**< wss handler: error json already populated */
    WSS_ERR_ITF_NOT_AVAILABLE,                  /**< wss handler: lin interface is not available */
    WSS_ERR_UNKNOWN,                            /**< wss handler: unknown error */
} wss_error_code_t;                             /**< wss handler error code type */

static wss_client_info_t* wss_get_client_connection_info(int sockfd) {
    wss_client_info_t *retval = NULL;
    for (int client = 0; client < MAX_WWW_CLIENTS; client++) {
        if (open_clients[client].sockfd == sockfd) {
            retval = &open_clients[client];
            break;
        }
    }
    return retval;
}

static wss_error_code_t wss_system_handler(const char* function, const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    ESP_LOGI(TAG, "System task received: %s", function);

    if (strcasecmp(function, "wifi") == 0) {
        uint32_t ip;
        uint32_t netmask;
        uint32_t gateway;
        if (wifi_get_ip_info(&ip, &netmask, &gateway) == ESP_OK) {
            cJSON_AddBoolToObject(result, "link_up", true);
            cJSON_AddNumberToObject(result, "ip", ip);
            cJSON_AddNumberToObject(result, "netmask", netmask);
            cJSON_AddNumberToObject(result, "gateway", gateway);
        } else {
            /* interface is not up */
            cJSON_AddBoolToObject(result, "link_up", false);
        }
        retval = WSS_ERR_NONE;
    }

    return retval;
}

#define LIN_TL_MAX_DELAY_SEG_MS 50.0
#define LIN_TL_MAX_PAYLOAD_LEN 4095

static bool wss_json_get_u32_range(const cJSON * const item,
                                   uint32_t min_val,
                                   uint32_t max_val,
                                   uint32_t * out_val) {
    if (!cJSON_IsNumber(item)) {
        return false;
    }
    double val = cJSON_GetNumberValue(item);
    if ((val < (double)min_val) || (val > (double)max_val)) {
        return false;
    }
    uint32_t uval = (uint32_t)val;
    if ((double)uval != val) {
        return false;
    }
    *out_val = uval;
    return true;
}

static wss_error_code_t wss_lin_ifc_wake_up(const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    if (busmngr_ClaimInterface(USER_WIFI, MODE_APPLICATION) == ESP_OK) {
        uint32_t pulse_time = 200u;
        bool valid = true;
        cJSON *pulse_time_json = cJSON_GetObjectItem(params, "pulse_time");
        if (pulse_time_json != NULL) {
            valid = wss_json_get_u32_range(pulse_time_json, 1u, 50000u, &pulse_time);
        }

        if (valid) {
            lin_err_t error = linmaster_send_wakeup(pulse_time);

            if (error == LIN_OK) {
                retval = WSS_ERR_NONE;
            } else {
                cJSON_AddStringToObject(result, "message", lin_err_to_string(error));
                retval = WSS_ERR_ALREADY_SET;
            }
        } else {
            cJSON_AddStringToObject(result, "message", "Corrupted request");
            retval = WSS_ERR_ALREADY_SET;
        }
    } else {
        cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
        retval = WSS_ERR_ALREADY_SET;
    }

    return retval;
}

static wss_error_code_t wss_lin_handle_message_on_bus(const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    if (busmngr_ClaimInterface(USER_WIFI, MODE_APPLICATION) == ESP_OK) {
        cJSON *datalength_json = cJSON_GetObjectItem(params, "datalength");
        cJSON *m2s_json = cJSON_GetObjectItem(params, "m2s");
        cJSON *baudrate_json = cJSON_GetObjectItem(params, "baudrate");
        cJSON *enhanced_crc_json = cJSON_GetObjectItem(params, "enhanced_crc");
        cJSON *frameid_json = cJSON_GetObjectItem(params, "frameid");

        uint32_t datalength_u32 = 0u;
        uint32_t baudrate = 0u;
        uint32_t frameid_u32 = 0u;
        if (wss_json_get_u32_range(datalength_json, 1u, 8u, &datalength_u32) &&
            cJSON_IsBool(m2s_json) &&
            wss_json_get_u32_range(baudrate_json, 1u, 20000u, &baudrate) &&
            cJSON_IsBool(enhanced_crc_json) &&
            wss_json_get_u32_range(frameid_json, 0u, 0x3Fu, &frameid_u32)) {
            size_t datalength = (size_t)datalength_u32;
            bool m2s = cJSON_IsTrue(m2s_json);
            bool enhanced_crc = cJSON_IsTrue(enhanced_crc_json);
            uint8_t frameid = (uint8_t)frameid_u32;

            if (m2s) {
                cJSON *payload_json = cJSON_GetObjectItem(params, "payload");
                if (cJSON_IsArray(payload_json) && ((size_t)cJSON_GetArraySize(payload_json) == datalength)) {
                    uint8_t *payload = calloc(datalength, sizeof(uint8_t));
                    if (payload != NULL) {
                        bool payload_ok = true;
                        for (size_t i = 0u; i < datalength; i++) {
                            uint32_t byte_val = 0u;
                            if (!wss_json_get_u32_range(cJSON_GetArrayItem(payload_json, (int)i), 0u, 255u,
                                                        &byte_val)) {
                                payload_ok = false;
                                break;
                            }
                            payload[i] = (uint8_t)byte_val;
                        }

                        if (payload_ok) {
                            lin_err_t error = linmaster_send_m2s(baudrate,
                                                                 enhanced_crc,
                                                                 frameid,
                                                                 payload,
                                                                 datalength);

                            if (error == LIN_OK) {
                                retval = WSS_ERR_NONE;
                            } else {
                                cJSON_AddStringToObject(result, "message", lin_err_to_string(error));
                                retval = WSS_ERR_ALREADY_SET;
                            }
                        } else {
                            cJSON_AddStringToObject(result, "message", "Corrupted request");
                            retval = WSS_ERR_ALREADY_SET;
                        }
                    } else {
                        cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERNAL));
                        retval = WSS_ERR_ALREADY_SET;
                    }
                    free(payload);
                } else {
                    cJSON_AddStringToObject(result, "message", "Corrupted request");
                    retval = WSS_ERR_ALREADY_SET;
                }
            } else {
                uint8_t *data = calloc(datalength, sizeof(uint8_t));
                if (data != NULL) {
                    lin_err_t error = linmaster_send_s2m(baudrate, enhanced_crc, frameid, data, datalength);

                    if (error == LIN_OK) {
                        /* Copy data into json */
                        cJSON *result_json = cJSON_AddArrayToObject(result, "data");
                        bool json_ok = (result_json != NULL);
                        for (size_t i = 0u; json_ok && (i < datalength); i++) {
                            cJSON *number_json = cJSON_CreateNumber(data[i]);
                            if ((number_json == NULL) || !cJSON_AddItemToArray(result_json, number_json)) {
                                cJSON_Delete(number_json);
                                json_ok = false;
                            }
                        }
                        if (json_ok) {
                            retval = WSS_ERR_NONE;
                        } else {
                            cJSON_DeleteItemFromObject(result, "data");
                            cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERNAL));
                            retval = WSS_ERR_ALREADY_SET;
                        }
                    } else {
                        cJSON_AddStringToObject(result, "message", lin_err_to_string(error));
                        retval = WSS_ERR_ALREADY_SET;
                    }
                } else {
                    cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERNAL));
                    retval = WSS_ERR_ALREADY_SET;
                }
                free(data);
            }
        } else {
            cJSON_AddStringToObject(result, "message", "Corrupted request");
            retval = WSS_ERR_ALREADY_SET;
        }
    } else {
        cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
        retval = WSS_ERR_ALREADY_SET;
    }

    return retval;
}

static wss_error_code_t wss_lin_ld_send_message(const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    if (busmngr_ClaimInterface(USER_WIFI, MODE_APPLICATION) == ESP_OK) {
        cJSON *nad_json = cJSON_GetObjectItem(params, "nad");
        cJSON *baudrate_json = cJSON_GetObjectItem(params, "baudrate");
        cJSON *payload_json = cJSON_GetObjectItem(params, "payload");
        cJSON *delay_seg_json = cJSON_GetObjectItem(params, "delay_seg");

        uint32_t nad = 0u;
        uint32_t baudrate = 0u;
        uint32_t delay_seg = 10u;
        bool valid = wss_json_get_u32_range(nad_json, 0u, 255u, &nad) &&
                     wss_json_get_u32_range(baudrate_json, 1u, 20000u, &baudrate) &&
                     cJSON_IsArray(payload_json) &&
                     (cJSON_GetArraySize(payload_json) > 0) &&
                     (cJSON_GetArraySize(payload_json) <= LIN_TL_MAX_PAYLOAD_LEN);
        if (valid && (delay_seg_json != NULL)) {
            valid = wss_json_get_u32_range(delay_seg_json, 0u, (uint32_t)LIN_TL_MAX_DELAY_SEG_MS, &delay_seg);
        }

        if (valid) {
            size_t data_length = (size_t)cJSON_GetArraySize(payload_json);
            uint8_t *payload = calloc(data_length, sizeof(uint8_t));
            if (payload != NULL) {
                for (size_t i = 0u; i < data_length; i++) {
                    uint32_t byte_val = 0u;
                    if (!wss_json_get_u32_range(cJSON_GetArrayItem(payload_json, (int)i), 0u, 255u, &byte_val)) {
                        valid = false;
                        break;
                    }
                    payload[i] = (uint8_t)byte_val;
                }

                if (valid) {
                    lin_err_t error = ld_send_message((uint8_t)nad, payload, data_length, baudrate, delay_seg);
                    if (error == LIN_OK) {
                        retval = WSS_ERR_NONE;
                    } else {
                        cJSON_AddStringToObject(result, "message", lin_err_to_string(error));
                        retval = WSS_ERR_ALREADY_SET;
                    }
                } else {
                    cJSON_AddStringToObject(result, "message", "Corrupted request");
                    retval = WSS_ERR_ALREADY_SET;
                }
                free(payload);
            } else {
                cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERNAL));
                retval = WSS_ERR_ALREADY_SET;
            }
        } else {
            cJSON_AddStringToObject(result, "message", "Corrupted request");
            retval = WSS_ERR_ALREADY_SET;
        }
    } else {
        cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
        retval = WSS_ERR_ALREADY_SET;
    }

    return retval;
}

static wss_error_code_t wss_lin_ld_receive_message(const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    if (busmngr_ClaimInterface(USER_WIFI, MODE_APPLICATION) == ESP_OK) {
        cJSON *nad_json = cJSON_GetObjectItem(params, "nad");
        cJSON *baudrate_json = cJSON_GetObjectItem(params, "baudrate");
        cJSON *delay_seg_json = cJSON_GetObjectItem(params, "delay_seg");

        uint32_t nad_u32 = 0u;
        uint32_t baudrate = 0u;
        uint32_t delay_seg = 10u;
        bool valid = wss_json_get_u32_range(nad_json, 0u, 255u, &nad_u32) &&
                     wss_json_get_u32_range(baudrate_json, 1u, 20000u, &baudrate);
        if (valid && (delay_seg_json != NULL)) {
            valid = wss_json_get_u32_range(delay_seg_json, 0u, (uint32_t)LIN_TL_MAX_DELAY_SEG_MS, &delay_seg);
        }

        if (valid) {
            uint8_t nad = (uint8_t)nad_u32;
            uint8_t *data = NULL;
            size_t data_length = 0u;
            lin_err_t error = ld_receive_message(&nad, &data, &data_length, baudrate, delay_seg);
            if (error == LIN_OK) {
                cJSON *result_json = cJSON_AddArrayToObject(result, "data");
                bool json_ok = (result_json != NULL);
                for (size_t i = 0u; json_ok && (i < data_length); i++) {
                    cJSON *number_json = cJSON_CreateNumber(data[i]);
                    if ((number_json == NULL) || !cJSON_AddItemToArray(result_json, number_json)) {
                        cJSON_Delete(number_json);
                        json_ok = false;
                    }
                }
                if (json_ok) {
                    retval = WSS_ERR_NONE;
                } else {
                    cJSON_DeleteItemFromObject(result, "data");
                    cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERNAL));
                    retval = WSS_ERR_ALREADY_SET;
                }
            } else {
                cJSON_AddStringToObject(result, "message", lin_err_to_string(error));
                retval = WSS_ERR_ALREADY_SET;
            }
            free(data);
        } else {
            cJSON_AddStringToObject(result, "message", "Corrupted request");
            retval = WSS_ERR_ALREADY_SET;
        }
    } else {
        cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
        retval = WSS_ERR_ALREADY_SET;
    }

    return retval;
}

static wss_error_code_t wss_lin_ld_diagnostic(const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = wss_lin_ld_send_message(params, result);

    if (retval == WSS_ERR_NONE) {
        retval = wss_lin_ld_receive_message(params, result);
    }

    return retval;
}

static wss_error_code_t wss_lin_handler(const char* function, const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    ESP_LOGI(TAG, "LIN task received: %s", function);

    if (strcasecmp(function, "l_ifc_wake_up") == 0) {
        retval = wss_lin_ifc_wake_up(params, result);
    } else if (strcasecmp(function, "handle_message_on_bus") == 0) {
        retval = wss_lin_handle_message_on_bus(params, result);
    } else if (strcasecmp(function, "ld_send_message") == 0) {
        retval = wss_lin_ld_send_message(params, result);
    } else if (strcasecmp(function, "ld_receive_message") == 0) {
        retval = wss_lin_ld_receive_message(params, result);
    } else if (strcasecmp(function, "ld_diagnostic") == 0) {
        retval = wss_lin_ld_diagnostic(params, result);
    }

    return retval;
}

static wss_error_code_t wss_btl_handler(const char* function, const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    ESP_LOGI(TAG, "bootloader task received: %s", function);

    (void)busmngr_ReleaseInterface(USER_WIFI, MODE_APPLICATION);

    if (busmngr_ClaimInterface(USER_WIFI, MODE_BOOTLOADER) == ESP_OK) {
        cJSON *manpow_json = cJSON_GetObjectItem(params, "manpow");
        bool manpow = false;
        if (manpow_json != NULL) {
            manpow = cJSON_IsTrue(manpow_json);
        }

        if (strcasecmp(function, "chip_info") == 0) {
            uint16_t project_id = 0xFFFFu;
            ppm_err_t ppmstat = ppmbtl_readChipInfo(manpow, &project_id);
            if (ppmstat >= PPM_OK) {
                cJSON_AddNumberToObject(result, "project_id", project_id);
                cJSON *proj_info = cJSON_CreateArray();
                cJSON_AddItemToObject(result, "project_info", proj_info);
                retval = WSS_ERR_NONE;
            } else {
                cJSON_AddStringToObject(result, "message", ppm_err_to_string(ppmstat));
                retval = WSS_ERR_ALREADY_SET;
            }
        } else {
            const char *hexfile = cJSON_GetStringValue(cJSON_GetObjectItem(params, "hexfile"));
            const char *memory_str = cJSON_GetStringValue(cJSON_GetObjectItem(params, "memory"));
            cJSON *bitrate_json = cJSON_GetObjectItem(params, "bitrate");
            cJSON *project_json = cJSON_GetObjectItem(params, "project");
            cJSON *flashkeys_json = cJSON_GetObjectItem(params, "flashkeys");

            if ((memory_str != NULL) && (hexfile != NULL)) {
                uint32_t bitrate = 300000u;
                if (bitrate_json != NULL) {
                    bitrate = (uint32_t)cJSON_GetNumberValue(bitrate_json);
                }
                uint16_t project = 0x0000u;
                if (project_json != NULL) {
                    project = (uint16_t)cJSON_GetNumberValue(project_json);
                }
                uint32_t flash_keys[4] = { [0 ... 3] = 0u };
                if (flashkeys_json != NULL) {
                    for (int i = 0; i < cJSON_GetArraySize(flashkeys_json) && i < 4; i++) {
                        cJSON * sub_flashkeys_json = cJSON_GetArrayItem(flashkeys_json, i);
                        flash_keys[i] = (uint32_t)cJSON_GetNumberValue(sub_flashkeys_json);
                    }
                }
                ppm_memory_t memory = PPM_MEM_INVALID;
                if (strcasecmp(memory_str, "flash") == 0) {
                    memory = PPM_MEM_FLASH;
                } else if (strcasecmp(memory_str, "flash_cs") == 0) {
                    memory = PPM_MEM_FLASH_CS;
                } else if ((strcasecmp(memory_str, "nvram") == 0) || (strcasecmp(memory_str, "eeprom") == 0)) {
                    memory = PPM_MEM_NVRAM;
                }
                ppm_action_t action = PPM_ACT_INVALID;
                if (strcasecmp(function, "program") == 0) {
                    action = PPM_ACT_PROGRAM;
                } else if (strcasecmp(function, "verify") == 0) {
                    action = PPM_ACT_VERIFY;
                }

                ihexContainer_t * iHex = intelhex_read(hexfile, strlen(hexfile));
                ppm_err_t ppmstat = ppmbtl_doAction(manpow,
                                                    project != 0x0000,  /* todo pass id */
                                                    bitrate,
                                                    flash_keys,
                                                    memory,
                                                    action,
                                                    iHex);
                intelhex_free(iHex);

                if (ppmstat == PPM_OK) {
                    retval = WSS_ERR_NONE;
                } else {
                    cJSON_AddStringToObject(result, "message", ppm_err_to_string(ppmstat));
                    retval = WSS_ERR_ALREADY_SET;
                }
            } else {
                cJSON_AddStringToObject(result, "message", "Corrupted request");
                retval = WSS_ERR_ALREADY_SET;
            }
        }
    } else {
        cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
        retval = WSS_ERR_ALREADY_SET;
    }

    (void)busmngr_ReleaseInterface(USER_WIFI, MODE_BOOTLOADER);

    return retval;
}

static int wss_hex_nibble(char c) {
    if ((c >= '0') && (c <= '9')) {
        return c - '0';
    }
    if ((c >= 'A') && (c <= 'F')) {
        return c - 'A' + 10;
    }
    if ((c >= 'a') && (c <= 'f')) {
        return c - 'a' + 10;
    }
    return -1;
}

static ihexContainer_t * wss_parse_hex_strict(const char * hex_str) {
    if ((hex_str == NULL) || (hex_str[0] == '\0')) {
        return NULL;
    }

    uint32_t extended_address = 0u;
    ihexContainer_t * first_container = NULL;
    ihexContainer_t * prev_container = NULL;
    const char * p = hex_str;

    while (*p != '\0') {
        while ((*p == '\r') || (*p == '\n') || (*p == ' ') || (*p == '\t')) {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        const char * line_end = p;
        while ((*line_end != '\0') && (*line_end != '\r') && (*line_end != '\n')) {
            line_end++;
        }
        size_t line_len = (size_t)(line_end - p);
        while ((line_len > 0u) && ((p[line_len - 1u] == ' ') || (p[line_len - 1u] == '\t'))) {
            line_len--;
        }

        if ((line_len < 11u) || ((line_len % 2u) == 0u) || (p[0] != ':')) {
            intelhex_free(first_container);
            return NULL;
        }
        for (size_t i = 1u; i < line_len; i++) {
            if (wss_hex_nibble(p[i]) < 0) {
                intelhex_free(first_container);
                return NULL;
            }
        }
        uint8_t byte_count = (uint8_t)((wss_hex_nibble(p[1]) << 4) | wss_hex_nibble(p[2]));
        uint8_t rec_type = (uint8_t)((wss_hex_nibble(p[7]) << 4) | wss_hex_nibble(p[8]));
        if ((size_t)byte_count != (((line_len - 1u) / 2u) - 5u)) {
            intelhex_free(first_container);
            return NULL;
        }
        if ((rec_type > 5u) ||
            ((rec_type == 1u) && (byte_count != 0u)) ||
            (((rec_type == 2u) || (rec_type == 4u)) && (byte_count != 2u)) ||
            (((rec_type == 3u) || (rec_type == 5u)) && (byte_count != 4u))) {
            intelhex_free(first_container);
            return NULL;
        }

        char * line_buf = (char *)malloc(line_len + 1u);
        if (line_buf == NULL) {
            intelhex_free(first_container);
            return NULL;
        }
        memcpy(line_buf, p, line_len);
        line_buf[line_len] = '\0';

        ihexContainer_t * container = NULL;
        bool ok = intelhex_readLine(line_buf, &extended_address, &container);
        free(line_buf);

        if (!ok) {
            intelhex_free(first_container);
            return NULL;
        }
        if (container != NULL) {
            container->prev = prev_container;
            if (prev_container != NULL) {
                prev_container->next = container;
            } else {
                first_container = container;
            }
            prev_container = container;
        }
        p = line_end;
    }

    return first_container;
}

static wss_error_code_t wss_linloader_handler(const char* function, const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    ESP_LOGI(TAG, "LIN bootloader task received: %s", function);

    (void)busmngr_ReleaseInterface(USER_WIFI, MODE_APPLICATION);

    if (busmngr_ClaimInterface(USER_WIFI, MODE_BOOTLOADER_LIN) == ESP_OK) {
        cJSON *hexfile_json = cJSON_GetObjectItem(params, "hexfile");
        cJSON *loader_json = cJSON_GetObjectItem(params, "loader");
        cJSON *memory_json = cJSON_GetObjectItem(params, "memory");
        cJSON *platform_json = cJSON_GetObjectItem(params, "platform");
        cJSON *nad_json = cJSON_GetObjectItem(params, "nad");
        cJSON *linbaud_json = cJSON_GetObjectItem(params, "linbaud");
        cJSON *fastbaud_json = cJSON_GetObjectItem(params, "fastbaud");
        cJSON *nofast_json = cJSON_GetObjectItem(params, "nofast");
        cJSON *flashkeys_json = cJSON_GetObjectItem(params, "flashkeys");

        const char *hexfile = cJSON_GetStringValue(hexfile_json);
        const char *loaderfile = cJSON_GetStringValue(loader_json);
        const char *memory_str = cJSON_GetStringValue(memory_json);
        const char *platform_str = cJSON_GetStringValue(platform_json);

        if ((memory_str != NULL) && (hexfile != NULL)) {
            uint32_t nad_u32 = 0x7Fu;
            uint32_t lin_baudrate_u32 = 19200u;
            uint32_t fast_baudrate = 115200u;
            bool params_valid = true;
            if (nad_json != NULL) {
                params_valid = params_valid && wss_json_get_u32_range(nad_json, 0u, 255u, &nad_u32);
            }
            if (linbaud_json != NULL) {
                params_valid = params_valid && wss_json_get_u32_range(linbaud_json, 1u, 20000u, &lin_baudrate_u32);
            }
            if (fastbaud_json != NULL) {
                params_valid = params_valid && wss_json_get_u32_range(fastbaud_json, 1u, 250000u, &fast_baudrate);
            }
            uint8_t nad = (uint8_t)nad_u32;
            uint16_t lin_baudrate = (uint16_t)lin_baudrate_u32;
            bool fast_protocol = true;
            if (nofast_json != NULL) {
                fast_protocol = !cJSON_IsTrue(nofast_json);
            }

            mlxldr_platform_t platform = MLXLDR_PLTF_AUTO;
            if (platform_str != NULL) {
                if (strcasecmp(platform_str, "mulan2") == 0) {
                    platform = MLXLDR_PLTF_MULAN2;
                } else if (strcasecmp(platform_str, "mulan3") == 0) {
                    platform = MLXLDR_PLTF_MULAN3;
                } else if (strcasecmp(platform_str, "camcu") == 0) {
                    platform = MLXLDR_PLTF_CAMCU;
                } else if (strcasecmp(platform_str, "mlx812xy") == 0) {
                    platform = MLXLDR_PLTF_812XY;
                }
            }

            uint16_t flash_keys[4] = { 0 };
            size_t key_len = 0u;
            if ((flashkeys_json != NULL) && cJSON_IsArray(flashkeys_json) &&
                (cJSON_GetArraySize(flashkeys_json) == 4)) {
                bool has_key = false;
                for (int i = 0; i < 4; i++) {
                    uint32_t key_val = 0u;
                    if (!wss_json_get_u32_range(cJSON_GetArrayItem(flashkeys_json, i), 0u, 0xFFFFu, &key_val)) {
                        params_valid = false;
                        break;
                    }
                    flash_keys[i] = (uint16_t)key_val;
                    if (flash_keys[i] != 0u) {
                        has_key = true;
                    }
                }
                if (has_key) {
                    key_len = sizeof(flash_keys);
                }
            }

            if (!params_valid) {
                cJSON_AddStringToObject(result, "message", "Corrupted request");
                (void)busmngr_ReleaseInterface(USER_WIFI, MODE_BOOTLOADER_LIN);
                return WSS_ERR_ALREADY_SET;
            }

            mlxldr_memory_t memory = MLXLDR_MEM_INVALID;
            if (strcasecmp(memory_str, "flash") == 0) {
                memory = MLXLDR_MEM_FLASH;
            } else if ((strcasecmp(memory_str, "nvram") == 0) || (strcasecmp(memory_str, "eeprom") == 0)) {
                memory = MLXLDR_MEM_NVRAM;
            }

            mlxldr_action_t action = MLXLDR_ACT_INVALID;
            if (strcasecmp(function, "program") == 0) {
                action = MLXLDR_ACT_PROGRAM;
            } else if (strcasecmp(function, "verify") == 0) {
                action = MLXLDR_ACT_VERIFY_CRC;
            } else if (strcasecmp(function, "verify_full") == 0) {
                action = MLXLDR_ACT_VERIFY;
            }

            ihexContainer_t * iHex = wss_parse_hex_strict(hexfile);
            ihexContainer_t * ldrHex = NULL;
            bool ldr_valid = true;
            if ((loaderfile != NULL) && (strlen(loaderfile) > 0u)) {
                ldrHex = wss_parse_hex_strict(loaderfile);
                if (ldrHex == NULL) {
                    ldr_valid = false;
                }
            }
            int ldrstat = ERR_BTL_FILE_NOT_LOADED;
            if ((iHex != NULL) && ldr_valid) {
                ldrstat = mlxldr_doAction(nad,
                                          lin_baudrate,
                                          fast_protocol,
                                          fast_baudrate,
                                          (const uint8_t *)flash_keys,
                                          key_len,
                                          platform,
                                          memory,
                                          action,
                                          iHex,
                                          ldrHex);
            }
            if (ldrHex != NULL) {
                intelhex_free(ldrHex);
            }
            if (iHex != NULL) {
                intelhex_free(iHex);
            }

            if (ldrstat >= 0) {
                retval = WSS_ERR_NONE;
            } else {
                cJSON_AddStringToObject(result, "message", mlxldr_err_to_string(ldrstat));
                retval = WSS_ERR_ALREADY_SET;
            }
        } else {
            cJSON_AddStringToObject(result, "message", "Corrupted request");
            retval = WSS_ERR_ALREADY_SET;
        }
    } else {
        cJSON_AddStringToObject(result, "message", mlxerr_ErrorCodeToName(MLX_FAIL_INTERFACE_NOT_FREE));
        retval = WSS_ERR_ALREADY_SET;
    }

    (void)busmngr_ReleaseInterface(USER_WIFI, MODE_BOOTLOADER_LIN);

    return retval;
}

static wss_error_code_t wss_power_out_handler(const char* function, const cJSON * const params, cJSON * result) {
    wss_error_code_t retval = WSS_ERR_COMMAND_UNKNOWN;

    ESP_LOGI(TAG, "power out task received: %s", function);

    if (strcasecmp(function, "control") == 0) {
        cJSON *enable_json = cJSON_GetObjectItem(params, "switch_enable");
        if (enable_json != NULL) {
            if (cJSON_IsTrue(enable_json)) {
                ESP_LOGI(TAG, "enable slave power");
                powerctrl_slaveEnable();
            } else {
                ESP_LOGI(TAG, "disable slave power");
                powerctrl_slaveDisable();
            }
            retval = WSS_ERR_NONE;
        }
    } else if (strcasecmp(function, "status") == 0) {
        retval = WSS_ERR_NONE;
    }

    if (retval == WSS_ERR_NONE) {
        cJSON *switch_json = cJSON_CreateBool(powerctrl_slaveEnabled());
        cJSON_AddItemToObject(result, "switch_enabled", switch_json);
        cJSON *vsup_json = cJSON_CreateNumber(powerctrl_getSupplyVoltage());
        cJSON_AddItemToObject(result, "supply_voltage", vsup_json);
        cJSON *vbus_json = cJSON_CreateNumber(powerctrl_getBusVoltage());
        cJSON_AddItemToObject(result, "bus_voltage", vbus_json);
        cJSON *curr_json = cJSON_CreateNumber(powerctrl_getOutputCurrent());
        cJSON_AddItemToObject(result, "slave_current", curr_json);
        retval = WSS_ERR_NONE;
    }

    return retval;
}

/** WebSocket Message Handler */
static esp_err_t wss_message_handler(const cJSON * const input, cJSON * output) {
    esp_err_t retval = ESP_FAIL;

    cJSON *ping = cJSON_GetObjectItem(input, "__ping__");
    cJSON *type = cJSON_GetObjectItem(input, "type");
    cJSON *payload = cJSON_GetObjectItem(input, "payload");
    if ((ping != NULL) && cJSON_IsTrue(ping)) {
        cJSON_AddBoolToObject(output, "__pong__", true);
        retval = ESP_OK;
    } else if ((type != NULL) && (strcasecmp(type->valuestring, "info") == 0)) {
        cJSON *result = cJSON_CreateObject();
        cJSON_AddNumberToObject(result, "api_rev", 2);
        cJSON_AddStringToObject(result, "model", devinfo_deviceDescription());
        cJSON_AddStringToObject(result, "firmware_version", devinfo_firmwareVersion());
        cJSON_AddStringToObject(output, "type", "ack");
        cJSON_AddItemToObject(output, "payload", result);
        retval = ESP_OK;
    } else if ((type != NULL) && (strcasecmp(type->valuestring, "command") == 0) && (payload != NULL)) {
        cJSON *result = cJSON_CreateObject();
        cJSON_AddItemToObject(output, "payload", result);

        cJSON *endpoint = cJSON_GetObjectItem(payload, "endpoint");
        cJSON *command = cJSON_GetObjectItem(payload, "command");
        cJSON *params = cJSON_GetObjectItem(payload, "params");
        if ((endpoint != NULL) && (command != NULL)) {
            wss_error_code_t wss_err = WSS_ERR_ENDPOINT_UNKNOWN;

            if (strcasecmp(endpoint->valuestring, "system") == 0) {
                wss_err = wss_system_handler(command->valuestring, params, result);
            } else if (strcasecmp(endpoint->valuestring, "lin") == 0) {
                wss_err = wss_lin_handler(command->valuestring, params, result);
            } else if (strcasecmp(endpoint->valuestring, "bootloader") == 0) {
                wss_err = wss_btl_handler(command->valuestring, params, result);
            } else if (strcasecmp(endpoint->valuestring, "linloader") == 0) {
                wss_err = wss_linloader_handler(command->valuestring, params, result);
            } else if (strcasecmp(endpoint->valuestring, "power_out") == 0) {
                wss_err = wss_power_out_handler(command->valuestring, params, result);
            }

            if (wss_err == WSS_ERR_NONE) {
                cJSON_AddStringToObject(output, "type", "ack");
            } else if (wss_err == WSS_ERR_ENDPOINT_UNKNOWN) {
                cJSON_AddStringToObject(output, "type", "error");
                cJSON_AddStringToObject(result, "message", "Endpoint unknown");
            } else if (wss_err == WSS_ERR_COMMAND_UNKNOWN) {
                cJSON_AddStringToObject(output, "type", "error");
                cJSON_AddStringToObject(result, "message", "Command unknown");
            } else if (wss_err == WSS_ERR_ALREADY_SET) {
                cJSON_AddStringToObject(output, "type", "error");
            } else {
                cJSON_AddStringToObject(output, "type", "error");
                cJSON_AddStringToObject(result, "message", "Error unknown");
            }
            retval = ESP_OK;
        } else {
            cJSON_AddStringToObject(output, "type", "error");
            cJSON_AddStringToObject(result, "message", "Protocol unknown");
            retval = ESP_OK;
        }
    } else {
        /* build error response */
        cJSON *result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "message", "Corrupted request");
        cJSON_AddStringToObject(output, "type", "error");
        cJSON_AddItemToObject(output, "payload", result);
        retval = ESP_OK;
    }

    return retval;
}

static esp_err_t wss_handler(httpd_req_t *req) {
    if (req->method == HTTP_GET) {
        int sockfd = httpd_req_to_sockfd(req);
        ESP_LOGI(TAG, "handshake done, new ws client connected %d", sockfd);
        wss_client_info_t *client_info = wss_get_client_connection_info(sockfd);
        if (client_info == NULL) {
            client_info = wss_get_client_connection_info(0);
        }
        if (client_info != NULL) {
            client_info->sockfd = sockfd;
            if (client_info->message != NULL) {
                free(client_info->message);
            }
            client_info->message = NULL;
            client_info->message_len = 0;
        }
        return ESP_OK;
    }
    httpd_ws_frame_t ws_pkt;
    uint8_t *buf = NULL;
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));

    /* First receive the full ws message */
    /* Set max_len = 0 to get the frame len */
    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "httpd_ws_recv_frame failed to get frame len with %d", ret);
        return ret;
    }

    ESP_LOGI(TAG, "frame len is %d", ws_pkt.len);
    if (ws_pkt.len) {
        /* ws_pkt.len + 1 is for NULL termination as we are expecting a string */
        buf = calloc(ws_pkt.len + 1, sizeof(uint8_t));
        if (buf == NULL) {
            ESP_LOGE(TAG, "failed to calloc memory for buf");
            return ESP_ERR_NO_MEM;
        }
        ws_pkt.payload = buf;

        /* Set max_len = ws_pkt.len to get the frame payload */
        ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "httpd_ws_recv_frame failed with %d", ret);
            free(buf);
            return ret;
        }
    }

    if ((ws_pkt.type == HTTPD_WS_TYPE_TEXT) || (ws_pkt.type == HTTPD_WS_TYPE_CONTINUE)) {
        ESP_LOGD(TAG, "ws frame received for client %d", httpd_req_to_sockfd(req));

        wss_client_info_t *client_info = wss_get_client_connection_info(httpd_req_to_sockfd(req));
        if (client_info == NULL) {
            ESP_LOGE(TAG, "client %d is unknown", httpd_req_to_sockfd(req));
            free(buf);
            return ESP_FAIL;
        }

        if (ws_pkt.type == HTTPD_WS_TYPE_TEXT) {
            if (client_info->message != NULL) {
                /* drop whatever we buffered as this is a new frame */
                free(client_info->message);
                client_info->message_len = 0;
            }
            client_info->message = buf;
            client_info->message_len = ws_pkt.len + 1;
        } else {
            if ((client_info->message == NULL) || (client_info->message_len == 0)) {
                free(buf);
                return ESP_FAIL;
            }
            /* extend buffered frame with extra content */
            uint8_t *new_msg = realloc(client_info->message,
                                       client_info->message_len + ws_pkt.len);
            if (new_msg == NULL) {
                free(client_info->message);
                client_info->message = NULL;
                client_info->message_len = 0;
                free(buf);
                return ESP_ERR_NO_MEM;
            }
            client_info->message = new_msg;
            if (buf != NULL) {
                memcpy(&client_info->message[client_info->message_len - 1], buf, ws_pkt.len + 1);
            }
            client_info->message_len += ws_pkt.len;
            free(buf);
        }
        ESP_LOGD(TAG, "ws buffered message len now is %d", client_info->message_len - 1);

        if (ws_pkt.final) {
            /* handle fully received websocket message */
            ESP_LOGI(TAG, "ws message received: %.100s", client_info->message);
            cJSON *root = cJSON_Parse((const char *)client_info->message);
            if (root) {
                cJSON *response = cJSON_CreateObject();
                cJSON *id = cJSON_GetObjectItem(root, "id");
                if (id != NULL) {
                    cJSON_AddStringToObject(response, "id", id->valuestring);
                }
                if (wss_message_handler(root, response) == ESP_OK) {
                    /* TODO handling should be moved to another thread so that ping pong can continue
                     * and STR `this.state.isBootloading` commit can be reverted */
                    char *json_resp = NULL;
                    json_resp = cJSON_PrintUnformatted(response);
                    if (json_resp != NULL) {
                        ws_pkt.payload = (uint8_t*)json_resp;
                        ws_pkt.len = strlen(json_resp);
                        ws_pkt.type = HTTPD_WS_TYPE_TEXT;
                        ESP_LOGI(TAG, "ws message response: %.100s", ws_pkt.payload);

                        ret = httpd_ws_send_frame(req, &ws_pkt);
                        if (ret != ESP_OK) {
                            ESP_LOGE(TAG, "httpd_ws_send_frame failed with %d", ret);
                        }
                        ESP_LOGI(TAG, "wss_handler: httpd_handle_t=%p, sockfd=%d, client_info:%d", req->handle,
                                 httpd_req_to_sockfd(req), httpd_ws_get_fd_info(req->handle, httpd_req_to_sockfd(req)));
                    }
                    cJSON_free(json_resp);
                }
                cJSON_Delete(response);
            }
            cJSON_Delete(root);
            free(client_info->message);
            client_info->message = NULL;
            client_info->message_len = 0;
        }
        return ret;
    }
    free(buf);
    return ESP_OK;
}

/** Custom session closing callback.
 *
 * Called when a session is deleted, before freeing user and transport contexts and
 * before closing the socket. This is a place for custom de-init code common to all sockets.
 *
 * The server will only close the socket if no custom session closing callback is set. If a
 * custom callback is used, close(sockfd) should be called in here for most cases.
 *
 * Set the user or transport context to NULL if it was freed here, so the server does not try
 * to free it again.
 *
 * This function is run for all terminated sessions, including sessions where the socket was
 * closed by the network stack - that is, the file descriptor may not be valid anymore.
 *
 * @param[in]  hd  handle to the http(s) server with which the websocket works.
 * @param[in]  sockfd  file descriptor of the socket
 */
static void wss_close_fd(httpd_handle_t hd, int sockfd) {
    (void)hd;

    /* keep track of connected clients */
    wss_client_info_t *client_info = wss_get_client_connection_info(sockfd);
    if (client_info != NULL) {
        ESP_LOGI(TAG, "ws client disconnected %d", sockfd);
        client_info->sockfd = 0;
        if (client_info->message != NULL) {
            free(client_info->message);
        }
        client_info->message = NULL;
        client_info->message_len = 0;

        /* release lin interface if no other ws client is connected */
        bool any_ws_client = false;
        for (int client = 0; client < MAX_WWW_CLIENTS; client++) {
            if (open_clients[client].sockfd != 0) {
                any_ws_client = true;
                break;
            }
        }
        if (!any_ws_client) {
            (void)busmngr_ReleaseInterface(USER_WIFI, MODE_APPLICATION);
        }
    }

    close(sockfd);
}

esp_err_t wss_init(httpd_config_t *httpd) {
    memset(open_clients, 0, sizeof(open_clients));

    httpd->close_fn = wss_close_fd;

    return ESP_OK;
}

esp_err_t wss_register_uri(httpd_handle_t server, void *user_ctx) {
    (void)user_ctx;
    httpd_uri_t wss_uri = {
        .uri = "/ws/v1/?",
        .method = HTTP_GET,
        .handler = wss_handler,
        .user_ctx = NULL,
        .is_websocket = true,
        .handle_ws_control_frames = false
    };
    return httpd_register_uri_handler(server, &wss_uri);
}

esp_err_t wss_start(httpd_handle_t server) {
    return ESP_OK;
}

esp_err_t wss_stop(httpd_handle_t server) {
    return ESP_OK;
}
