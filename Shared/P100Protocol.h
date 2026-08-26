#ifndef P100Protocol_h
#define P100Protocol_h

#include <stdint.h>

enum {
    kP100ProtocolVersion = 1,
    kP100UserClientType = 0,
    kP100MethodGetDeviceInfo = 0,
    kP100MethodCount = 1,
    kP100BARCount = 7,
};

typedef struct P100BARInfo {
    uint64_t size;
    uint32_t result;
    uint8_t barIndex;
    uint8_t memoryIndex;
    uint8_t type;
    uint8_t reserved;
} P100BARInfo;

typedef struct P100DeviceInfo {
    uint32_t protocolVersion;
    uint32_t structSize;

    uint32_t vendorID;
    uint32_t deviceID;
    uint32_t subsystemVendorID;
    uint32_t subsystemID;
    uint32_t revisionID;
    uint32_t classCode;

    uint32_t bus;
    uint32_t device;
    uint32_t function;
    uint32_t bdfResult;

    uint32_t command;
    uint32_t status;

    uint32_t linkSpeed;
    uint32_t linkSpeedResult;

    uint32_t barCount;
    uint32_t reserved;
    P100BARInfo bars[kP100BARCount];
} P100DeviceInfo;

#ifdef __cplusplus
static_assert(sizeof(P100BARInfo) == 16, "P100BARInfo ABI changed");
static_assert(sizeof(P100DeviceInfo) == 184, "P100DeviceInfo ABI changed");
#endif

#endif
