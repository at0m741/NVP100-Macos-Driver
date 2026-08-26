#include "CapabilityScanner.hpp"

#include <PCIDriverKit/IOPCIDevice.h>
#include <os/log.h>

#include <stdint.h>

namespace PCI {
namespace {

#define CapabilityLog(format, ...)                                            \
  os_log(OS_LOG_DEFAULT, "P100Driver: " format, ##__VA_ARGS__)

constexpr uint16_t kPCIStatusCapabilitiesList = 1U << 4;
constexpr uint16_t kFirstExtendedCapabilityOffset = 0x100;
constexpr uint16_t kLastConfigurationDwordOffset = 0xffc;
constexpr uint32_t kMaximumLegacyCapabilities = 48;
constexpr uint32_t kMaximumExtendedCapabilities = 256;

uint8_t read8(IOPCIDevice *device, uint16_t offset) {
  uint8_t value = 0xff;
  device->ConfigurationRead8(offset, &value);
  return value;
}

uint16_t read16(IOPCIDevice *device, uint16_t offset) {
  uint16_t value = 0xffff;
  device->ConfigurationRead16(offset, &value);
  return value;
}

uint32_t read32(IOPCIDevice *device, uint16_t offset) {
  uint32_t value = 0xffffffff;
  device->ConfigurationRead32(offset, &value);
  return value;
}

bool canReadDword(uint32_t offset) {
  return offset <= kLastConfigurationDwordOffset && (offset & 3U) == 0;
}

const char *legacyCapabilityName(uint8_t capabilityID) {
  switch (capabilityID) {
  case 0x01:
    return "Power Management";
  case 0x03:
    return "Vital Product Data";
  case 0x05:
    return "MSI";
  case 0x07:
    return "PCI-X";
  case 0x09:
    return "Vendor Specific";
  case 0x10:
    return "PCI Express";
  case 0x11:
    return "MSI-X";
  case 0x13:
    return "Advanced Features";
  default:
    return "Unknown";
  }
}

const char *extendedCapabilityName(uint16_t capabilityID) {
  switch (capabilityID) {
  case 0x0001:
    return "Advanced Error Reporting";
  case 0x0002:
    return "Virtual Channel";
  case 0x0003:
    return "Device Serial Number";
  case 0x0004:
    return "Power Budgeting";
  case 0x000b:
    return "Vendor Specific";
  case 0x000d:
    return "Access Control Services";
  case 0x000e:
    return "Alternative Routing-ID Interpretation";
  case 0x000f:
    return "Address Translation Services";
  case 0x0010:
    return "Single Root I/O Virtualization";
  case 0x0013:
    return "Page Request Interface";
  case 0x0015:
    return "Resizable BAR";
  case 0x0018:
    return "Latency Tolerance Reporting";
  case 0x0019:
    return "Secondary PCI Express";
  case 0x001b:
    return "Process Address Space ID";
  case 0x001d:
    return "Downstream Port Containment";
  case 0x001e:
    return "L1 PM Substates";
  case 0x001f:
    return "Precision Time Measurement";
  case 0x0023:
    return "Designated Vendor-Specific";
  case 0x0025:
    return "Data Link Feature";
  case 0x0026:
    return "Physical Layer 16.0 GT/s";
  default:
    return "Unknown";
  }
}

void logPowerManagement(IOPCIDevice *device, uint16_t offset) {
  const uint16_t capabilities = read16(device, offset + 2);
  const uint16_t controlStatus = read16(device, offset + 4);

  CapabilityLog(
      "PM v%{public}u state D%{public}u, PME enabled %{public}u, "
      "PME status %{public}u, D1 %{public}u, D2 %{public}u, "
      "PME support mask 0x%{public}02x",
      capabilities & 0x7, controlStatus & 0x3,
      (controlStatus >> 8) & 0x1, (controlStatus >> 15) & 0x1,
      (capabilities >> 9) & 0x1, (capabilities >> 10) & 0x1,
      (capabilities >> 11) & 0x1f);
}

void logMSI(IOPCIDevice *device, uint16_t offset) {
  const uint16_t control = read16(device, offset + 2);
  const uint32_t capableVectors = 1U << ((control >> 1) & 0x7);
  const uint32_t enabledVectors = 1U << ((control >> 4) & 0x7);

  CapabilityLog(
      "MSI enabled %{public}u, capable vectors %{public}u, configured "
      "vectors %{public}u, 64-bit %{public}u, per-vector mask %{public}u",
      control & 0x1, capableVectors, enabledVectors, (control >> 7) & 0x1,
      (control >> 8) & 0x1);
}

void logMSIX(IOPCIDevice *device, uint16_t offset) {
  const uint16_t control = read16(device, offset + 2);
  const uint32_t table = read32(device, offset + 4);
  const uint32_t pendingBitArray = read32(device, offset + 8);

  CapabilityLog(
      "MSI-X enabled %{public}u, function mask %{public}u, vectors "
      "%{public}u, table BAR %{public}u offset 0x%{public}x, PBA BAR "
      "%{public}u offset 0x%{public}x",
      (control >> 15) & 0x1, (control >> 14) & 0x1,
      (control & 0x7ff) + 1, table & 0x7, table & ~0x7U,
      pendingBitArray & 0x7, pendingBitArray & ~0x7U);
}

void logPCIExpress(IOPCIDevice *device, uint16_t offset) {
  const uint16_t expressCapabilities = read16(device, offset + 2);
  const uint32_t deviceCapabilities = read32(device, offset + 4);
  const uint16_t deviceControl = read16(device, offset + 8);
  const uint16_t deviceStatus = read16(device, offset + 10);
  const uint32_t linkCapabilities = read32(device, offset + 12);
  const uint16_t linkControl = read16(device, offset + 16);
  const uint16_t linkStatus = read16(device, offset + 18);

  const uint32_t maximumPayloadSupported =
      128U << (deviceCapabilities & 0x7);
  const uint32_t maximumPayloadConfigured =
      128U << ((deviceControl >> 5) & 0x7);
  const uint32_t maximumReadRequest = 128U << ((deviceControl >> 12) & 0x7);

  CapabilityLog(
      "PCIe v%{public}u type 0x%{public}02x, max payload supported "
      "%{public}u bytes, configured %{public}u bytes, max read request "
      "%{public}u bytes, device status 0x%{public}04x",
      expressCapabilities & 0xf, (expressCapabilities >> 4) & 0xf,
      maximumPayloadSupported, maximumPayloadConfigured,
      maximumReadRequest, deviceStatus);
  CapabilityLog(
      "PCIe link maximum speed code %{public}u width x%{public}u, "
      "negotiated speed code %{public}u width x%{public}u, ASPM support "
      "0x%{public}x, link control 0x%{public}04x, training %{public}u, "
      "DLL active %{public}u",
      linkCapabilities & 0xf, (linkCapabilities >> 4) & 0x3f,
      linkStatus & 0xf, (linkStatus >> 4) & 0x3f,
      (linkCapabilities >> 10) & 0x3, linkControl,
      (linkStatus >> 11) & 0x1, (linkStatus >> 13) & 0x1);
}

void logLegacyCapability(IOPCIDevice *device, uint8_t capabilityID,
                         uint16_t offset) {
  switch (capabilityID) {
  case 0x01:
    logPowerManagement(device, offset);
    break;
  case 0x05:
    logMSI(device, offset);
    break;
  case 0x10:
    logPCIExpress(device, offset);
    break;
  case 0x11:
    logMSIX(device, offset);
    break;
  default:
    break;
  }
}

void logAdvancedErrorReporting(IOPCIDevice *device, uint16_t offset) {
  if (!canReadDword(offset + 0x14))
    return;

  const uint32_t uncorrectableStatus = read32(device, offset + 0x04);
  const uint32_t uncorrectableMask = read32(device, offset + 0x08);
  const uint32_t uncorrectableSeverity = read32(device, offset + 0x0c);
  const uint32_t correctableStatus = read32(device, offset + 0x10);
  const uint32_t correctableMask = read32(device, offset + 0x14);

  CapabilityLog(
      "AER uncorrectable status 0x%{public}08x mask 0x%{public}08x "
      "severity 0x%{public}08x, correctable status 0x%{public}08x mask "
      "0x%{public}08x",
      uncorrectableStatus, uncorrectableMask, uncorrectableSeverity,
      correctableStatus, correctableMask);
}

void logDeviceSerialNumber(IOPCIDevice *device, uint16_t offset) {
  if (!canReadDword(offset + 0x08))
    return;

  const uint64_t serialNumber =
      static_cast<uint64_t>(read32(device, offset + 0x04)) |
      (static_cast<uint64_t>(read32(device, offset + 0x08)) << 32);

  CapabilityLog("device serial number 0x%{public}016llx",
                static_cast<unsigned long long>(serialNumber));
}

void logResizableBAR(IOPCIDevice *device, uint16_t offset) {
  if (!canReadDword(offset + 0x08))
    return;

  const uint32_t firstControl = read32(device, offset + 0x08);
  uint32_t entryCount = (firstControl >> 5) & 0x7;

  if (entryCount == 0) {
    CapabilityLog("Resizable BAR reports no entries");
    return;
  }

  CapabilityLog("Resizable BAR entry count %{public}u", entryCount);

  if (entryCount > 6) {
    CapabilityLog("Resizable BAR malformed entry count %{public}u",
                  entryCount);
    entryCount = 6;
  }

  for (uint32_t entry = 0; entry < entryCount; ++entry) {
    const uint32_t capabilityOffset = offset + 0x04 + entry * 8;
    const uint32_t controlOffset = offset + 0x08 + entry * 8;

    if (!canReadDword(capabilityOffset) || !canReadDword(controlOffset)) {
      CapabilityLog("Resizable BAR entry %{public}u exceeds config space",
                    entry);
      break;
    }

    const uint32_t capability =
        read32(device, static_cast<uint16_t>(capabilityOffset));
    const uint32_t control =
        read32(device, static_cast<uint16_t>(controlOffset));
    const uint32_t barIndex = control & 0x7;
    const uint32_t sizeCode = (control >> 8) & 0x3f;

    if (sizeCode <= 43) {
      const uint64_t currentSize = 1ULL << (20 + sizeCode);
      CapabilityLog(
          "Resizable BAR entry %{public}u BAR%{public}u current size "
          "0x%{public}llx, supported size mask 0x%{public}08x",
          entry, barIndex, static_cast<unsigned long long>(currentSize),
          capability >> 4);
    } else {
      CapabilityLog(
          "Resizable BAR entry %{public}u BAR%{public}u invalid size code "
          "%{public}u, supported size mask 0x%{public}08x",
          entry, barIndex, sizeCode, capability >> 4);
    }
  }
}

void logExtendedCapability(IOPCIDevice *device, uint16_t capabilityID,
                           uint16_t offset) {
  switch (capabilityID) {
  case 0x0001:
    logAdvancedErrorReporting(device, offset);
    break;
  case 0x0003:
    logDeviceSerialNumber(device, offset);
    break;
  case 0x0015:
    logResizableBAR(device, offset);
    break;
  default:
    break;
  }
}

void logLegacyCapabilities(IOPCIDevice *device) {
  const uint16_t status = read16(device, 0x06);
  const uint8_t headerType = read8(device, 0x0e) & 0x7f;

  CapabilityLog("PCI header type 0x%{public}02x, status 0x%{public}04x",
                headerType, status);

  if ((status & kPCIStatusCapabilitiesList) == 0) {
    CapabilityLog("PCI legacy capability list is not present");
    return;
  }

  const uint16_t pointerOffset = headerType == 0x02 ? 0x14 : 0x34;
  uint8_t offset = read8(device, pointerOffset);
  bool visited[256]{};

  for (uint32_t count = 0;
       offset != 0 && count < kMaximumLegacyCapabilities; ++count) {
    if (offset < 0x40 || (offset & 0x3) != 0) {
      CapabilityLog("malformed legacy capability offset 0x%{public}02x",
                    offset);
      return;
    }

    if (visited[offset]) {
      CapabilityLog("legacy capability loop at offset 0x%{public}02x",
                    offset);
      return;
    }
    visited[offset] = true;

    const uint8_t capabilityID = read8(device, offset);
    const uint8_t nextOffset = read8(device, offset + 1);

    CapabilityLog(
        "legacy capability id 0x%{public}02x (%{public}s) at "
        "0x%{public}02x, next 0x%{public}02x",
        capabilityID, legacyCapabilityName(capabilityID), offset, nextOffset);
    logLegacyCapability(device, capabilityID, offset);

    if (nextOffset != 0 &&
        (nextOffset < 0x40 || (nextOffset & 0x3) != 0)) {
      CapabilityLog("malformed legacy next offset 0x%{public}02x",
                    nextOffset);
      return;
    }

    offset = nextOffset;
  }

  if (offset != 0)
    CapabilityLog("legacy capability traversal limit reached");
}

void logExtendedCapabilities(IOPCIDevice *device) {
  uint16_t offset = kFirstExtendedCapabilityOffset;
  bool visited[1024]{};

  for (uint32_t count = 0; count < kMaximumExtendedCapabilities; ++count) {
    if (!canReadDword(offset)) {
      CapabilityLog("malformed extended capability offset 0x%{public}03x",
                    offset);
      return;
    }

    const uint32_t visitedIndex = offset >> 2;
    if (visited[visitedIndex]) {
      CapabilityLog("extended capability loop at offset 0x%{public}03x",
                    offset);
      return;
    }
    visited[visitedIndex] = true;

    const uint32_t header = read32(device, offset);
    if (header == 0 || header == 0xffffffff) {
      if (offset == kFirstExtendedCapabilityOffset)
        CapabilityLog("PCI extended capability list is not present");
      return;
    }

    const uint16_t capabilityID = header & 0xffff;
    const uint8_t version = (header >> 16) & 0xf;
    const uint16_t nextOffset = (header >> 20) & 0xfff;

    CapabilityLog(
        "extended capability id 0x%{public}04x (%{public}s) v%{public}u "
        "at 0x%{public}03x, next 0x%{public}03x",
        capabilityID, extendedCapabilityName(capabilityID), version, offset,
        nextOffset);
    logExtendedCapability(device, capabilityID, offset);

    if (nextOffset == 0)
      return;

    if (nextOffset < kFirstExtendedCapabilityOffset ||
        !canReadDword(nextOffset)) {
      CapabilityLog("malformed extended next offset 0x%{public}03x",
                    nextOffset);
      return;
    }

    offset = nextOffset;
  }

  CapabilityLog("extended capability traversal limit reached");
}

} // namespace

void logCapabilities(IOPCIDevice *device) {
  if (!device)
    return;

  logLegacyCapabilities(device);
  logExtendedCapabilities(device);
}

} // namespace PCI
