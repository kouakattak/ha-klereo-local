#pragma once

#include <string>
#include <vector>

namespace esphome {
namespace klereo_local {

// Virtual FAT32 USB Mass Storage key on ESP32-S3 (partition `usb_msc`, 4.375 MiB).
// Exclusive ownership guarantee:
//   - Host mode (mounted_to_host == true): ESP32 VFS unmounted, TinyUSB MSC connected -> M9 sees the USB drive.
//   - Local mode (mounted_to_host == false): TinyUSB disconnected (tud_disconnect), ESP32 VFS mounted -> HA can upload
//     .KLR firmware files or download M9P_SAVE.KLR / M9F_*.KLR backups safely.
// Supports NVS `usb_persist_boot` flag so if the M9 drops 5V VBUS while entering bootloader for a firmware update,
// the ESP32-S3 re-mounts TinyUSB MSC in <300 ms on boot (before Wi-Fi).
class UsbVirtualKey {
 public:
  bool begin(const char *partition_label = "usb_msc");

  // Expose the FAT32 partition to the Klereo M9 USB Host.
  // If persist_across_reboot is true, sets NVS flag so a VBUS drop during M9 bootloader reboot re-mounts immediately.
  bool mount_to_host(bool persist_across_reboot = true);

  // Disconnect from Klereo M9 USB Host and remount locally on ESP32 VFS to read backups / write .KLR files.
  bool unmount_from_host();

  bool is_supported() const;
  bool is_mounted_to_host() const { return mounted_to_host_; }
  // True only when an actual USB Host (e.g. Klereo M9) has enumerated the ESP32-S3 on D+/D- (excludes 5V-only chargers)
  bool is_host_enumerated() const;
  void set_test_override(bool supported, bool mounted, bool enumerated) {
    test_override_ = true;
    test_supported_ = supported;
    mounted_to_host_ = mounted;
    test_enumerated_ = enumerated;
  }
  std::vector<std::string> list_files() const;
  std::string summary_string() const;

 private:
  bool ensure_storage_initialized(bool mount_to_usb_host);
  bool ensure_usb_driver_installed();

  bool initialized_ = false;
  bool storage_initialized_ = false;
  bool usb_driver_installed_ = false;
  bool mounted_to_host_ = false;
  bool test_override_ = false;
  bool test_supported_ = false;
  bool test_enumerated_ = false;
  std::string partition_label_ = "usb_msc";
};

}  // namespace klereo_local
}  // namespace esphome
