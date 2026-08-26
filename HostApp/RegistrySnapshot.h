#ifndef P100RegistrySnapshot_h
#define P100RegistrySnapshot_h

#include <stdbool.h>
#include <stdint.h>

typedef struct P100RegistrySnapshot {
    bool devicePresent;
    bool driverAttached;

    uint32_t vendorID;
    uint32_t deviceID;
    uint32_t subsystemVendorID;
    uint32_t subsystemID;
    uint32_t revisionID;
    uint32_t classCode;

    uint32_t linkSpeed;
    uint32_t linkWidth;

    uint64_t bar0Size;
    uint64_t bar2Size;
    uint64_t bar5Size;
    uint64_t romSize;

    char bdf[16];
} P100RegistrySnapshot;

bool CopyP100RegistrySnapshot(P100RegistrySnapshot *snapshot);
int RunRegistryStatus(void);

#endif
