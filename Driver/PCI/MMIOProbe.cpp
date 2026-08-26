#include "MMIOProbe.hpp"

#include <PCIDriverKit/IOPCIDevice.h>
#include <PCIDriverKit/IOPCIFamilyDefinitions.h>
#include <os/log.h>

namespace PCI {
namespace {

#define P100ProbeLog(format, ...)                                              \
  os_log(OS_LOG_DEFAULT, "P100Driver: active probe: " format, ##__VA_ARGS__)

constexpr uint64_t kMinimumBAR5Size = 0x8014;

struct ReadOnlyRegister {
  const char *name;
  uint64_t byteOffset;
};

// AMD's GC 9.0 register definitions place the GRBM block at BAR5 byte address
// 0x8000. Linux also exposes these two registers through its explicit safe
// userspace-read allowlist. Neither register is an interrupt/status-clear
// register and this probe never writes BAR memory.
constexpr ReadOnlyRegister kStatusRegisters[] = {
    {"GRBM_STATUS2", 0x8008},
    {"GRBM_STATUS", 0x8010},
};

} // namespace

kern_return_t probeBAR5Status(IOPCIDevice *device) {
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

  uint32_t values[sizeof(kStatusRegisters) / sizeof(kStatusRegisters[0])] = {};
  const bool enableVerified =
      commandWhileEnabled == enabledCommand &&
      (commandWhileEnabled & kIOPCICommandBusLead) == 0;

  if (enableVerified) {
    for (size_t index = 0;
         index < sizeof(kStatusRegisters) / sizeof(kStatusRegisters[0]);
         ++index) {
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

  for (size_t index = 0;
       index < sizeof(kStatusRegisters) / sizeof(kStatusRegisters[0]);
       ++index) {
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

  P100ProbeLog("bounded BAR5 status probe passed");
  return kIOReturnSuccess;
}

} // namespace PCI
