#ifndef P100CapabilityScanner_hpp
#define P100CapabilityScanner_hpp

class IOPCIDevice;

namespace PCI {

void logCapabilities(IOPCIDevice *device);

} // namespace PCI

#endif
