#include "PCI/PCIDevice.hpp"
#include <DriverKit/IOLib.h>
#include <PCIDriverKit/IOPCIDevice.h>

#include "P100Driver.h"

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

  IOLog("P100Driver: Start\n");

  ivars->pciDevice = OSDynamicCast(IOPCIDevice, provider);

  if (!ivars->pciDevice) {
    IOLog("P100Driver: provider is not an IOPCIDevice\n");
    return kIOReturnBadArgument;
  }

  ret = ivars->pciDevice->Open(this, 0);

  if (ret != kIOReturnSuccess) {
    IOLog("P100Driver: failed to open PCI device: 0x%x\n", ret);
    ivars->pciDevice = nullptr;
    return ret;
  }

  PCI::Device pci(ivars->pciDevice);

  const uint16_t vendor = pci.vendorID();
  const uint16_t device = pci.deviceID();

  IOLog("P100Driver: PCI %04x:%04x\n", vendor, device);

  PCI::BDF bdf{};

  if (pci.getBDF(bdf) == kIOReturnSuccess) {
    IOLog("P100Driver: BDF %02x:%02x.%x\n", bdf.bus, bdf.device, bdf.function);
  }

  RegisterService();

  return kIOReturnSuccess;
}
kern_return_t IMPL(P100Driver, Stop) {
  IOLog("P100Driver: Stop\n");

  if (ivars->pciDevice) {
    ivars->pciDevice->Close(this, 0);
    ivars->pciDevice = nullptr;
  }

  return Stop(provider, SUPERDISPATCH);
}
