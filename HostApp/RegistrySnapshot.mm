#include "RegistrySnapshot.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint32_t kExpectedVendorID = 0x1002;
constexpr uint32_t kExpectedDeviceID = 0x687f;

bool CopyIntegerProperty(io_registry_entry_t entry, CFStringRef key,
                         uint64_t *value)
{
    if (!value)
        return false;

    CFTypeRef property = IORegistryEntryCreateCFProperty(
        entry, key, kCFAllocatorDefault, 0);

    if (!property)
        return false;

    bool copied = false;

    if (CFGetTypeID(property) == CFNumberGetTypeID()) {
        copied = CFNumberGetValue(static_cast<CFNumberRef>(property),
                                  kCFNumberSInt64Type, value);
    } else if (CFGetTypeID(property) == CFDataGetTypeID()) {
        CFDataRef data = static_cast<CFDataRef>(property);
        const CFIndex length = CFDataGetLength(data);

        if (length > 0) {
            *value = 0;
            const size_t copyLength = std::min<size_t>(
                static_cast<size_t>(length), sizeof(*value));
            std::memcpy(value, CFDataGetBytePtr(data), copyLength);
            copied = true;
        }
    }

    CFRelease(property);
    return copied;
}

bool CopyStringProperty(io_registry_entry_t entry, CFStringRef key,
                        char *buffer, size_t bufferSize)
{
    if (!buffer || bufferSize == 0)
        return false;

    CFTypeRef property = IORegistryEntryCreateCFProperty(
        entry, key, kCFAllocatorDefault, 0);

    if (!property)
        return false;

    bool copied = false;

    if (CFGetTypeID(property) == CFStringGetTypeID()) {
        copied = CFStringGetCString(static_cast<CFStringRef>(property),
                                    buffer, bufferSize,
                                    kCFStringEncodingUTF8);
    }

    CFRelease(property);
    return copied;
}

bool IsExpectedDevice(io_registry_entry_t entry)
{
    uint64_t vendor = 0;
    uint64_t device = 0;

    return CopyIntegerProperty(entry, CFSTR("vendor-id"), &vendor) &&
           CopyIntegerProperty(entry, CFSTR("device-id"), &device) &&
           vendor == kExpectedVendorID && device == kExpectedDeviceID;
}

io_registry_entry_t CopyExpectedPCIParent(io_registry_entry_t child)
{
    if (child == IO_OBJECT_NULL)
        return IO_OBJECT_NULL;

    io_registry_entry_t current = child;
    IOObjectRetain(current);

    while (current != IO_OBJECT_NULL) {
        if (IsExpectedDevice(current))
            return current;

        io_registry_entry_t parent = IO_OBJECT_NULL;
        const kern_return_t result = IORegistryEntryGetParentEntry(
            current, kIOServicePlane, &parent);
        IOObjectRelease(current);

        if (result != KERN_SUCCESS)
            return IO_OBJECT_NULL;

        current = parent;
    }

    return IO_OBJECT_NULL;
}

io_registry_entry_t CopyExpectedPCIDevice(void)
{
    io_iterator_t iterator = IO_OBJECT_NULL;
    const kern_return_t result = IOServiceGetMatchingServices(
        kIOMainPortDefault, IOServiceMatching("IOPCIDevice"), &iterator);

    if (result != KERN_SUCCESS)
        return IO_OBJECT_NULL;

    io_registry_entry_t match = IO_OBJECT_NULL;
    io_registry_entry_t entry = IO_OBJECT_NULL;

    while ((entry = IOIteratorNext(iterator)) != IO_OBJECT_NULL) {
        if (IsExpectedDevice(entry)) {
            match = entry;
            break;
        }

        IOObjectRelease(entry);
    }

    IOObjectRelease(iterator);
    return match;
}

void CopyBDF(io_registry_entry_t device, char *buffer, size_t bufferSize)
{
    char raw[64] = {};

    if (!CopyStringProperty(device, CFSTR("pcidebug"), raw, sizeof(raw))) {
        std::snprintf(buffer, bufferSize, "unknown");
        return;
    }

    unsigned int bus = 0;
    unsigned int slot = 0;
    unsigned int function = 0;

    if (std::sscanf(raw, "%u:%u:%u", &bus, &slot, &function) == 3) {
        std::snprintf(buffer, bufferSize, "%02x:%02x.%x", bus, slot,
                      function);
    } else {
        std::snprintf(buffer, bufferSize, "%s", raw);
    }
}

uint64_t ArrayDictionaryInteger(CFArrayRef array, CFIndex index,
                                CFStringRef key)
{
    if (!array || index < 0 || index >= CFArrayGetCount(array))
        return 0;

    CFTypeRef item = CFArrayGetValueAtIndex(array, index);

    // IODeviceMemory ranges are serialized by IOKit as one-element arrays
    // containing the address/length dictionary.
    if (item && CFGetTypeID(item) == CFArrayGetTypeID()) {
        CFArrayRef nested = static_cast<CFArrayRef>(item);

        if (CFArrayGetCount(nested) == 0)
            return 0;

        item = CFArrayGetValueAtIndex(nested, 0);
    }

    if (!item || CFGetTypeID(item) != CFDictionaryGetTypeID())
        return 0;

    CFTypeRef value = CFDictionaryGetValue(
        static_cast<CFDictionaryRef>(item), key);
    uint64_t number = 0;

    if (value && CFGetTypeID(value) == CFNumberGetTypeID())
        CFNumberGetValue(static_cast<CFNumberRef>(value),
                         kCFNumberSInt64Type, &number);

    return number;
}

void CopyMemoryRanges(io_registry_entry_t device,
                      P100RegistrySnapshot *snapshot)
{
    CFTypeRef property = IORegistryEntryCreateCFProperty(
        device, CFSTR("IODeviceMemory"), kCFAllocatorDefault, 0);

    if (!property)
        return;

    if (CFGetTypeID(property) == CFArrayGetTypeID()) {
        CFArrayRef ranges = static_cast<CFArrayRef>(property);

        // Vega 10 exposes populated ranges in BAR order: BAR0, BAR2, BAR5,
        // then the expansion ROM. Empty BAR slots are omitted by IOPCIFamily.
        snapshot->bar0Size =
            ArrayDictionaryInteger(ranges, 0, CFSTR("length"));
        snapshot->bar2Size =
            ArrayDictionaryInteger(ranges, 1, CFSTR("length"));
        snapshot->bar5Size =
            ArrayDictionaryInteger(ranges, 2, CFSTR("length"));
        snapshot->romSize =
            ArrayDictionaryInteger(ranges, 3, CFSTR("length"));
    }

    CFRelease(property);
}

void FillSnapshot(io_registry_entry_t device, P100RegistrySnapshot *snapshot)
{
    uint64_t value = 0;

    if (CopyIntegerProperty(device, CFSTR("vendor-id"), &value))
        snapshot->vendorID = static_cast<uint32_t>(value);
    if (CopyIntegerProperty(device, CFSTR("device-id"), &value))
        snapshot->deviceID = static_cast<uint32_t>(value);
    if (CopyIntegerProperty(device, CFSTR("subsystem-vendor-id"), &value))
        snapshot->subsystemVendorID = static_cast<uint32_t>(value);
    if (CopyIntegerProperty(device, CFSTR("subsystem-id"), &value))
        snapshot->subsystemID = static_cast<uint32_t>(value);
    if (CopyIntegerProperty(device, CFSTR("revision-id"), &value))
        snapshot->revisionID = static_cast<uint32_t>(value);
    if (CopyIntegerProperty(device, CFSTR("class-code"), &value))
        snapshot->classCode = static_cast<uint32_t>(value) & 0x00ffffff;

    if (CopyIntegerProperty(device, CFSTR("IOPCIExpressLinkStatus"), &value)) {
        snapshot->linkSpeed = static_cast<uint32_t>(value) & 0x0f;
        snapshot->linkWidth = (static_cast<uint32_t>(value) >> 4) & 0x3f;
    }

    CopyBDF(device, snapshot->bdf, sizeof(snapshot->bdf));
    CopyMemoryRanges(device, snapshot);
}

} // namespace

bool CopyP100RegistrySnapshot(P100RegistrySnapshot *snapshot)
{
    if (!snapshot)
        return false;

    *snapshot = {};
    std::snprintf(snapshot->bdf, sizeof(snapshot->bdf), "unknown");

    io_service_t driver = IOServiceGetMatchingService(
        kIOMainPortDefault, IOServiceNameMatching("P100Driver"));
    io_registry_entry_t device = IO_OBJECT_NULL;

    if (driver != IO_OBJECT_NULL) {
        device = CopyExpectedPCIParent(driver);
        snapshot->driverAttached = device != IO_OBJECT_NULL;
        IOObjectRelease(driver);
    }

    if (device == IO_OBJECT_NULL)
        device = CopyExpectedPCIDevice();

    if (device == IO_OBJECT_NULL)
        return true;

    snapshot->devicePresent = true;
    FillSnapshot(device, snapshot);
    IOObjectRelease(device);
    return true;
}

int RunRegistryStatus(void)
{
    P100RegistrySnapshot snapshot{};

    if (!CopyP100RegistrySnapshot(&snapshot)) {
        std::fprintf(stderr, "P100Host: failed to read the I/O Registry.\n");
        return 1;
    }

    if (!snapshot.devicePresent) {
        std::printf("Vega 64: disconnected\n");
        return 1;
    }

    std::printf("Vega 64: %s\n",
                snapshot.driverAttached ? "connected" : "device present");
    std::printf("PCI: %04x:%04x, subsystem %04x:%04x, BDF %s\n",
                snapshot.vendorID, snapshot.deviceID,
                snapshot.subsystemVendorID, snapshot.subsystemID,
                snapshot.bdf);
    std::printf("Link: Gen %u x%u\n", snapshot.linkSpeed,
                snapshot.linkWidth);
    std::printf("BAR0/BAR2/BAR5: 0x%llx/0x%llx/0x%llx\n",
                static_cast<unsigned long long>(snapshot.bar0Size),
                static_cast<unsigned long long>(snapshot.bar2Size),
                static_cast<unsigned long long>(snapshot.bar5Size));

    return snapshot.driverAttached ? 0 : 2;
}
