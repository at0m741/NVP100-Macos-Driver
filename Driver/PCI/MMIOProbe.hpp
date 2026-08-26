#pragma once

#include <DriverKit/IOReturn.h>

class IOPCIDevice;

namespace PCI {

// Enables PCI Memory Space briefly, reads a fixed allowlist of read-only Vega
// 10 status registers, verifies that Bus Lead remains disabled, and restores
// the original command.
kern_return_t probeVega10BootstrapState(IOPCIDevice *device);

// Enables only the pre-assigned PCI Expansion ROM aperture, reads the fixed
// PCI/ATOM header fields needed to identify the board image, then disables the
// aperture and verifies PCI/AER state. It never writes GPU MMIO or ROM data.
kern_return_t probeVega10OptionROM(IOPCIDevice *device);

} // namespace PCI
