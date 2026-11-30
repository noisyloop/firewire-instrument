// Vendor/model identifiers copied from the Linux kernel BeBoB driver
// (sound/firewire/bebob/bebob.c and bebob_maudio.c, upstream master, fetched
// 2026-11-30). Provenance: CONFIRMED from kernel source for the ID values and
// for the roles stated in the source comments; everything else in `note` is
// either quoted from those comments or marked as inferred.
//
// This is identification data only. Nothing here sends anything to a device.
#pragma once
#include <cstdint>
#include <cstddef>

namespace fwi::fw {

constexpr std::uint32_t VEN_BRIDGECO = 0x000007f5;
constexpr std::uint32_t VEN_MAUDIO = 0x00000d6c;

struct KnownDevice {
  std::uint32_t vendor, model;
  const char* name;
  const char* note;   // provenance / caveats
};

constexpr KnownDevice kKnownDevices[] = {
    {VEN_BRIDGECO, 0x00010046, "M-Audio FireWire 410 (operational, vendor field left as BridgeCo)",
     "bebob.c: 'M-Audio, Firewire 410. The vendor field is left as BridgeCo' -> maudio_fw410_spec. Role of 0x00010058 below is NOT stated in the source."},
    {VEN_BRIDGECO, 0x00010058, "M-Audio FireWire 410 (second ID, no per-model spec)",
     "bebob.c lists it under the same 410 comment with a NULL spec. Whether it is the pre-firmware/bootloader state is INFERRED by analogy with the 1814 (0x00010070 is explicitly commented 'bootloader'); unconfirmed."},
    {VEN_MAUDIO, 0x00010070, "M-Audio FireWire 1814 (bootloader)", "bebob.c: commented '/* bootloader */' with NULL spec."},
    {VEN_MAUDIO, 0x00010071, "M-Audio FireWire 1814 (running special firmware)",
     "MODEL_MAUDIO_FW1814; maudio_special_spec. bebob_maudio.c: special firmware 'will be freezed when receiving any commands which the firmware can't understand'; mixer is controlled by write transactions in 0xffc700700000-0xffc70070009c."},
    {VEN_MAUDIO, 0x00010091, "M-Audio ProjectMix I/O", "Shares the 1814 special firmware path (not a target of this project)."},
    {VEN_MAUDIO, 0x00010060, "M-Audio FireWire Audiophile", "Not a target of this project."},
    {VEN_MAUDIO, 0x00010062, "M-Audio FireWire Solo", "Not a target of this project."},
};

inline const KnownDevice* find_known(std::uint32_t vendor, std::uint32_t model) {
  for (const auto& d : kKnownDevices) if (d.vendor == vendor && d.model == model) return &d;
  return nullptr;
}

}  // namespace fwi::fw
