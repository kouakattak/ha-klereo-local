#include "usb_virtual_key.h"

#include "esphome/core/log.h"

#if defined(USE_ESP32) && defined(CONFIG_IDF_TARGET_ESP32S3) && defined(KLEREO_ENABLE_USB_MSC)
#include <dirent.h>
#include <sys/stat.h>
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"
#include "wear_levelling.h"
#define KLEREO_HAS_TINYUSB_MSC 1
#else
#define KLEREO_HAS_TINYUSB_MSC 0
#endif

namespace esphome {
namespace klereo_local {

static const char *const TAG = "klereo_local.usb_key";

#if KLEREO_HAS_TINYUSB_MSC
static constexpr const char *MOUNT_PATH = "/usb_msc";
static constexpr const char *NVS_NS = "klereo_usb";
static constexpr const char *NVS_KEY_PERSIST = "persist_boot";

static wl_handle_t s_wl_handle = WL_INVALID_HANDLE;
static tinyusb_msc_storage_handle_t s_msc_handle = nullptr;

static bool nvs_read_persist() {
  nvs_handle_t h;
  if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
  uint8_t v = 0;
  esp_err_t err = nvs_get_u8(h, NVS_KEY_PERSIST, &v);
  nvs_close(h);
  return (err == ESP_OK && v != 0);
}

static void nvs_write_persist(bool persist) {
  nvs_handle_t h;
  if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_u8(h, NVS_KEY_PERSIST, persist ? 1 : 0);
  nvs_commit(h);
  nvs_close(h);
}
#endif

bool UsbVirtualKey::is_supported() const {
  if (test_override_) return test_supported_;
#if KLEREO_HAS_TINYUSB_MSC
  return true;
#else
  return false;
#endif
}

bool UsbVirtualKey::is_host_enumerated() const {
  if (test_override_) return test_supported_ && mounted_to_host_ && test_enumerated_;
#if KLEREO_HAS_TINYUSB_MSC
  return initialized_ && mounted_to_host_ && usb_driver_installed_ && tud_mounted();
#else
  return false;
#endif
}

bool UsbVirtualKey::ensure_storage_initialized(bool mount_to_usb_host) {
#if KLEREO_HAS_TINYUSB_MSC
  if (storage_initialized_) return true;
  const esp_partition_t *part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, partition_label_.c_str());
  if (part == nullptr) {
    ESP_LOGE(TAG, "FAT partition '%s' not found! Flash with partitions_8mb_usb_msc.csv.", partition_label_.c_str());
    return false;
  }

  esp_err_t err = wl_mount(part, &s_wl_handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "wl_mount('%s') failed: %s", partition_label_.c_str(), esp_err_to_name(err));
    return false;
  }

  // Disable automatic mount switching so ownership between ESP32 VFS and M9 USB Host stays strictly exclusive.
  tinyusb_msc_driver_config_t drv_cfg = {};
  drv_cfg.user_flags.auto_mount_off = 1;
  err = tinyusb_msc_install_driver(&drv_cfg);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    ESP_LOGE(TAG, "tinyusb_msc_install_driver failed: %s", esp_err_to_name(err));
    wl_unmount(s_wl_handle);  // Otherwise the next attempt mounts the partition twice
    s_wl_handle = WL_INVALID_HANDLE;
    return false;
  }

  tinyusb_msc_storage_config_t msc_cfg = {};
  msc_cfg.medium.wl_handle = s_wl_handle;
  msc_cfg.fat_fs.base_path = const_cast<char *>(MOUNT_PATH);
  msc_cfg.fat_fs.config.max_files = 5;
  msc_cfg.fat_fs.config.format_if_mount_failed = true;
  msc_cfg.fat_fs.do_not_format = false;
  msc_cfg.mount_point = mount_to_usb_host ? TINYUSB_MSC_STORAGE_MOUNT_USB : TINYUSB_MSC_STORAGE_MOUNT_APP;

  err = tinyusb_msc_new_storage_spiflash(&msc_cfg, &s_msc_handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "tinyusb_msc_new_storage_spiflash failed: %s", esp_err_to_name(err));
    wl_unmount(s_wl_handle);
    s_wl_handle = WL_INVALID_HANDLE;
    return false;
  }

  storage_initialized_ = true;
  return true;
#else
  (void) mount_to_usb_host;
  return false;
#endif
}

bool UsbVirtualKey::ensure_usb_driver_installed() {
#if KLEREO_HAS_TINYUSB_MSC
  if (usb_driver_installed_) return true;
  tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG();
  tusb_cfg.port = TINYUSB_PORT_FULL_SPEED_0;
  tusb_cfg.phy.skip_setup = false;
  esp_err_t err = tinyusb_driver_install(&tusb_cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
    return false;
  }
  usb_driver_installed_ = true;
  return true;
#else
  return false;
#endif
}

bool UsbVirtualKey::begin(const char *partition_label) {
  partition_label_ = partition_label;
#if KLEREO_HAS_TINYUSB_MSC
  const esp_partition_t *part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, partition_label_.c_str());
  if (part == nullptr) {
    ESP_LOGE(TAG, "FAT partition '%s' not found! Flash with partitions_8mb_usb_msc.csv.", partition_label_.c_str());
    return false;
  }

  initialized_ = true;

  // Fast-boot path: if M9 dropped 5V VBUS while entering bootloader for a firmware update,
  // initialize storage + attach the USB OTG PHY immediately (<300 ms, before Wi-Fi).
  // Otherwise defer both FAT32 formatting and TinyUSB PHY takeover until explicit user mount:
  // keeps boot <1 ms, zero flash wear when unused, and preserves USB_SERIAL_JTAG + Improv Serial on PC!
  if (nvs_read_persist()) {
    ESP_LOGI(TAG, "NVS usb_persist_boot=1 -> immediately mounting virtual USB key to M9 host!");
    if (ensure_storage_initialized(true) && ensure_usb_driver_installed()) {
      tud_connect();
      mounted_to_host_ = true;
    }
  } else {
    mounted_to_host_ = false;
    ESP_LOGI(TAG, "Virtual USB key ready (%.2f MiB partition found; lazy FAT32/TinyUSB init on mount)",
             part->size / (1024.0f * 1024.0f));
  }
  return true;
#else
  ESP_LOGI(TAG, "Virtual USB key disabled (requires ESP32-S3 + KLEREO_ENABLE_USB_MSC)");
  return false;
#endif
}

bool UsbVirtualKey::mount_to_host(bool persist_across_reboot) {
  if (test_override_) {
    if (!test_supported_) return false;
    mounted_to_host_ = true;
    return true;
  }
#if KLEREO_HAS_TINYUSB_MSC
  if (!initialized_) return false;
  if (mounted_to_host_) return true;
  if (!ensure_storage_initialized(true) || s_msc_handle == nullptr) return false;
  esp_err_t err = tinyusb_msc_set_storage_mount_point(s_msc_handle, TINYUSB_MSC_STORAGE_MOUNT_USB);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to switch FAT32 mount point to USB host: %s", esp_err_to_name(err));
    return false;
  }
  if (!ensure_usb_driver_installed()) {
    tinyusb_msc_set_storage_mount_point(s_msc_handle, TINYUSB_MSC_STORAGE_MOUNT_APP);
    return false;
  }
  nvs_write_persist(persist_across_reboot);
  tud_connect();
  mounted_to_host_ = true;
  ESP_LOGI(TAG, "Virtual USB key MOUNTED to Klereo M9 host (persist_boot=%d)", persist_across_reboot ? 1 : 0);
  return true;
#else
  (void) persist_across_reboot;
  ESP_LOGW(TAG, "Virtual USB key not supported on this build/chip");
  return false;
#endif
}

bool UsbVirtualKey::unmount_from_host() {
  if (test_override_) {
    if (!test_supported_) return false;
    mounted_to_host_ = false;
    return true;
  }
#if KLEREO_HAS_TINYUSB_MSC
  if (!initialized_) return false;
  nvs_write_persist(false);
  if (usb_driver_installed_) {
    tud_disconnect();
  }
  mounted_to_host_ = false;
  if (storage_initialized_ && s_msc_handle != nullptr) {
    esp_err_t err = tinyusb_msc_set_storage_mount_point(s_msc_handle, TINYUSB_MSC_STORAGE_MOUNT_APP);
    if (err != ESP_OK) {
      // The key is already disconnected from the M9: report it as unmounted, only the local file list is missing
      ESP_LOGW(TAG, "Local VFS remount failed: %s", esp_err_to_name(err));
      return true;
    }
  }
  ESP_LOGI(TAG, "Virtual USB key UNMOUNTED from M9 host (local VFS ready)");
  return true;
#else
  return false;
#endif
}

std::vector<std::string> UsbVirtualKey::list_files() const {
  std::vector<std::string> out;
#if KLEREO_HAS_TINYUSB_MSC
  if (!initialized_ || !storage_initialized_ || mounted_to_host_) return out;
  DIR *dir = opendir(MOUNT_PATH);
  if (dir == nullptr) return out;
  struct dirent *ent = nullptr;
  while ((ent = readdir(dir)) != nullptr) {
    if (ent->d_name[0] == '.') continue;
    std::string full = std::string(MOUNT_PATH) + "/" + ent->d_name;
    struct stat st {};
    if (stat(full.c_str(), &st) == 0) {
      out.push_back(std::string(ent->d_name) + " (" + std::to_string(static_cast<unsigned long>(st.st_size)) + " B)");
    } else {
      out.emplace_back(ent->d_name);
    }
  }
  closedir(dir);
#endif
  return out;
}

std::string UsbVirtualKey::summary_string() const {
  if (!is_supported()) return "Non supporté (ESP32-S3 OTG requis)";
  if (!initialized_ && !test_override_) return "Non initialisé";
  if (mounted_to_host_) {
    return is_host_enumerated() ? "Connectée au port USB M9" : "Montée (en attente USB Host M9)";
  }
  if (!storage_initialized_ && !test_override_) return "Prête (démontée)";
  auto files = list_files();
  if (files.empty()) return "Prête (vide)";
  std::string s = "Prête: ";
  for (size_t i = 0; i < files.size() && i < 4; ++i) {
    if (i > 0) s += ", ";
    s += files[i];
  }
  return s;
}

}  // namespace klereo_local
}  // namespace esphome
