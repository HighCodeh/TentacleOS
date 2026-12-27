// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#include "tusb_desc.h"

#include <string.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"

#include "esp_mac.h"

#include "esp_log.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "device/usbd_pvt.h"
#include "pin_def.h"
#include "soc/usb_dwc_struct.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#if HB_GROK_USB_AUDIO_ENABLED
#include "grok_uac_wire.h"
#endif

static const char *TAG = "TUSB_DESC";

// USB HID Report IDs
#define HID_REPORT_ID_KEYBOARD 1
#define HID_REPORT_ID_MOUSE    2

// USB Device Identifiers
#define USB_VENDOR_ID            0xCAFE
#define USB_PRODUCT_ID           0x4001
#define USB_STORAGE_PRODUCT_ID   0x4005
#define USB_COMPANION_PRODUCT_ID 0x4004
#define USB_AUTH_PRODUCT_ID      0x4006
#define AUTH_RING_PACKETS        8U
#define CONFIG_LEN_AUTH          (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN + TUD_CDC_DESC_LEN)
_Static_assert(CFG_TUD_HID_EP_BUFSIZE >= BUSB_AUTH_PACKET_SIZE,
               "FIDO HID reports require a 64-byte endpoint buffer");
#define USB_SERIAL_LENGTH 13
#define USB_BCD_DEVICE    0x0100

// USB Configuration
#define USB_MAX_POWER_MA         100
#define USB_HID_POLL_INTERVAL_MS 1
#define BUSB_REENUM_DELAY_MS     100 // detach window so the host notices the re-enumeration

// String descriptor indices
#define STR_IDX_LANGID       0
#define STR_IDX_MANUFACTURER 1
#define STR_IDX_PRODUCT      2
#define STR_IDX_SERIAL       3
#define STR_IDX_CDC          4
#if CFG_TUD_MSC
#define STR_IDX_MSC 5
#endif

// MSC is a runtime-selected variant, exposed only in mass-storage mode: an
// unbacked MSC LUN crashes the TinyUSB task on the host's first SCSI command.
#define ITF_NUM_BASE         3 // HID + CDC (comm + data)
#define CONFIG_LEN_BASE      (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN + TUD_CDC_DESC_LEN)
#define ITF_NUM_COMPANION    2
#define ITF_NUM_STORAGE      2
#define CONFIG_LEN_COMPANION (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)

// CDC data (bulk) endpoint max packet size is speed-dependent: USB requires it
// to be EXACTLY 512 at High Speed and 8/16/32/64 at Full Speed. The P4 USB is
// High Speed, so a 64-byte value here makes tu_edpt_validate reject the config
// (cdcd_open -> SET_CONFIGURATION fails), which also takes the HID keyboard
// down. We build one descriptor per speed and serve the right one below.
#define CDC_EP_SIZE_HS 512
#define CDC_EP_SIZE_FS 64

// Device Descriptor — USB 2.0 composite (HID + CDC). The CDC IAD requires the
// Miscellaneous device class so the host groups the CDC interfaces correctly.
static tusb_desc_device_t s_desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VENDOR_ID,
    .idProduct = USB_PRODUCT_ID,
    .bcdDevice = USB_BCD_DEVICE,
    .iManufacturer = STR_IDX_MANUFACTURER,
    .iProduct = STR_IDX_PRODUCT,
    .iSerialNumber = STR_IDX_SERIAL,
    .bNumConfigurations = 1,
};

// HID Report Descriptor — Keyboard (Report ID 1) + Mouse (Report ID 2)
static const uint8_t s_desc_hid_report[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(HID_REPORT_ID_KEYBOARD)),
    TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(HID_REPORT_ID_MOUSE)),
};

static const uint8_t s_desc_auth_report[] = {0x06, 0xd0, 0xf1, 0x09, 0x01, 0xa1,
                                             0x01, 0x09, 0x20, 0x15, 0x00, 0x26,
                                             0xff, 0x00, 0x75, 0x08, 0x95, BUSB_AUTH_PACKET_SIZE,
                                             0x81, 0x02, 0x09, 0x21, 0x95, BUSB_AUTH_PACKET_SIZE,
                                             0x91, 0x02, 0xc0};
#define AUTH_CDC_BLOCK(cdc_size)                                                   \
  TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_BASE, 0, CONFIG_LEN_AUTH, 0, USB_MAX_POWER_MA), \
      TUD_HID_INOUT_DESCRIPTOR(TUSB_DESC_ITF_NUM_HID,                              \
                               0,                                                  \
                               HID_ITF_PROTOCOL_NONE,                              \
                               sizeof(s_desc_auth_report),                         \
                               0x01,                                               \
                               TUSB_DESC_EP_HID_IN,                                \
                               BUSB_AUTH_PACKET_SIZE,                              \
                               USB_HID_POLL_INTERVAL_MS),                          \
      TUD_CDC_DESCRIPTOR(TUSB_DESC_ITF_NUM_CDC,                                    \
                         STR_IDX_CDC,                                              \
                         TUSB_DESC_EP_CDC_NOTIF,                                   \
                         8,                                                        \
                         TUSB_DESC_EP_CDC_OUT,                                     \
                         TUSB_DESC_EP_CDC_IN,                                      \
                         (cdc_size))
static const uint8_t s_desc_auth_hs[] = {AUTH_CDC_BLOCK(CDC_EP_SIZE_HS)};
static const uint8_t s_desc_auth_fs[] = {AUTH_CDC_BLOCK(CDC_EP_SIZE_FS)};
static atomic_bool s_auth_exposed;
static atomic_uint s_mount_generation;
static unsigned s_auth_mount_generation;
static portMUX_TYPE s_auth_lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t *s_auth_ring;
static unsigned s_auth_head, s_auth_tail, s_auth_count;
static bool s_auth_overflow;

// Configuration Descriptor — composite: HID (BadUSB) + CDC-ACM (companion link).
// Identical for both speeds except the CDC bulk endpoint size (see above).
#define HID_CDC_BLOCK(itf_total, total_len, cdc_ep_size)                                     \
  TUD_CONFIG_DESCRIPTOR(                                                                     \
      1, (itf_total), 0, (total_len), TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, USB_MAX_POWER_MA), \
      TUD_HID_DESCRIPTOR(TUSB_DESC_ITF_NUM_HID,                                              \
                         0,                                                                  \
                         HID_ITF_PROTOCOL_KEYBOARD,                                          \
                         sizeof(s_desc_hid_report),                                          \
                         TUSB_DESC_EP_HID_IN,                                                \
                         CFG_TUD_HID_EP_BUFSIZE,                                             \
                         USB_HID_POLL_INTERVAL_MS),                                          \
      TUD_CDC_DESCRIPTOR(TUSB_DESC_ITF_NUM_CDC,                                              \
                         STR_IDX_CDC,                                                        \
                         TUSB_DESC_EP_CDC_NOTIF,                                             \
                         8,                                                                  \
                         TUSB_DESC_EP_CDC_OUT,                                               \
                         TUSB_DESC_EP_CDC_IN,                                                \
                         (cdc_ep_size))

static const uint8_t s_desc_configuration_hs[] = {
    HID_CDC_BLOCK(ITF_NUM_BASE, CONFIG_LEN_BASE, CDC_EP_SIZE_HS)};
static const uint8_t s_desc_configuration_fs[] = {
    HID_CDC_BLOCK(ITF_NUM_BASE, CONFIG_LEN_BASE, CDC_EP_SIZE_FS)};

#define CDC_BLOCK(itf_total, total_len, ep_size)                                             \
  TUD_CONFIG_DESCRIPTOR(                                                                     \
      1, (itf_total), 0, (total_len), TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, USB_MAX_POWER_MA), \
      TUD_CDC_DESCRIPTOR(0,                                                                  \
                         STR_IDX_CDC,                                                        \
                         TUSB_DESC_EP_CDC_NOTIF,                                             \
                         8,                                                                  \
                         TUSB_DESC_EP_CDC_OUT,                                               \
                         TUSB_DESC_EP_CDC_IN,                                                \
                         (ep_size))

static const uint8_t s_desc_companion_hs[] = {
    CDC_BLOCK(ITF_NUM_COMPANION, CONFIG_LEN_COMPANION, CDC_EP_SIZE_HS)};
static const uint8_t s_desc_companion_fs[] = {
    CDC_BLOCK(ITF_NUM_COMPANION, CONFIG_LEN_COMPANION, CDC_EP_SIZE_FS)};
static atomic_bool s_hid_exposed = false;

#if HB_GROK_USB_AUDIO_ENABLED
// A separate identity avoids cached HID-only descriptors on the Mac. The
// normal device, HID/CDC interface numbers, and all existing endpoints stay put.
static const tusb_desc_device_t s_desc_voice_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VENDOR_ID,
    .idProduct = 0x4002,
    .bcdDevice = USB_BCD_DEVICE,
    .iManufacturer = STR_IDX_MANUFACTURER,
    .iProduct = STR_IDX_PRODUCT,
    .iSerialNumber = STR_IDX_SERIAL,
    .bNumConfigurations = 1,
};
static const uint8_t s_desc_configuration_voice_hs[] = {
    HID_CDC_BLOCK(6, CONFIG_LEN_BASE + GROK_UAC_DESC_LEN, CDC_EP_SIZE_HS),
    GROK_UAC_DESCRIPTOR(STR_IDX_PRODUCT, 4, 4)};
static const uint8_t s_desc_configuration_voice_fs[] = {
    HID_CDC_BLOCK(6, CONFIG_LEN_BASE + GROK_UAC_DESC_LEN, CDC_EP_SIZE_FS),
    GROK_UAC_DESCRIPTOR(STR_IDX_PRODUCT, 1, 3)};
_Static_assert(sizeof(s_desc_configuration_voice_hs) == CONFIG_LEN_BASE + GROK_UAC_DESC_LEN,
               "USB voice descriptor length mismatch");
_Static_assert(sizeof(s_desc_configuration_voice_fs) == sizeof(s_desc_configuration_voice_hs),
               "USB voice speed layouts differ");
static atomic_bool s_voice_exposed = false;
#endif

#if CFG_TUD_MSC
#define ITF_NUM_MSC_TOTAL 3
#define CONFIG_LEN_MSC    (CONFIG_LEN_COMPANION + TUD_MSC_DESC_LEN)
#define MSC_INTERFACE(ep_size) \
  TUD_MSC_DESCRIPTOR(          \
      ITF_NUM_STORAGE, STR_IDX_MSC, TUSB_DESC_EP_MSC_OUT, TUSB_DESC_EP_MSC_IN, (ep_size))

static const uint8_t s_desc_configuration_msc_hs[] = {
    CDC_BLOCK(ITF_NUM_MSC_TOTAL, CONFIG_LEN_MSC, CDC_EP_SIZE_HS), MSC_INTERFACE(CDC_EP_SIZE_HS)};
static const uint8_t s_desc_configuration_msc_fs[] = {
    CDC_BLOCK(ITF_NUM_MSC_TOTAL, CONFIG_LEN_MSC, CDC_EP_SIZE_FS), MSC_INTERFACE(CDC_EP_SIZE_FS)};
#endif

static char s_serial[USB_SERIAL_LENGTH];

// String Descriptors
static const char *s_string_desc_arr[] = {
    (char[]){0x09, 0x04}, // Language ID: English (US)
    "Highboy",            // Manufacturer
    "Highboy",            // Product
    s_serial,             // Serial Number
    "Highboy Companion",  // CDC interface (host link)
#if CFG_TUD_MSC
    "Highboy Storage",
#endif
};

#define STRING_DESC_COUNT (sizeof(s_string_desc_arr) / sizeof(s_string_desc_arr[0]))

static uint16_t s_desc_str_buf[32];

// Whether the composite currently advertises the MSC interface (mass-storage
// mode). Ordinary native USB exposes CDC only.
static atomic_bool s_msc_exposed = false;

// TinyUSB Descriptor Callbacks

const uint8_t *tud_descriptor_device_cb(void) {
#if HB_GROK_USB_AUDIO_ENABLED
  if (s_voice_exposed && !s_msc_exposed)
    return (const uint8_t *)&s_desc_voice_device;
#endif
  s_desc_device.idProduct =
      s_msc_exposed
          ? USB_STORAGE_PRODUCT_ID
          : (s_auth_exposed ? USB_AUTH_PRODUCT_ID
                            : (s_hid_exposed ? USB_PRODUCT_ID : USB_COMPANION_PRODUCT_ID));
  return (const uint8_t *)&s_desc_device;
}

static const uint8_t *configuration_for_speed(bool high_speed) {
  // Serve the descriptor whose CDC bulk endpoint size matches the negotiated
  // link speed (512 at HS, 64 at FS), so tu_edpt_validate accepts the config.

#if CFG_TUD_MSC
  if (s_msc_exposed) {
    return high_speed ? s_desc_configuration_msc_hs : s_desc_configuration_msc_fs;
  }
#endif
#if HB_GROK_USB_AUDIO_ENABLED
  if (s_voice_exposed)
    return high_speed ? s_desc_configuration_voice_hs : s_desc_configuration_voice_fs;
#endif
  if (s_auth_exposed)
    return high_speed ? s_desc_auth_hs : s_desc_auth_fs;
  if (s_hid_exposed)
    return high_speed ? s_desc_configuration_hs : s_desc_configuration_fs;
  return high_speed ? s_desc_companion_hs : s_desc_companion_fs;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
  return index == 0 ? configuration_for_speed(tud_speed_get() == TUSB_SPEED_HIGH) : NULL;
}

const uint8_t *tud_descriptor_other_speed_configuration_cb(uint8_t index) {
#if HB_GROK_USB_AUDIO_ENABLED
  static uint8_t descriptor[CONFIG_LEN_BASE + GROK_UAC_DESC_LEN];
#elif CFG_TUD_MSC
  static uint8_t descriptor[CONFIG_LEN_MSC > CONFIG_LEN_AUTH ? CONFIG_LEN_MSC : CONFIG_LEN_AUTH];
#else
  static uint8_t descriptor[CONFIG_LEN_AUTH];
#endif
  if (index != 0)
    return NULL;
  const uint8_t *source = configuration_for_speed(tud_speed_get() != TUSB_SPEED_HIGH);
  const tusb_desc_configuration_t *config = (const tusb_desc_configuration_t *)source;
  if (config->wTotalLength > sizeof(descriptor))
    return NULL;
  memcpy(descriptor, source, config->wTotalLength);
  descriptor[1] = TUSB_DESC_OTHER_SPEED_CONFIG;
  return descriptor;
}

static const tusb_desc_device_qualifier_t s_qualifier = {
    .bLength = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .bNumConfigurations = 1,
};

const uint8_t *tud_descriptor_device_qualifier_cb(void) {
  return (const uint8_t *)&s_qualifier;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
  (void)langid;
  uint8_t chr_count;

  if (index == STR_IDX_LANGID) {
    memcpy(&s_desc_str_buf[1], s_string_desc_arr[0], 2);
    chr_count = 1;
  } else {
    if (index >= STRING_DESC_COUNT) {
      return NULL;
    }
    const char *str = s_string_desc_arr[index];
#if HB_GROK_USB_AUDIO_ENABLED
    if (index == STR_IDX_PRODUCT && s_voice_exposed && !s_msc_exposed)
      str = "Highboy";
#endif
    chr_count = strlen(str);
    for (uint8_t i = 0; i < chr_count; i++) {
      s_desc_str_buf[1 + i] = str[i];
    }
  }

  s_desc_str_buf[0] = (TUSB_DESC_STRING << 8) | (2 * chr_count + 2);
  return s_desc_str_buf;
}

const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance) {
  (void)instance;
  return s_auth_exposed ? s_desc_auth_report : s_desc_hid_report;
}

uint16_t tud_hid_get_report_cb(uint8_t instance,
                               uint8_t report_id,
                               hid_report_type_t report_type,
                               uint8_t *buffer,
                               uint16_t reqlen) {
  (void)instance;
  (void)report_id;
  (void)report_type;
  (void)buffer;
  (void)reqlen;
  return 0;
}

void tud_hid_set_report_cb(uint8_t instance,
                           uint8_t report_id,
                           hid_report_type_t report_type,
                           uint8_t const *buffer,
                           uint16_t bufsize) {
  if (instance != 0 || report_id != 0 || report_type != HID_REPORT_TYPE_OUTPUT || buffer == NULL ||
      bufsize != BUSB_AUTH_PACKET_SIZE)
    return;
  portENTER_CRITICAL(&s_auth_lock);
  if (s_auth_exposed && s_auth_ring != NULL) {
    if (s_auth_count == AUTH_RING_PACKETS)
      s_auth_overflow = true;
    else {
      memcpy(s_auth_ring + s_auth_head * BUSB_AUTH_PACKET_SIZE, buffer, BUSB_AUTH_PACKET_SIZE);
      s_auth_head = (s_auth_head + 1) % AUTH_RING_PACKETS;
      ++s_auth_count;
    }
  }
  portEXIT_CRITICAL(&s_auth_lock);
}

static void force_hs_otg_session_valid(void) {
  usb_dwc_gotgctl_reg_t otg = USB_DWC_HS.gotgctl_reg;
  otg.vbvalidoven = 1;
  otg.vbvalidovval = 1;
  otg.bvalidoven = 1;
  otg.bvalidovval = 1;
  USB_DWC_HS.gotgctl_reg = otg;
}

#define USB_ROLE_WAIT_MS    1000
#define USB_QUIESCE_STEP_MS 10
#define USB_OWNER_FREE      0
#define USB_OWNER_DEVICE    1
#define USB_OWNER_HOST      2

static bool s_installed, s_teardown_failed;
static atomic_int s_phy_owner;
static StaticSemaphore_t s_role_storage;
static SemaphoreHandle_t s_role_mutex;
static portMUX_TYPE s_role_init_lock = portMUX_INITIALIZER_UNLOCKED;
static busb_device_cleanup_cb_t s_cleanup_cb;
static uint32_t s_barrier_generation;
static atomic_uint s_completed_barrier;

static bool role_lock(TickType_t timeout) {
  if (xPortInIsrContext())
    return false;
  portENTER_CRITICAL(&s_role_init_lock);
  if (s_role_mutex == NULL)
    s_role_mutex = xSemaphoreCreateRecursiveMutexStatic(&s_role_storage);
  portEXIT_CRITICAL(&s_role_init_lock);
  return s_role_mutex != NULL && xSemaphoreTakeRecursive(s_role_mutex, timeout) == pdTRUE;
}
static void role_unlock(void) {
  xSemaphoreGiveRecursive(s_role_mutex);
}
static void quiesced(void *arg) {
  atomic_store(&s_completed_barrier, (uint32_t)(uintptr_t)arg);
}
esp_err_t busb_device_quiesce(void) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return ESP_ERR_TIMEOUT;
  esp_err_t ret = ESP_OK;
  if (s_teardown_failed)
    ret = ESP_ERR_INVALID_STATE;
  else if (s_installed) {
    uint32_t generation = ++s_barrier_generation;
    usbd_defer_func(quiesced, (void *)(uintptr_t)generation, false);
    unsigned elapsed = 0;
    while (atomic_load(&s_completed_barrier) != generation && elapsed < USB_ROLE_WAIT_MS) {
      vTaskDelay(pdMS_TO_TICKS(USB_QUIESCE_STEP_MS));
      elapsed += USB_QUIESCE_STEP_MS;
    }
    if (atomic_load(&s_completed_barrier) != generation)
      ret = ESP_ERR_TIMEOUT;
  }
  role_unlock();
  return ret;
}
bool busb_device_acquire(void) {
  if (!role_lock(0))
    return false;
  if (!s_installed || s_teardown_failed || atomic_load(&s_phy_owner) != USB_OWNER_DEVICE) {
    role_unlock();
    return false;
  }
  return true;
}
void busb_device_release(void) {
  role_unlock();
}
void busb_set_device_cleanup_cb(busb_device_cleanup_cb_t callback) {
  // Registration is made while holding a device I/O lease.
  s_cleanup_cb = callback;
}
bool busb_host_claim(void) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return false;
  bool claimed = false;
  if (busb_host_owned() || s_teardown_failed || s_hid_exposed || s_auth_exposed || s_msc_exposed ||
      busb_voice_is_exposed())
    goto done;
  if (s_installed) {
    tud_disconnect();
    if (busb_device_quiesce() != ESP_OK) {
      tud_connect();
      goto done;
    }
    // Clear the device VBUS overrides after quiescing, while the PHY still owns
    // the controller clock. usb_del_phy() inside uninstall gates that clock;
    // touching GOTGCTL afterwards causes a P4 load-access fault (0x50000000).
    usb_dwc_gotgctl_reg_t otg = USB_DWC_HS.gotgctl_reg;
    otg.vbvalidoven = 0;
    otg.vbvalidovval = 0;
    otg.bvalidoven = 0;
    otg.bvalidovval = 0;
    USB_DWC_HS.gotgctl_reg = otg;
    esp_err_t ret = tinyusb_driver_uninstall();
    if (ret != ESP_OK) {
      // SDK uninstall can fail after deleting its task: never expose a half-live PHY.
      s_teardown_failed = true;
      ESP_LOGE(TAG, "USB device teardown failed: %s", esp_err_to_name(ret));
      goto done;
    }
    s_installed = false;
    tud_umount_cb();
  }
  if (s_cleanup_cb != NULL) {
    esp_err_t ret = s_cleanup_cb();
    if (ret != ESP_OK) {
      ESP_LOGE(TAG, "USB consumer teardown failed: %s", esp_err_to_name(ret));
      goto done;
    }
    s_cleanup_cb = NULL;
  }
  atomic_store(&s_phy_owner, USB_OWNER_HOST);
  claimed = true;
done:
  role_unlock();
  return claimed;
}
void busb_host_release(void) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return;
  int expected = USB_OWNER_HOST;
  (void)atomic_compare_exchange_strong(&s_phy_owner, &expected, USB_OWNER_FREE);
  role_unlock();
}
bool busb_host_owned(void) {
  return atomic_load(&s_phy_owner) == USB_OWNER_HOST;
}

static esp_err_t init_locked(void) {
  // HID (BadUSB) and CDC (companion) share one TinyUSB install — whoever calls
  // first brings the composite up; later calls are no-ops.
  if (s_installed) {
    return ESP_OK;
  }

  if (s_cleanup_cb != NULL) {
    esp_err_t ret = s_cleanup_cb();
    if (ret != ESP_OK)
      return ret;
    s_cleanup_cb = NULL;
  }
  atomic_store(&s_phy_owner, USB_OWNER_DEVICE);
  uint8_t mac[6];
  esp_err_t mac_err = esp_efuse_mac_get_default(mac);
  if (mac_err != ESP_OK) {
    atomic_store(&s_phy_owner, 0);
    return mac_err;
  }
  snprintf(s_serial,
           sizeof(s_serial),
           "%02X%02X%02X%02X%02X%02X",
           mac[0],
           mac[1],
           mac[2],
           mac[3],
           mac[4],
           mac[5]);
  ESP_LOGI(TAG, "Initializing TinyUSB driver...");

  (void)tud_descriptor_device_cb();
  const tinyusb_config_t tusb_cfg = {
      .port = TINYUSB_PORT_HIGH_SPEED_0,
      .task =
          {
              .size = TINYUSB_DEFAULT_TASK_SIZE,
              .priority = TINYUSB_DEFAULT_TASK_PRIO,
              .xCoreID = TINYUSB_DEFAULT_TASK_AFFINITY,
          },
      .descriptor =
          {
              .device = &s_desc_device,
              .qualifier = &s_qualifier,
              .string = s_string_desc_arr,
              .string_count = STRING_DESC_COUNT,
              .full_speed_config = configuration_for_speed(false),
              .high_speed_config = configuration_for_speed(true),
          },
      .phy =
          {
              .skip_setup = false,
              // Item 41c: kept bus-powered. A battery device is "more correctly"
              // self_powered = true, but esp_tinyusb self-powered mode needs a
              // vbus_monitor_io GPIO to detect VBUS attach/detach, and no such
              // pin is routed to the P4 on this board (the BQ25896 reports VBUS
              // over I2C). The power manager gets VBUS truth from the charger
              // (item 41a) instead, so this stays bus-powered.
              .self_powered = false,
              .vbus_monitor_io = -1,
          },
  };

  esp_err_t err = tinyusb_driver_install(&tusb_cfg);
  if (err != ESP_OK) {
    atomic_store(&s_phy_owner, 0);
    ESP_LOGE(TAG, "Failed to install TinyUSB driver: %s", esp_err_to_name(err));
    return err;
  }

  force_hs_otg_session_valid();

  s_installed = true;
  ESP_LOGI(TAG, "TinyUSB driver installed");
  return ESP_OK;
}

static esp_err_t set_hid_exposed_locked(bool exposed) {
  if (exposed && (s_msc_exposed || s_auth_exposed || busb_voice_is_exposed()))
    return ESP_ERR_INVALID_STATE;
  if (s_hid_exposed == exposed)
    return ESP_OK;
  if (s_installed) {
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(BUSB_REENUM_DELAY_MS));
  }
  s_hid_exposed = exposed;
  if (s_installed)
    tud_connect();
  return ESP_OK;
}

static void set_msc_exposed_locked(bool exposed) {
  if (exposed && s_auth_exposed)
    return;
#if CFG_TUD_MSC
#if HB_GROK_USB_AUDIO_ENABLED
  // Storage wins a race with voice teardown. Never advertise both layouts.
  if (exposed)
    s_voice_exposed = false;
#endif
  if (s_msc_exposed == exposed) {
    return;
  }
  // Not up yet: the flag alone decides what the first enumeration advertises.
  if (!s_installed) {
    s_msc_exposed = exposed;
    if (exposed)
      s_hid_exposed = false;
    return;
  }
  // Already enumerated with the other layout; drop off the bus, swap the
  // advertised config, and re-attach so the host re-reads the descriptor.
  tud_disconnect();
  vTaskDelay(pdMS_TO_TICKS(BUSB_REENUM_DELAY_MS));
  s_msc_exposed = exposed;
  if (exposed)
    s_hid_exposed = false;
  tud_connect();
#else
  (void)exposed;
#endif
}

bool busb_hid_is_exposed(void) {
  return atomic_load(&s_hid_exposed);
}

bool busb_msc_is_exposed(void) {
  return s_msc_exposed;
}

bool busb_voice_is_exposed(void) {
#if HB_GROK_USB_AUDIO_ENABLED
  return s_voice_exposed && !s_msc_exposed;
#else
  return false;
#endif
}

static esp_err_t set_voice_exposed_locked(bool exposed) {
#if HB_GROK_USB_AUDIO_ENABLED
  if (exposed && (s_msc_exposed || s_auth_exposed))
    return ESP_ERR_INVALID_STATE;
  if (s_voice_exposed == exposed)
    return ESP_OK;
  if (s_installed) {
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(BUSB_REENUM_DELAY_MS));
  }
  // An MSC switch may have won while we were detached.
  esp_err_t result = ESP_OK;
  if (exposed && (s_msc_exposed || s_auth_exposed))
    result = ESP_ERR_INVALID_STATE;
  else
    s_voice_exposed = exposed;
  if (s_installed)
    tud_connect();
  return result;
#else
  return exposed ? ESP_ERR_NOT_SUPPORTED : ESP_OK;
#endif
}

#if CFG_TUD_MSC
uint32_t tud_msc_inquiry2_cb(uint8_t lun, scsi_inquiry_resp_t *response, uint32_t bufsize) {
  (void)lun;
  if (response == NULL || bufsize < sizeof(*response))
    return 0;
  memcpy(response->vendor_id, "Highboy ", sizeof(response->vendor_id));
  memcpy(response->product_id, "Highboy Storage ", sizeof(response->product_id));
  memcpy(response->product_rev, "1.0 ", sizeof(response->product_rev));
  return sizeof(*response);
}
#endif

esp_err_t busb_init(void) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return ESP_ERR_TIMEOUT;
  esp_err_t ret = (busb_host_owned() || s_teardown_failed) ? ESP_ERR_INVALID_STATE : init_locked();
  role_unlock();
  return ret;
}

esp_err_t busb_set_hid_exposed(bool exposed) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return ESP_ERR_TIMEOUT;
  esp_err_t ret = (busb_host_owned() || s_teardown_failed) ? ESP_ERR_INVALID_STATE
                                                           : set_hid_exposed_locked(exposed);
  role_unlock();
  return ret;
}

esp_err_t busb_set_voice_exposed(bool exposed) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return ESP_ERR_TIMEOUT;
  esp_err_t ret = (busb_host_owned() || s_teardown_failed) ? ESP_ERR_INVALID_STATE
                                                           : set_voice_exposed_locked(exposed);
  role_unlock();
  return ret;
}

void busb_set_msc_exposed(bool exposed) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return;
  if (!busb_host_owned() && !s_teardown_failed)
    set_msc_exposed_locked(exposed);
  role_unlock();
}

// The authenticator worker owns this profile until confirmed close.
void busb_device_mounted(void) {
  atomic_fetch_add(&s_mount_generation, 1);
}

esp_err_t busb_auth_open(void) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return ESP_ERR_TIMEOUT;
  esp_err_t result = ESP_ERR_INVALID_STATE;
  if (busb_host_owned() || s_teardown_failed || s_hid_exposed || s_msc_exposed ||
      busb_voice_is_exposed() || s_auth_exposed)
    goto cleanup;
  uint8_t *ring = heap_caps_calloc(
      AUTH_RING_PACKETS, BUSB_AUTH_PACKET_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ring == NULL) {
    ESP_LOGE(TAG, "Cannot allocate authenticator USB queue");
    result = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  if (s_installed) {
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(BUSB_REENUM_DELAY_MS));
    result = busb_device_quiesce();
    if (result != ESP_OK) {
      free(ring);
      tud_connect();
      goto cleanup;
    }
  }
  s_auth_mount_generation = atomic_load(&s_mount_generation);
  portENTER_CRITICAL(&s_auth_lock);
  s_auth_ring = ring;
  s_auth_head = s_auth_tail = s_auth_count = 0;
  s_auth_overflow = false;
  s_auth_exposed = true;
  portEXIT_CRITICAL(&s_auth_lock);
  if (s_installed)
    tud_connect();
  result = ESP_OK;
cleanup:
  role_unlock();
  return result;
}

esp_err_t busb_auth_close(void) {
  if (!role_lock(pdMS_TO_TICKS(USB_ROLE_WAIT_MS)))
    return ESP_ERR_TIMEOUT;
  if (s_auth_exposed && s_installed) {
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(BUSB_REENUM_DELAY_MS));
  }
  portENTER_CRITICAL(&s_auth_lock);
  s_auth_exposed = false;
  uint8_t *ring = s_auth_ring;
  s_auth_ring = NULL;
  s_auth_head = s_auth_tail = s_auth_count = 0;
  s_auth_overflow = false;
  portEXIT_CRITICAL(&s_auth_lock);
  if (ring != NULL) {
    memset(ring, 0, AUTH_RING_PACKETS * BUSB_AUTH_PACKET_SIZE);
    free(ring);
    if (s_installed)
      tud_connect();
  }
  role_unlock();
  return ESP_OK;
}

esp_err_t busb_auth_receive(uint8_t out_packet[BUSB_AUTH_PACKET_SIZE]) {
  if (out_packet == NULL)
    return ESP_ERR_INVALID_ARG;
  esp_err_t result = ESP_ERR_NOT_FOUND;
  portENTER_CRITICAL(&s_auth_lock);
  if (!s_auth_exposed || s_auth_ring == NULL)
    result = ESP_ERR_INVALID_STATE;
  else if (s_auth_overflow)
    result = ESP_ERR_NO_MEM;
  else if (s_auth_count != 0) {
    memcpy(out_packet, s_auth_ring + s_auth_tail * BUSB_AUTH_PACKET_SIZE, BUSB_AUTH_PACKET_SIZE);
    memset(s_auth_ring + s_auth_tail * BUSB_AUTH_PACKET_SIZE, 0, BUSB_AUTH_PACKET_SIZE);
    s_auth_tail = (s_auth_tail + 1) % AUTH_RING_PACKETS;
    --s_auth_count;
    result = ESP_OK;
  }
  portEXIT_CRITICAL(&s_auth_lock);
  return result;
}

esp_err_t busb_auth_send(const uint8_t packet[BUSB_AUTH_PACKET_SIZE]) {
  if (packet == NULL)
    return ESP_ERR_INVALID_ARG;
  if (!busb_device_acquire())
    return ESP_ERR_INVALID_STATE;
  esp_err_t result = ESP_ERR_INVALID_STATE;
  if (s_auth_exposed)
    result = tud_hid_ready() && tud_hid_report(0, packet, BUSB_AUTH_PACKET_SIZE) ? ESP_OK
                                                                                 : ESP_ERR_TIMEOUT;
  busb_device_release();
  return result;
}

esp_err_t busb_auth_connection(bool *out_connected) {
  if (out_connected == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_connected = false;
  if (!busb_device_acquire())
    return ESP_ERR_TIMEOUT;
  esp_err_t result = s_auth_exposed ? ESP_OK : ESP_ERR_INVALID_STATE;
  if (result == ESP_OK)
    // Soft disconnect leaves TinyUSB's old configuration set until the next bus reset.
    *out_connected = atomic_load(&s_mount_generation) != s_auth_mount_generation && tud_mounted();
  busb_device_release();
  return result;
}
