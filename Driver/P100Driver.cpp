#include "PCI/PCIDevice.hpp"
#include "PCI/CapabilityScanner.hpp"
#include "PCI/MMIOProbe.hpp"
#include <DriverKit/IOLib.h>
#include <PCIDriverKit/IOPCIDevice.h>
#include <os/log.h>

#include "P100Driver.h"
#include "P100UserClient.h"
#include "P100Protocol.h"

namespace {

constexpr uint16_t kExpectedVendorID = 0x1002;
constexpr uint16_t kExpectedDeviceID = 0x687f;

#define P100Log(format, ...)                                                   \
  os_log(OS_LOG_DEFAULT, "P100Driver: " format, ##__VA_ARGS__)

} // namespace

struct P100Driver_IVars {
  IOPCIDevice *pciDevice;
};

bool P100Driver::init() {
  if (!super::init())
    return false;

  ivars = IONewZero(P100Driver_IVars, 1);
  if (!ivars)
    return false;

  ivars->pciDevice = nullptr;

  return true;
}

void P100Driver::free() {
  IOSafeDeleteNULL(ivars, P100Driver_IVars, 1);

  super::free();
}

kern_return_t IMPL(P100Driver, Start) {
  kern_return_t ret = Start(provider, SUPERDISPATCH);

  if (ret != kIOReturnSuccess)
    return ret;

  P100Log("Start");

  ivars->pciDevice = OSDynamicCast(IOPCIDevice, provider);

  if (!ivars->pciDevice) {
    P100Log("provider is not an IOPCIDevice");
    return kIOReturnBadArgument;
  }

  ret = ivars->pciDevice->Open(this, 0);

  if (ret != kIOReturnSuccess) {
    P100Log("failed to open PCI device: 0x%{public}x", ret);
    ivars->pciDevice = nullptr;
    return ret;
  }

  PCI::Device pci(ivars->pciDevice);

  const uint16_t vendor = pci.vendorID();
  const uint16_t device = pci.deviceID();

  P100Log("PCI %{public}04x:%{public}04x", vendor, device);

  if (vendor != kExpectedVendorID || device != kExpectedDeviceID) {
    P100Log("refusing unexpected PCI device");
    ivars->pciDevice->Close(this, 0);
    ivars->pciDevice = nullptr;
    return kIOReturnUnsupported;
  }

  PCI::BDF bdf{};

  if (pci.getBDF(bdf) == kIOReturnSuccess) {
    P100Log("BDF %{public}02x:%{public}02x.%{public}x", bdf.bus,
            bdf.device, bdf.function);
  }

  P100DeviceInfo info{};
  ret = CopyDeviceInfo(&info);

  if (ret == kIOReturnSuccess) {
    P100Log("subsystem %{public}04x:%{public}04x, class %{public}06x, "
            "revision %{public}02x", info.subsystemVendorID,
            info.subsystemID, info.classCode, info.revisionID);
    P100Log("PCI command/status %{public}04x/%{public}04x",
            info.command, info.status);

    if (info.linkSpeedResult == kIOReturnSuccess)
      P100Log("link speed enum %{public}u", info.linkSpeed);
    else
      P100Log("link speed unavailable: 0x%{public}x",
              info.linkSpeedResult);

    for (uint32_t index = 0; index < info.barCount; ++index) {
      const P100BARInfo &bar = info.bars[index];

      if (bar.result != kIOReturnSuccess) {
        P100Log("BAR %{public}u unavailable: 0x%{public}x", index,
                bar.result);
        continue;
      }

      if (index == 6)
        P100Log("ROM memory index %{public}u", bar.memoryIndex);
      else
        P100Log("BAR%{public}u size 0x%{public}llx, type 0x%{public}02x, "
                "memory index %{public}u", index,
                static_cast<unsigned long long>(bar.size), bar.type,
                bar.memoryIndex);
    }
  } else {
    P100Log("passive inventory failed: 0x%{public}x", ret);
  }

  uint16_t commandBeforeCapabilityScan = 0xffff;
  ivars->pciDevice->ConfigurationRead16(0x04, &commandBeforeCapabilityScan);
  PCI::logCapabilities(ivars->pciDevice);

  uint16_t commandAfterCapabilityScan = 0xffff;
  ivars->pciDevice->ConfigurationRead16(0x04, &commandAfterCapabilityScan);
  P100Log("passive safety check PCI command before/after "
          "0x%{public}04x/0x%{public}04x",
          commandBeforeCapabilityScan, commandAfterCapabilityScan);

  if (commandAfterCapabilityScan != commandBeforeCapabilityScan) {
    P100Log("passive safety check failed; refusing to publish service");
    ivars->pciDevice->Close(this, 0);
    ivars->pciDevice = nullptr;
    return kIOReturnError;
  }

  ret = PCI::probeVega10BootstrapState(ivars->pciDevice);

  if (ret != kIOReturnSuccess) {
    P100Log("bounded Vega 10 bootstrap report failed: 0x%{public}x", ret);
    ivars->pciDevice->Close(this, 0);
    ivars->pciDevice = nullptr;
    return ret;
  }

  ret = PCI::probeVega10OptionROM(ivars->pciDevice);

  if (ret == kIOReturnUnsupported || ret == kIOReturnNotReady) {
    P100Log("Expansion ROM headers unavailable: 0x%{public}x", ret);
  } else if (ret != kIOReturnSuccess) {
    P100Log("bounded Expansion ROM probe failed: 0x%{public}x", ret);
    ivars->pciDevice->Close(this, 0);
    ivars->pciDevice = nullptr;
    return ret;
  }

  RegisterService();

  return kIOReturnSuccess;
}

kern_return_t IMPL(P100Driver, NewUserClient) {
  if (!userClient)
    return kIOReturnBadArgument;

  *userClient = nullptr;

  if (type != kP100UserClientType)
    return kIOReturnUnsupported;

  IOService *client = nullptr;
  kern_return_t ret = Create(this, "UserClientProperties", &client);

  if (ret != kIOReturnSuccess)
    return ret;

  *userClient = OSDynamicCast(P100UserClient, client);

  if (!*userClient) {
    OSSafeReleaseNULL(client);
    return kIOReturnError;
  }

  return kIOReturnSuccess;
}

kern_return_t P100Driver::CopyDeviceInfo(P100DeviceInfo *info) {
  if (!info)
    return kIOReturnBadArgument;

  if (!ivars || !ivars->pciDevice)
    return kIOReturnNotReady;

  *info = {};
  info->protocolVersion = kP100ProtocolVersion;
  info->structSize = sizeof(*info);
  info->barCount = kP100BARCount;

  uint32_t identity = 0xffffffff;
  ivars->pciDevice->ConfigurationRead32(0x00, &identity);
  info->vendorID = identity & 0xffff;
  info->deviceID = identity >> 16;

  if (info->vendorID != kExpectedVendorID ||
      info->deviceID != kExpectedDeviceID)
    return kIOReturnUnsupported;

  uint32_t commandStatus = 0xffffffff;
  ivars->pciDevice->ConfigurationRead32(0x04, &commandStatus);
  info->command = commandStatus & 0xffff;
  info->status = commandStatus >> 16;

  uint32_t classRevision = 0xffffffff;
  ivars->pciDevice->ConfigurationRead32(0x08, &classRevision);
  info->revisionID = classRevision & 0xff;
  info->classCode = (classRevision >> 8) & 0x00ffffff;

  uint32_t subsystem = 0xffffffff;
  ivars->pciDevice->ConfigurationRead32(0x2c, &subsystem);
  info->subsystemVendorID = subsystem & 0xffff;
  info->subsystemID = subsystem >> 16;

  uint8_t bus = 0;
  uint8_t device = 0;
  uint8_t function = 0;
  kern_return_t ret =
      ivars->pciDevice->GetBusDeviceFunction(&bus, &device, &function);
  info->bdfResult = static_cast<uint32_t>(ret);
  info->bus = bus;
  info->device = device;
  info->function = function;

  IOPCILinkSpeed linkSpeed = static_cast<IOPCILinkSpeed>(0);
  ret = ivars->pciDevice->GetLinkSpeed(&linkSpeed);
  info->linkSpeedResult = static_cast<uint32_t>(ret);
  info->linkSpeed = static_cast<uint32_t>(linkSpeed);

  for (uint8_t barIndex = 0; barIndex < kP100BARCount; ++barIndex) {
    P100BARInfo &bar = info->bars[barIndex];
    bar.barIndex = barIndex;
    bar.memoryIndex = 0xff;
    bar.type = 0xff;

    ret = ivars->pciDevice->GetBARInfo(barIndex, &bar.memoryIndex,
                                       &bar.size, &bar.type);
    bar.result = static_cast<uint32_t>(ret);
  }

  return kIOReturnSuccess;
}

kern_return_t IMPL(P100Driver, Stop) {
  P100Log("Stop");

  if (ivars->pciDevice) {
    ivars->pciDevice->Close(this, 0);
    ivars->pciDevice = nullptr;
  }

  return Stop(provider, SUPERDISPATCH);
}
