#import <Foundation/Foundation.h>
#import <SystemExtensions/SystemExtensions.h>

#include <cstdlib>

static NSString *const kDriverIdentifier = @"dev.tensorium.P100Driver";

@interface ExtensionDelegate : NSObject <OSSystemExtensionRequestDelegate>
@end

@implementation ExtensionDelegate

- (void)requestNeedsUserApproval:(OSSystemExtensionRequest *)request
{
    NSLog(@"P100Host: user approval required");
}

- (OSSystemExtensionReplacementAction)
request:(OSSystemExtensionRequest *)request
actionForReplacingExtension:(OSSystemExtensionProperties *)existing
withExtension:(OSSystemExtensionProperties *)extension
{
    NSLog(@"P100Host: replacing existing driver");
    return OSSystemExtensionReplacementActionReplace;
}

- (void)request:(OSSystemExtensionRequest *)request
didFinishWithResult:(OSSystemExtensionRequestResult)result
{
    NSLog(@"P100Host: activation finished, result=%ld", (long)result);
    exit(EXIT_SUCCESS);
}

- (void)request:(OSSystemExtensionRequest *)request
didFailWithError:(NSError *)error
{
    NSLog(@"P100Host: activation failed: %@", error);
    exit(EXIT_FAILURE);
}

@end

int main()
{
    @autoreleasepool
    {
        ExtensionDelegate *delegate = [ExtensionDelegate new];

        OSSystemExtensionRequest *request =
            [OSSystemExtensionRequest
                activationRequestForExtension:kDriverIdentifier
                queue:dispatch_get_main_queue()];

        request.delegate = delegate;

        [[OSSystemExtensionManager sharedManager]
            submitRequest:request];

        NSLog(@"P100Host: activation request submitted");

        [[NSRunLoop mainRunLoop] run];
    }

    return 0;
}
