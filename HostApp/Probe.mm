#include "Probe.h"

#include <IOKit/IOKitLib.h>
#include <mach/mach.h>

#include <cstdio>

#include "P100Protocol.h"

namespace {

const char *BARTypeName(uint8_t type)
{
    switch (type) {
    case 0x00:
        return "memory32";
    case 0x01:
        return "io";
    case 0x04:
        return "memory64";
    case 0x08:
        return "memory32-prefetchable";
    case 0x0c:
        return "memory64-prefetchable";
    default:
        return "unknown";
    }
}

const char *LinkSpeedName(uint32_t speed)
{
    switch (speed) {
    case 1:
        return "2.5 GT/s (Gen 1)";
    case 2:
        return "5.0 GT/s (Gen 2)";
    case 3:
        return "8.0 GT/s (Gen 3)";
    case 4:
        return "16.0 GT/s (Gen 4)";
    case 5:
        return "32.0 GT/s (Gen 5)";
    default:
        return "unknown";
    }
}

} // namespace

int RunProbe(void)
{
    io_service_t service = IOServiceGetMatchingService(
        kIOMainPortDefault, IOServiceNameMatching("P100Driver"));

    if (service == IO_OBJECT_NULL) {
        std::fprintf(stderr,
                     "P100Host: P100Driver service not found; the DEXT is "
                     "probably not attached.\n");
        return 1;
    }

    io_connect_t connection = IO_OBJECT_NULL;
    kern_return_t ret = IOServiceOpen(service, mach_task_self(),
                                      kP100UserClientType, &connection);
    IOObjectRelease(service);

    if (ret != KERN_SUCCESS) {
        if (ret == kIOReturnNotPermitted)
            std::fprintf(
                stderr,
                "P100Host: IOServiceOpen was denied by macOS (0x%08x). "
                "An Apple-issued DriverKit signature and provisioning profile "
                "are required; the passive inventory remains available in "
                "the DEXT logs.\n",
                static_cast<unsigned int>(ret));
        else
            std::fprintf(stderr,
                         "P100Host: IOServiceOpen failed: 0x%08x\n",
                         static_cast<unsigned int>(ret));
        return 1;
    }

    P100DeviceInfo info{};
    size_t outputSize = sizeof(info);
    ret = IOConnectCallStructMethod(connection, kP100MethodGetDeviceInfo,
                                    nullptr, 0, &info, &outputSize);
    IOServiceClose(connection);

    if (ret != KERN_SUCCESS) {
        std::fprintf(stderr,
                     "P100Host: GetDeviceInfo failed: 0x%08x\n",
                     static_cast<unsigned int>(ret));
        return 1;
    }

    if (outputSize != sizeof(info) || info.structSize != sizeof(info) ||
        info.protocolVersion != kP100ProtocolVersion) {
        std::fprintf(stderr,
                     "P100Host: incompatible response (output=%zu, struct=%u, "
                     "protocol=%u).\n",
                     outputSize, info.structSize, info.protocolVersion);
        return 1;
    }

    if (info.vendorID != 0x1002 || info.deviceID != 0x687f) {
        std::fprintf(stderr,
                     "P100Host: unexpected device %04x:%04x; aborting.\n",
                     info.vendorID, info.deviceID);
        return 1;
    }

    std::printf("AMD Vega 64 detected: %04x:%04x, subsystem %04x:%04x\n",
                info.vendorID, info.deviceID, info.subsystemVendorID,
                info.subsystemID);
    std::printf("BDF: %02x:%02x.%x (result 0x%08x)\n", info.bus,
                info.device, info.function, info.bdfResult);
    std::printf("PCI class: %06x, revision %02x\n", info.classCode,
                info.revisionID);
    std::printf("PCI command/status: %04x/%04x\n", info.command,
                info.status);

    if (info.linkSpeedResult == KERN_SUCCESS)
        std::printf("Link speed: %s\n", LinkSpeedName(info.linkSpeed));
    else
        std::printf("Link speed: unavailable (0x%08x)\n",
                    info.linkSpeedResult);

    const uint32_t barCount =
        info.barCount < kP100BARCount ? info.barCount : kP100BARCount;

    for (uint32_t index = 0; index < barCount; ++index) {
        const P100BARInfo &bar = info.bars[index];

        if (bar.result == KERN_SUCCESS) {
            if (index == 6)
                std::printf("ROM: memory index %u\n", bar.memoryIndex);
            else
                std::printf("BAR%u: %llu bytes, %s, memory index %u\n",
                            index,
                            static_cast<unsigned long long>(bar.size),
                            BARTypeName(bar.type), bar.memoryIndex);
        } else {
            if (index == 6)
                std::printf("ROM: absent/unavailable (0x%08x)\n",
                            bar.result);
            else
                std::printf("BAR%u: absent/unavailable (0x%08x)\n",
                            index, bar.result);
        }
    }

    return 0;
}
