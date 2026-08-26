#include "MMIOProbe.hpp"

#include <PCIDriverKit/IOPCIDevice.h>
#include <PCIDriverKit/IOPCIFamilyDefinitions.h>
#include <os/log.h>

#include <stddef.h>
#include <stdint.h>

namespace PCI {
namespace {

#define P100ProbeLog(format, ...)                                              \
  os_log(OS_LOG_DEFAULT, "P100Driver: active probe: " format, ##__VA_ARGS__)

// Register bases and offsets come from AMD's Vega 10 SOC15 register headers.
// They are DWORD addresses; IOPCIDevice::MemoryRead32 expects byte offsets.
constexpr uint32_t kNBIOBaseSegment2 = 0x0d20;
constexpr uint32_t kGCBaseSegment0 = 0x2000;
constexpr uint32_t kSDMA0BaseSegment0 = 0x1260;
constexpr uint32_t kSDMA1BaseSegment0 = 0x1460;

constexpr uint64_t registerByteOffset(uint32_t base, uint32_t reg) {
  return 4ULL * (static_cast<uint64_t>(base) + reg);
}

struct ReadOnlyRegister {
  const char *name;
  uint64_t byteOffset;
};

// Linux AMDGPU exposes the GC and SDMA entries below through its explicit safe
// read allowlist. RCC_CONFIG_MEMSIZE is the NBIO source used by AMDGPU to size
// VRAM. None of these entries is a read-to-clear register.
constexpr ReadOnlyRegister kStatusRegisters[] = {
    {"RCC_CONFIG_MEMSIZE",
     registerByteOffset(kNBIOBaseSegment2, 0x00c3)},
    {"GB_ADDR_CONFIG", registerByteOffset(kGCBaseSegment0, 0x063e)},
    {"GRBM_STATUS2", registerByteOffset(kGCBaseSegment0, 0x0002)},
    {"GRBM_STATUS", registerByteOffset(kGCBaseSegment0, 0x0004)},
    {"GRBM_STATUS_SE0", registerByteOffset(kGCBaseSegment0, 0x0005)},
    {"GRBM_STATUS_SE1", registerByteOffset(kGCBaseSegment0, 0x0006)},
    {"GRBM_STATUS_SE2", registerByteOffset(kGCBaseSegment0, 0x000e)},
    {"GRBM_STATUS_SE3", registerByteOffset(kGCBaseSegment0, 0x000f)},
    {"CP_CPC_STATUS", registerByteOffset(kGCBaseSegment0, 0x0084)},
    {"CP_CPC_BUSY_STAT", registerByteOffset(kGCBaseSegment0, 0x0085)},
    {"CP_CPC_STALLED_STAT1", registerByteOffset(kGCBaseSegment0, 0x0086)},
    {"CP_CPF_STATUS", registerByteOffset(kGCBaseSegment0, 0x0087)},
    {"CP_CPF_BUSY_STAT", registerByteOffset(kGCBaseSegment0, 0x0088)},
    {"CP_CPF_STALLED_STAT1", registerByteOffset(kGCBaseSegment0, 0x0089)},
    {"CP_STALLED_STAT3", registerByteOffset(kGCBaseSegment0, 0x019c)},
    {"CP_STALLED_STAT1", registerByteOffset(kGCBaseSegment0, 0x019d)},
    {"CP_STALLED_STAT2", registerByteOffset(kGCBaseSegment0, 0x019e)},
    {"CP_STAT", registerByteOffset(kGCBaseSegment0, 0x01a0)},
    {"SDMA0_STATUS_REG", registerByteOffset(kSDMA0BaseSegment0, 0x0025)},
    {"SDMA1_STATUS_REG", registerByteOffset(kSDMA1BaseSegment0, 0x0025)},
};

constexpr size_t kStatusRegisterCount =
    sizeof(kStatusRegisters) / sizeof(kStatusRegisters[0]);
constexpr uint64_t kMinimumBAR5Size =
    registerByteOffset(kGCBaseSegment0, 0x063e) + sizeof(uint32_t);
constexpr uint32_t kExpectedVega64VRAMMiB = 8192;
constexpr uint32_t kVega10GoldenGBAddrConfig = 0x2a114042;

constexpr uint16_t kFirstExtendedCapabilityOffset = 0x100;
constexpr uint16_t kLastConfigurationDwordOffset = 0xffc;
constexpr uint16_t kAdvancedErrorReportingCapabilityID = 0x0001;
constexpr uint32_t kMaximumExtendedCapabilities = 256;
constexpr uint16_t kPCIStatusDataParityDetected = 0x0100;
constexpr uint16_t kPCIStatusErrorMask =
    kPCIStatusDataParityDetected | kIOPCIStatusTargetAbortCapable |
    kIOPCIStatusTargetAbortActive | kIOPCIStatusLeadAbortActive |
    kIOPCIStatusSERRActive | kIOPCIStatusParityErrActive;

constexpr uint32_t kExpansionROMEnable = 0x00000001;
constexpr uint32_t kExpansionROMAddressMask = 0xfffff800;
constexpr uint16_t kPCIROMHeaderSignature = 0xaa55;
constexpr uint32_t kPCIDataStructureSignature = 0x52494350;
constexpr uint32_t kATOMSignature = 0x4d4f5441;
constexpr uint32_t kMOTASignature = 0x41544f4d;
constexpr uint64_t kROMImageSizeOffset = 0x02;
constexpr uint64_t kPCIDataStructurePointerOffset = 0x18;
constexpr uint64_t kATOMROMHeaderPointerOffset = 0x48;
constexpr uint32_t kROMPointerAddressSpace = 0x10000;
constexpr uint16_t kMinimumPCIDataStructureSize = 0x18;
constexpr uint16_t kMinimumATOMROMHeaderSize = 0x24;

constexpr uint16_t kExpectedVendorID = 0x1002;
constexpr uint16_t kExpectedDeviceID = 0x687f;

struct AERSnapshot {
  bool present;
  uint16_t offset;
  uint32_t uncorrectableStatus;
  uint32_t uncorrectableMask;
  uint32_t uncorrectableSeverity;
  uint32_t correctableStatus;
  uint32_t correctableMask;
};

struct OptionROMHeaders {
  uint16_t signature;
  uint8_t legacyImageSize512;
  uint16_t pciDataOffset;
  uint32_t pciDataSignature;
  uint16_t pciVendorID;
  uint16_t pciDeviceID;
  uint16_t pciDataLength;
  uint8_t pciDataRevision;
  uint32_t pciClassCode;
  uint16_t pciImageSize512;
  uint16_t pciCodeRevision;
  uint8_t pciCodeType;
  uint8_t pciIndicator;
  uint16_t atomHeaderOffset;
  uint16_t atomHeaderSize;
  uint8_t atomFormatRevision;
  uint8_t atomContentRevision;
  uint32_t atomSignature;
  uint16_t atomSubsystemVendorID;
  uint16_t atomSubsystemID;
  uint16_t atomMasterCommandTableOffset;
  uint16_t atomMasterDataTableOffset;
};

bool canReadConfigurationDword(uint32_t offset) {
  return offset <= kLastConfigurationDwordOffset && (offset & 3U) == 0;
}

void copyAERSnapshot(IOPCIDevice *device, AERSnapshot *snapshot) {
  *snapshot = {};

  uint16_t offset = kFirstExtendedCapabilityOffset;
  bool visited[1024]{};

  for (uint32_t count = 0; count < kMaximumExtendedCapabilities; ++count) {
    if (!canReadConfigurationDword(offset))
      return;

    const uint32_t visitedIndex = offset >> 2;
    if (visited[visitedIndex])
      return;
    visited[visitedIndex] = true;

    uint32_t header = 0xffffffff;
    device->ConfigurationRead32(offset, &header);

    if (header == 0 || header == 0xffffffff)
      return;

    const uint16_t capabilityID = header & 0xffff;

    if (capabilityID == kAdvancedErrorReportingCapabilityID) {
      if (!canReadConfigurationDword(offset + kIOPCIAERCapCorErrMaskOffset))
        return;

      snapshot->present = true;
      snapshot->offset = offset;
      device->ConfigurationRead32(offset + kIOPCIAERCapUncErrStatusOffset,
                                  &snapshot->uncorrectableStatus);
      device->ConfigurationRead32(offset + kIOPCIAERCapUncErrMaskOffset,
                                  &snapshot->uncorrectableMask);
      device->ConfigurationRead32(offset + kIOPCIAERCapUncErrSeverityOffset,
                                  &snapshot->uncorrectableSeverity);
      device->ConfigurationRead32(offset + kIOPCIAERCapCorErrStatusOffset,
                                  &snapshot->correctableStatus);
      device->ConfigurationRead32(offset + kIOPCIAERCapCorErrMaskOffset,
                                  &snapshot->correctableMask);
      return;
    }

    const uint16_t nextOffset = (header >> 20) & 0x0fff;
    if (nextOffset == 0 || !canReadConfigurationDword(nextOffset) ||
        nextOffset < kFirstExtendedCapabilityOffset)
      return;

    offset = nextOffset;
  }
}

bool validateAERTransition(const AERSnapshot &before,
                           const AERSnapshot &after) {
  if (!before.present && !after.present) {
    P100ProbeLog("AER capability not exposed");
    return true;
  }

  if (!before.present || !after.present || before.offset != after.offset) {
    P100ProbeLog("AER capability changed during probe");
    return false;
  }

  P100ProbeLog(
      "AER before/after uncorrectable 0x%{public}08x/0x%{public}08x, "
      "correctable 0x%{public}08x/0x%{public}08x",
      before.uncorrectableStatus, after.uncorrectableStatus,
      before.correctableStatus, after.correctableStatus);

  const bool configurationUnchanged =
      before.uncorrectableMask == after.uncorrectableMask &&
      before.uncorrectableSeverity == after.uncorrectableSeverity &&
      before.correctableMask == after.correctableMask;
  const uint32_t newUncorrectable =
      after.uncorrectableStatus & ~before.uncorrectableStatus;
  const uint32_t newCorrectable =
      after.correctableStatus & ~before.correctableStatus;

  if (!configurationUnchanged || newUncorrectable != 0 ||
      newCorrectable != 0) {
    P100ProbeLog(
        "AER safety check failed, new uncorrectable 0x%{public}08x, "
        "new correctable 0x%{public}08x",
        newUncorrectable, newCorrectable);
    return false;
  }

  return true;
}

bool canReadROMRange(uint32_t offset, uint32_t length) {
  return length != 0 && offset < kROMPointerAddressSpace &&
         length <= kROMPointerAddressSpace - offset;
}

uint32_t readROMDwordAsBytes(IOPCIDevice *device, uint8_t memoryIndex,
                             uint32_t offset) {
  uint32_t value = 0;

  for (uint32_t byteIndex = 0; byteIndex < sizeof(value); ++byteIndex) {
    uint8_t byte = 0xff;
    device->MemoryRead8(memoryIndex, offset + byteIndex, &byte);
    value |= static_cast<uint32_t>(byte) << (byteIndex * 8);
  }

  return value;
}

bool readOptionROMHeaders(IOPCIDevice *device, uint8_t memoryIndex,
                          OptionROMHeaders *headers) {
  *headers = {};

  device->MemoryRead16(memoryIndex, 0, &headers->signature);
  device->MemoryRead8(memoryIndex, kROMImageSizeOffset,
                      &headers->legacyImageSize512);
  device->MemoryRead16(memoryIndex, kPCIDataStructurePointerOffset,
                       &headers->pciDataOffset);
  device->MemoryRead16(memoryIndex, kATOMROMHeaderPointerOffset,
                       &headers->atomHeaderOffset);

  if (headers->signature != kPCIROMHeaderSignature) {
    P100ProbeLog("Expansion ROM signature is 0x%{public}04x, expected "
                 "0x%{public}04x",
                 headers->signature, kPCIROMHeaderSignature);
    return false;
  }

  if ((headers->pciDataOffset & 1U) != 0 ||
      !canReadROMRange(headers->pciDataOffset,
                       kMinimumPCIDataStructureSize)) {
    P100ProbeLog("refusing invalid PCIR offset 0x%{public}04x",
                 headers->pciDataOffset);
    return false;
  }

  const uint32_t pci = headers->pciDataOffset;
  headers->pciDataSignature =
      readROMDwordAsBytes(device, memoryIndex, pci);
  device->MemoryRead16(memoryIndex, pci + 0x04, &headers->pciVendorID);
  device->MemoryRead16(memoryIndex, pci + 0x06, &headers->pciDeviceID);
  device->MemoryRead16(memoryIndex, pci + 0x0a, &headers->pciDataLength);
  device->MemoryRead8(memoryIndex, pci + 0x0c, &headers->pciDataRevision);

  const uint32_t classAndRevision =
      readROMDwordAsBytes(device, memoryIndex, pci + 0x0c);
  headers->pciClassCode = (classAndRevision >> 8) & 0x00ffffff;

  device->MemoryRead16(memoryIndex, pci + 0x10,
                       &headers->pciImageSize512);
  device->MemoryRead16(memoryIndex, pci + 0x12,
                       &headers->pciCodeRevision);
  device->MemoryRead8(memoryIndex, pci + 0x14, &headers->pciCodeType);
  device->MemoryRead8(memoryIndex, pci + 0x15, &headers->pciIndicator);

  if (headers->pciDataSignature != kPCIDataStructureSignature ||
      headers->pciDataLength < kMinimumPCIDataStructureSize ||
      headers->pciVendorID != kExpectedVendorID ||
      headers->pciDeviceID != kExpectedDeviceID) {
    P100ProbeLog("invalid PCIR header signature/length/identity "
                 "0x%{public}08x/%{public}u/%{public}04x:%{public}04x",
                 headers->pciDataSignature, headers->pciDataLength,
                 headers->pciVendorID, headers->pciDeviceID);
    return false;
  }

  if ((headers->atomHeaderOffset & 1U) != 0 ||
      !canReadROMRange(headers->atomHeaderOffset,
                       kMinimumATOMROMHeaderSize)) {
    P100ProbeLog("refusing invalid ATOM header offset 0x%{public}04x",
                 headers->atomHeaderOffset);
    return false;
  }

  const uint32_t atom = headers->atomHeaderOffset;
  device->MemoryRead16(memoryIndex, atom, &headers->atomHeaderSize);
  device->MemoryRead8(memoryIndex, atom + 0x02,
                      &headers->atomFormatRevision);
  device->MemoryRead8(memoryIndex, atom + 0x03,
                      &headers->atomContentRevision);
  headers->atomSignature =
      readROMDwordAsBytes(device, memoryIndex, atom + 0x04);
  device->MemoryRead16(memoryIndex, atom + 0x18,
                       &headers->atomSubsystemVendorID);
  device->MemoryRead16(memoryIndex, atom + 0x1a,
                       &headers->atomSubsystemID);
  device->MemoryRead16(memoryIndex, atom + 0x1e,
                       &headers->atomMasterCommandTableOffset);
  device->MemoryRead16(memoryIndex, atom + 0x20,
                       &headers->atomMasterDataTableOffset);

  if (headers->atomHeaderSize < kMinimumATOMROMHeaderSize ||
      (headers->atomSignature != kATOMSignature &&
       headers->atomSignature != kMOTASignature)) {
    P100ProbeLog("invalid ATOM header size/signature %{public}u/"
                 "0x%{public}08x",
                 headers->atomHeaderSize, headers->atomSignature);
    return false;
  }

  return true;
}

} // namespace

kern_return_t probeVega10BootstrapState(IOPCIDevice *device) {
  if (!device)
    return kIOReturnBadArgument;

  uint8_t memoryIndex = 0xff;
  uint64_t barSize = 0;
  uint8_t barType = 0xff;
  kern_return_t ret = device->GetBARInfo(kPCIMemoryRangeBAR5, &memoryIndex,
                                         &barSize, &barType);

  if (ret != kIOReturnSuccess) {
    P100ProbeLog("BAR5 lookup failed: 0x%{public}x", ret);
    return ret;
  }

  if (barType != kPCIBARTypeM32 || barSize < kMinimumBAR5Size) {
    P100ProbeLog("refusing unexpected BAR5 type/size 0x%{public}02x/"
                 "0x%{public}llx",
                 barType, static_cast<unsigned long long>(barSize));
    return kIOReturnUnsupported;
  }

  uint16_t originalCommand = 0xffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetCommand,
                              &originalCommand);

  uint16_t pciStatusBefore = 0xffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetStatus,
                              &pciStatusBefore);

  AERSnapshot aerBefore{};
  copyAERSnapshot(device, &aerBefore);

  // This milestone is valid only from the exact passive state measured during
  // inventory. In particular, it never accepts or enables Bus Lead (DMA).
  if (originalCommand == 0xffff ||
      (originalCommand & (kIOPCICommandMemorySpace | kIOPCICommandBusLead))) {
    P100ProbeLog("refusing initial PCI command 0x%{public}04x",
                 originalCommand);
    return kIOReturnNotPermitted;
  }

  const uint16_t enabledCommand =
      originalCommand | kIOPCICommandMemorySpace;
  device->ConfigurationWrite16(kIOPCIConfigurationOffsetCommand,
                               enabledCommand);

  uint16_t commandWhileEnabled = 0xffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetCommand,
                              &commandWhileEnabled);

  uint32_t values[kStatusRegisterCount]{};
  const bool enableVerified =
      commandWhileEnabled == enabledCommand &&
      (commandWhileEnabled & kIOPCICommandBusLead) == 0;

  if (enableVerified) {
    for (size_t index = 0; index < kStatusRegisterCount; ++index) {
      values[index] = 0xffffffff;
      device->MemoryRead32(memoryIndex, kStatusRegisters[index].byteOffset,
                           &values[index]);
    }
  }

  // Restore immediately. This happens before evaluating the observed value so
  // every normal control-flow path attempts restoration.
  device->ConfigurationWrite16(kIOPCIConfigurationOffsetCommand,
                               originalCommand);

  uint16_t restoredCommand = 0xffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetCommand,
                              &restoredCommand);

  uint16_t pciStatusAfter = 0xffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetStatus,
                              &pciStatusAfter);

  AERSnapshot aerAfter{};
  copyAERSnapshot(device, &aerAfter);

  P100ProbeLog("Memory Space transition 0x%{public}04x -> "
               "0x%{public}04x -> 0x%{public}04x",
               originalCommand, commandWhileEnabled, restoredCommand);

  if (!enableVerified) {
    P100ProbeLog("enable verification failed");
    return kIOReturnError;
  }

  if (restoredCommand != originalCommand) {
    P100ProbeLog("restore verification failed");
    return kIOReturnError;
  }

  P100ProbeLog("PCI status before/after 0x%{public}04x/0x%{public}04x",
               pciStatusBefore, pciStatusAfter);

  const uint16_t newPCIStatusErrors =
      (pciStatusAfter & ~pciStatusBefore) & kPCIStatusErrorMask;
  if (newPCIStatusErrors != 0) {
    P100ProbeLog("PCI status safety check failed, new errors "
                 "0x%{public}04x",
                 newPCIStatusErrors);
    return kIOReturnIOError;
  }

  if (!validateAERTransition(aerBefore, aerAfter))
    return kIOReturnIOError;

  for (size_t index = 0; index < kStatusRegisterCount; ++index) {
    P100ProbeLog("BAR5 %{public}s [0x%{public}04llx] = 0x%{public}08x",
                 kStatusRegisters[index].name,
                 static_cast<unsigned long long>(
                     kStatusRegisters[index].byteOffset),
                 values[index]);

    if (values[index] == 0xffffffff) {
      P100ProbeLog("MMIO read failed for %{public}s",
                   kStatusRegisters[index].name);
      return kIOReturnIOError;
    }
  }

  const uint32_t vramSizeMiB = values[0];
  if (vramSizeMiB == kExpectedVega64VRAMMiB) {
    P100ProbeLog("VRAM size %{public}u MiB matches Vega 64", vramSizeMiB);
  } else {
    P100ProbeLog("VRAM size register reports %{public}u MiB; expected "
                 "%{public}u MiB for Vega 64",
                 vramSizeMiB, kExpectedVega64VRAMMiB);
  }

  const uint32_t gbAddrConfig = values[1];
  if (gbAddrConfig == kVega10GoldenGBAddrConfig) {
    P100ProbeLog("GB_ADDR_CONFIG matches Vega 10 golden value");
  } else {
    P100ProbeLog("GB_ADDR_CONFIG differs from Vega 10 golden "
                 "0x%{public}08x",
                 kVega10GoldenGBAddrConfig);
  }

  P100ProbeLog("bounded Vega 10 bootstrap report passed (%{public}zu "
               "read-only MMIO registers)",
               kStatusRegisterCount);
  return kIOReturnSuccess;
}

kern_return_t probeVega10OptionROM(IOPCIDevice *device) {
  if (!device)
    return kIOReturnBadArgument;

  uint8_t memoryIndex = 0xff;
  uint64_t ignoredSize = 0;
  uint8_t ignoredType = 0xff;
  kern_return_t ret = device->GetBARInfo(
      kPCIMemoryRangeExpansionROM, &memoryIndex, &ignoredSize, &ignoredType);

  if (ret != kIOReturnSuccess || memoryIndex == 0xff) {
    P100ProbeLog("Expansion ROM lookup unavailable: 0x%{public}x", ret);
    return kIOReturnUnsupported;
  }

  uint16_t originalCommand = 0xffff;
  uint16_t pciStatusBefore = 0xffff;
  uint32_t originalROMBAR = 0xffffffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetCommand,
                              &originalCommand);
  device->ConfigurationRead16(kIOPCIConfigurationOffsetStatus,
                              &pciStatusBefore);
  device->ConfigurationRead32(kIOPCIConfigurationOffsetExpansionROMBase,
                              &originalROMBAR);

  AERSnapshot aerBefore{};
  copyAERSnapshot(device, &aerBefore);

  if (originalCommand == 0xffff || originalROMBAR == 0xffffffff ||
      (originalCommand & (kIOPCICommandMemorySpace | kIOPCICommandBusLead)) ||
      (originalROMBAR & kExpansionROMEnable)) {
    P100ProbeLog("refusing initial ROM state command/BAR "
                 "0x%{public}04x/0x%{public}08x",
                 originalCommand, originalROMBAR);
    return kIOReturnNotPermitted;
  }

  if ((originalROMBAR & kExpansionROMAddressMask) == 0) {
    P100ProbeLog("Expansion ROM has no pre-assigned address; skipping");
    return kIOReturnNotReady;
  }

  const uint32_t enabledROMBAR = originalROMBAR | kExpansionROMEnable;
  const uint16_t enabledCommand =
      originalCommand | kIOPCICommandMemorySpace;

  // Program the enable bit while global Memory Space is still disabled, then
  // expose the decoder for only the bounded reads below.
  device->ConfigurationWrite32(kIOPCIConfigurationOffsetExpansionROMBase,
                               enabledROMBAR);
  device->ConfigurationWrite16(kIOPCIConfigurationOffsetCommand,
                               enabledCommand);

  uint16_t commandWhileEnabled = 0xffff;
  uint32_t romBARWhileEnabled = 0xffffffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetCommand,
                              &commandWhileEnabled);
  device->ConfigurationRead32(kIOPCIConfigurationOffsetExpansionROMBase,
                              &romBARWhileEnabled);

  const bool enableVerified =
      commandWhileEnabled == enabledCommand &&
      romBARWhileEnabled == enabledROMBAR &&
      (commandWhileEnabled & kIOPCICommandBusLead) == 0;

  OptionROMHeaders headers{};
  bool headersValid = false;
  if (enableVerified)
    headersValid = readOptionROMHeaders(device, memoryIndex, &headers);

  // Remove global decode first, then restore the ROM BAR exactly. No ROM or
  // GPU aperture remains exposed while configuration restoration is checked.
  device->ConfigurationWrite16(kIOPCIConfigurationOffsetCommand,
                               originalCommand);
  device->ConfigurationWrite32(kIOPCIConfigurationOffsetExpansionROMBase,
                               originalROMBAR);

  uint16_t restoredCommand = 0xffff;
  uint32_t restoredROMBAR = 0xffffffff;
  uint16_t pciStatusAfter = 0xffff;
  device->ConfigurationRead16(kIOPCIConfigurationOffsetCommand,
                              &restoredCommand);
  device->ConfigurationRead32(kIOPCIConfigurationOffsetExpansionROMBase,
                              &restoredROMBAR);
  device->ConfigurationRead16(kIOPCIConfigurationOffsetStatus,
                              &pciStatusAfter);

  AERSnapshot aerAfter{};
  copyAERSnapshot(device, &aerAfter);

  P100ProbeLog("Expansion ROM command transition 0x%{public}04x -> "
               "0x%{public}04x -> 0x%{public}04x",
               originalCommand, commandWhileEnabled, restoredCommand);
  P100ProbeLog("Expansion ROM BAR transition 0x%{public}08x -> "
               "0x%{public}08x -> 0x%{public}08x",
               originalROMBAR, romBARWhileEnabled, restoredROMBAR);

  if (!enableVerified || restoredCommand != originalCommand ||
      restoredROMBAR != originalROMBAR) {
    P100ProbeLog("Expansion ROM enable/restore verification failed");
    return kIOReturnError;
  }

  P100ProbeLog("Expansion ROM PCI status before/after "
               "0x%{public}04x/0x%{public}04x",
               pciStatusBefore, pciStatusAfter);

  const uint16_t newPCIStatusErrors =
      (pciStatusAfter & ~pciStatusBefore) & kPCIStatusErrorMask;
  if (newPCIStatusErrors != 0 ||
      !validateAERTransition(aerBefore, aerAfter)) {
    P100ProbeLog("Expansion ROM PCI/AER safety check failed");
    return kIOReturnIOError;
  }

  if (!headersValid)
    return kIOReturnUnsupported;

  P100ProbeLog("Expansion ROM header 0x%{public}04x, legacy image "
               "%{public}u bytes, PCIR offset 0x%{public}04x",
               headers.signature,
               static_cast<uint32_t>(headers.legacyImageSize512) * 512,
               headers.pciDataOffset);
  P100ProbeLog("PCIR %{public}04x:%{public}04x, class %{public}06x, "
               "revision %{public}u, image %{public}u bytes, code "
               "type 0x%{public}02x, indicator 0x%{public}02x",
               headers.pciVendorID, headers.pciDeviceID,
               headers.pciClassCode, headers.pciDataRevision,
               static_cast<uint32_t>(headers.pciImageSize512) * 512,
               headers.pciCodeType, headers.pciIndicator);
  P100ProbeLog("ATOM header offset 0x%{public}04x, size %{public}u, "
               "revision %{public}u.%{public}u, subsystem "
               "%{public}04x:%{public}04x",
               headers.atomHeaderOffset, headers.atomHeaderSize,
               headers.atomFormatRevision, headers.atomContentRevision,
               headers.atomSubsystemVendorID, headers.atomSubsystemID);
  P100ProbeLog("ATOM master command/data offsets "
               "0x%{public}04x/0x%{public}04x",
               headers.atomMasterCommandTableOffset,
               headers.atomMasterDataTableOffset);
  P100ProbeLog("bounded Vega 10 Expansion ROM header probe passed");

  return kIOReturnSuccess;
}

} // namespace PCI
