/**
 * @file
 * @brief The Melexis error module.
 * @internal
 *
 * @copyright (C) 2024-2025 Melexis N.V.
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
 * @details This file contains the implementations of the Melexis error module.
 */
#include <string.h>

#include "mlx_err.h"

const struct {
    mlx_err_t code;
    const char *name;
} errorCodesDict[] = {
    {MLX_OK, "operation was successful"},
    {MLX_FAIL_TX_COLLISION, "Physical layer error: collision was detected"},
    {MLX_FAIL_RX_STOPBIT, "Physical layer error: stopbit error was detected"},
    {MLX_FAIL_RX_TIMEOUT, "Physical layer error: timeout occurred during receiving"},
    {MLX_FAIL_CHECKSUM, "Physical layer error: checksum error was detected"},
    {MLX_FAIL_TX_BUS_DRV_ERROR, "Physical layer error: bus did not change to low level"},
    {MLX_FAIL_INVALID_RESP_ID, "Physical layer error: incorrect response frame id was received"},
    {MLX_FAIL_SERVER_ERR, "Physical layer error: internal server error occurred during handling"},
    {MLX_FAIL_INCORRECT_MODE, "Physical layer error: module is not in correct mode to handle request"},
    {MLX_FAIL_INTERFACE_NOT_FREE, "interface is not available at the moment"},
    {MLX_FAIL_INV_DATA_LEN, "invalid message data length"},
    {MLX_FAIL_UNKNOWN_ERROR, "unknown error"},
    {MLX_FAIL_INTERNAL, "internal error"},
    {MLX_FAIL_COMMAND_UNKNOWN, "command is not supported"},
    /* bootloader : -0x100..-0x1FF */
    {MLX_FAIL_BTL_ERROR, "Bootloader error: generic bootloader error"},
    /* application master : -0x300..-0x3FF */
    {MLX_FAIL_APP_INV_DATA_LEN, "App error: invalid message data length"},
};

const char *mlxerr_ErrorCodeToName(mlx_err_t code) {
    size_t i;

    for (i = 0; i < sizeof(errorCodesDict) / sizeof(errorCodesDict[0]); ++i) {
        if (errorCodesDict[i].code == code) {
            return errorCodesDict[i].name;
        }
    }

    return "unknown error";
}
