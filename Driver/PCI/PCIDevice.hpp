#pragma once

#include <DriverKit/IOReturn.h>
#include <PCIDriverKit/IOPCIDevice.h>
#include <stdint.h>

namespace PCI {

struct BDF {
  uint8_t bus;
  uint8_t device;
  uint8_t function;
};

class Device {
public:
  explicit Device(IOPCIDevice *device);

  uint16_t vendorID() const;
  uint16_t deviceID() const;

  kern_return_t getBDF(BDF &bdf) const;

private:
  IOPCIDevice *device_;
};

} // namespace PCI
