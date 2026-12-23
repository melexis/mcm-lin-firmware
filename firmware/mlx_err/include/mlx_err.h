/**
 * @file
 * @brief The Melexis error code definitions.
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
 * @details This file contains the definitions of the Melexis error codes.
 */

#ifndef MLX_ERR_H_
    #define MLX_ERR_H_

/** Melexis error code enum */
typedef enum mlx_error_e {
    MLX_OK = 0,                                 /**< operation was successful */
    MLX_FAIL_TX_COLLISION = -1,                 /**< collision was detected */
    MLX_FAIL_RX_STOPBIT = -2,                   /**< stopbit error was detected */
    MLX_FAIL_RX_TIMEOUT = -3,                   /**< timeout occurred during receiving */
    MLX_FAIL_CHECKSUM = -4,                     /**< checksum error was detected */
    MLX_FAIL_TX_BUS_DRV_ERROR = -5,             /**< bus did not change to low level */
    MLX_FAIL_INVALID_RESP_ID = -10,             /**< incorrect response frame id was received */
    MLX_FAIL_SERVER_ERR = -11,                  /**< internal server error occurred during handling */
    MLX_FAIL_INCORRECT_MODE = -12,              /**< uart module is not in correct mode to handle request */
    MLX_FAIL_INTERFACE_NOT_FREE = -14,          /**< interface is not available at the moment */
    MLX_FAIL_INV_DATA_LEN = -0x7C,              /**< invalid message data length */
    MLX_FAIL_UNKNOWN_ERROR = -0x7D,             /**< unknown error */
    MLX_FAIL_INTERNAL = -0x7E,                  /**< internal error */
    MLX_FAIL_COMMAND_UNKNOWN = -0x7F,           /**< command is not supported */
    /* bootloader : -0x100..-0x1FF */
    MLX_FAIL_BTL_ERROR = -0x100,                /**< btl error: generic bootloader error */
    /* application master : -0x300..-0x3FF */
    MLX_FAIL_APP_INV_DATA_LEN = -0x300          /**< app error: invalid message data length */
} mlx_err_t;                                    /**< Melexis error code type */

const char *mlxerr_ErrorCodeToName(mlx_err_t code);

#endif /* MLX_ERR_H_ */
