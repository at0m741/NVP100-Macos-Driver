#include <DriverKit/OSData.h>

#include "P100Driver.h"
#include "P100UserClient.h"
#include "P100Protocol.h"

namespace {

const IOUserClientMethodDispatch kP100Methods[kP100MethodCount] = {
    {
        .function =
            reinterpret_cast<IOUserClientMethodFunction>(
                &P100UserClient::StaticGetDeviceInfo),
        .checkCompletionExists = false,
        .checkScalarInputCount = 0,
        .checkStructureInputSize = 0,
        .checkScalarOutputCount = 0,
        .checkStructureOutputSize = sizeof(P100DeviceInfo),
    },
};

} // namespace

kern_return_t P100UserClient::ExternalMethod(
    uint64_t selector,
    IOUserClientMethodArguments *arguments,
    const IOUserClientMethodDispatch *dispatch,
    OSObject *target,
    void *reference)
{
    if (selector >= kP100MethodCount)
        return kIOReturnUnsupported;

    dispatch = &kP100Methods[selector];
    target = this;
    reference = nullptr;

    return super::ExternalMethod(selector, arguments, dispatch, target,
                                 reference);
}

kern_return_t P100UserClient::StaticGetDeviceInfo(
    OSObject *target,
    void *reference,
    IOUserClientMethodArguments *arguments)
{
    P100UserClient *userClient = OSDynamicCast(P100UserClient, target);

    if (!userClient)
        return kIOReturnBadArgument;

    return userClient->GetDeviceInfo(reference, arguments);
}

kern_return_t P100UserClient::GetDeviceInfo(
    void *,
    IOUserClientMethodArguments *arguments)
{
    if (!arguments)
        return kIOReturnBadArgument;

    P100Driver *driver = OSDynamicCast(P100Driver, GetProvider());

    if (!driver)
        return kIOReturnNotAttached;

    P100DeviceInfo info{};
    kern_return_t ret = driver->CopyDeviceInfo(&info);

    if (ret != kIOReturnSuccess)
        return ret;

    arguments->structureOutput = OSData::withBytes(&info, sizeof(info));

    if (!arguments->structureOutput)
        return kIOReturnNoMemory;

    return kIOReturnSuccess;
}
