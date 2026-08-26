#pragma once

#include <DriverKit/IOReturn.h>

class IOPCIDevice;

namespace PCI {

// Enables PCI Memory Space briefly, reads a fixed allowlist of read-only Vega
// 10 status registers, verifies that Bus Lead remains disabled, and restores
// the original command.
kern_return_t probeVega10BootstrapState(IOPCIDevice *device);

} // namespace PCI
