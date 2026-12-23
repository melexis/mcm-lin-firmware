/**
 * @file
 * @brief USB HID device module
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
 * @details This file contains the implementations of the USB HID device module.
 */
#include "esp_err.h"
#include "esp_log.h"

#include "bus_manager.h"
#include "usb_descriptors.h"
#include "usb_vendor_bulk.h"
#include "vendor_device.h"
#include "sdkconfig.h"

#include "usb_device.h"

static const char *TAG = "usb-device";

static void usbdevice_release_claims(void) {
    (void)usb_vendor_bulk_stop();
    if (!usb_vendor_bulk_is_busy()) {
        (void)busmngr_ReleaseInterface(USER_USB_VENDOR, MODE_BOOTLOADER);
        (void)busmngr_ReleaseInterface(USER_USB_VENDOR, MODE_BOOTLOADER_LIN);
        (void)busmngr_ReleaseInterface(USER_USB_VENDOR, MODE_APPLICATION);
    }
}


static void usbdevice_event_cb(tinyusb_event_t *event, void *arg) {
    (void)arg;
    switch (event->id) {
        case TINYUSB_EVENT_ATTACHED:
            ESP_LOGI(TAG, "mounted");
            break;
        case TINYUSB_EVENT_DETACHED:
            ESP_LOGI(TAG, "unmounted");
            usbdevice_release_claims();
            break;
        case TINYUSB_EVENT_SUSPENDED:
            ESP_LOGI(TAG, "suspend");
            usbdevice_release_claims();
            break;
        case TINYUSB_EVENT_RESUMED:
            ESP_LOGI(TAG, "resume");
            break;
        default:
            break;
    }
}

void usbdevice_init(void) {
    ESP_LOGI(TAG, "USB initialization");

    ESP_ERROR_CHECK(vendor_device_init());

    ESP_ERROR_CHECK(usbdesc_install_driver(usbdevice_event_cb));
}

void usbdevice_task(void) {
#if CONFIG_TINYUSB_NO_DEFAULT_TASK
    tud_task();
#endif
}
