#include "PCIDevice.hpp"

namespace PCI {

static constexpr uint64_t kVendorIDOffset = 0x00;
static constexpr uint64_t kDeviceIDOffset = 0x02;

Device::Device(IOPCIDevice *device) : device_(device) {}

uint16_t Device::vendorID() const {
  uint16_t value = 0xffff;

  device_->ConfigurationRead16(kVendorIDOffset, &value);

  return value;
}

uint16_t Device::deviceID() const {
  uint16_t value = 0xffff;

  device_->ConfigurationRead16(kDeviceIDOffset, &value);

  return value;
}

kern_return_t Device::getBDF(BDF &bdf) const {
  return device_->GetBusDeviceFunction(&bdf.bus, &bdf.device, &bdf.function);
}

} // namespace PCI
