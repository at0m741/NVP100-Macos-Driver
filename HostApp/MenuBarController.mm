#import "MenuBarController.h"

#import <SystemExtensions/SystemExtensions.h>

#include "RegistrySnapshot.h"

static NSString *const kDriverIdentifier = @"dev.tensorium.P100Driver";

@interface MenuBarController ()
    <NSMenuDelegate, OSSystemExtensionRequestDelegate>

@property(nonatomic, strong) NSStatusItem *statusItem;
@property(nonatomic, strong) NSMenu *statusMenu;
@property(nonatomic, strong) NSTimer *refreshTimer;
@property(nonatomic) P100RegistrySnapshot snapshot;
@property(nonatomic, copy) NSString *activationMessage;

@end

@implementation MenuBarController

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    if (self.activateOnLaunch) {
        [self submitActivationRequest];
        return;
    }

    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];

    self.statusItem = [[NSStatusBar systemStatusBar]
        statusItemWithLength:NSSquareStatusItemLength];
    self.statusMenu = [NSMenu new];
    self.statusMenu.delegate = self;
    self.statusItem.menu = self.statusMenu;

    self.refreshTimer = [NSTimer
        scheduledTimerWithTimeInterval:2.0
                                target:self
                              selector:@selector(refreshStatus:)
                              userInfo:nil
                               repeats:YES];

    [self refreshStatus:nil];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:
    (NSApplication *)sender
{
    return NO;
}

- (void)menuWillOpen:(NSMenu *)menu
{
    [self refreshStatus:nil];
}

- (void)refreshStatus:(id)sender
{
    P100RegistrySnapshot snapshot{};
    CopyP100RegistrySnapshot(&snapshot);
    self.snapshot = snapshot;

    NSColor *color = NSColor.secondaryLabelColor;
    NSString *tooltip = @"Vega 64 disconnected";

    if (snapshot.driverAttached) {
        color = NSColor.systemGreenColor;
        tooltip = @"Vega 64 connected — driver probe passed";
    } else if (snapshot.devicePresent) {
        color = NSColor.systemOrangeColor;
        tooltip = @"Vega 64 detected — driver not attached";
    }

    NSImage *image = [NSImage imageWithSystemSymbolName:@"cpu"
                               accessibilityDescription:tooltip];
    self.statusItem.button.image = image;
    self.statusItem.button.title = image ? @"" : @"●";
    self.statusItem.button.contentTintColor = color;
    self.statusItem.button.toolTip = tooltip;

    [self rebuildMenu];
}

- (void)addInformationItem:(NSString *)title
{
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:title
                                                  action:nil
                                           keyEquivalent:@""];
    item.enabled = NO;
    [self.statusMenu addItem:item];
}

- (NSString *)formattedSize:(uint64_t)size
{
    if (size >= 1024ULL * 1024ULL)
        return [NSString stringWithFormat:@"%llu MiB",
                static_cast<unsigned long long>(size / (1024ULL * 1024ULL))];

    if (size >= 1024ULL)
        return [NSString stringWithFormat:@"%llu KiB",
                static_cast<unsigned long long>(size / 1024ULL)];

    return [NSString stringWithFormat:@"%llu bytes",
            static_cast<unsigned long long>(size)];
}

- (NSString *)linkDescription
{
    if (self.snapshot.linkSpeed == 0 || self.snapshot.linkWidth == 0)
        return @"PCIe link unavailable";

    return [NSString stringWithFormat:@"PCIe Gen%u x%u",
            self.snapshot.linkSpeed, self.snapshot.linkWidth];
}

- (NSString *)embeddedDriverVersion
{
    NSString *path = [[NSBundle mainBundle].bundlePath
        stringByAppendingPathComponent:
            @"Contents/Library/SystemExtensions/"
             "dev.tensorium.P100Driver.dext/Info.plist"];
    NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:path];
    NSString *shortVersion = info[@"CFBundleShortVersionString"] ?: @"?";
    NSString *build = info[@"CFBundleVersion"] ?: @"?";

    return [NSString stringWithFormat:@"Driver %@ (%@)", shortVersion,
                                      build];
}

- (void)rebuildMenu
{
    [self.statusMenu removeAllItems];

    if (self.snapshot.driverAttached) {
        [self addInformationItem:@"Vega 64 Connected"];
        [self addInformationItem:@"Startup MMIO probe passed"];
    } else if (self.snapshot.devicePresent) {
        [self addInformationItem:@"Vega 64 Detected"];
        [self addInformationItem:@"Driver is not attached"];
    } else {
        [self addInformationItem:@"Vega 64 Disconnected"];
    }

    [self.statusMenu addItem:NSMenuItem.separatorItem];

    if (self.snapshot.devicePresent) {
        [self addInformationItem:[NSString
            stringWithFormat:@"PCI %04x:%04x — BDF %s",
                             self.snapshot.vendorID, self.snapshot.deviceID,
                             self.snapshot.bdf]];
        [self addInformationItem:[NSString
            stringWithFormat:@"Subsystem %04x:%04x — revision %02x",
                             self.snapshot.subsystemVendorID,
                             self.snapshot.subsystemID,
                             self.snapshot.revisionID]];
        [self addInformationItem:[self linkDescription]];
        [self addInformationItem:[NSString
            stringWithFormat:@"BAR0 %@ — BAR2 %@ — BAR5 %@",
                             [self formattedSize:self.snapshot.bar0Size],
                             [self formattedSize:self.snapshot.bar2Size],
                             [self formattedSize:self.snapshot.bar5Size]]];
    }

    [self addInformationItem:[self embeddedDriverVersion]];

    if (self.activationMessage.length > 0)
        [self addInformationItem:self.activationMessage];

    [self.statusMenu addItem:NSMenuItem.separatorItem];

    NSMenuItem *refresh = [[NSMenuItem alloc] initWithTitle:@"Refresh"
                                                     action:@selector(refreshStatus:)
                                              keyEquivalent:@"r"];
    refresh.target = self;
    [self.statusMenu addItem:refresh];

    NSMenuItem *activate = [[NSMenuItem alloc]
        initWithTitle:self.snapshot.driverAttached ? @"Replace Driver…"
                                                  : @"Activate Driver…"
               action:@selector(activateDriver:)
        keyEquivalent:@""];
    activate.target = self;
    [self.statusMenu addItem:activate];

    [self.statusMenu addItem:NSMenuItem.separatorItem];

    NSMenuItem *quit = [[NSMenuItem alloc] initWithTitle:@"Quit P100Host"
                                                  action:@selector(quit:)
                                           keyEquivalent:@"q"];
    quit.target = self;
    [self.statusMenu addItem:quit];
}

- (void)activateDriver:(id)sender
{
    [self submitActivationRequest];
}

- (void)submitActivationRequest
{
    self.activationMessage = @"Activation request submitted…";
    [self rebuildMenu];

    OSSystemExtensionRequest *request =
        [OSSystemExtensionRequest
            activationRequestForExtension:kDriverIdentifier
            queue:dispatch_get_main_queue()];
    request.delegate = self;

    [[OSSystemExtensionManager sharedManager] submitRequest:request];
    NSLog(@"P100Host: activation request submitted");
}

- (void)requestNeedsUserApproval:(OSSystemExtensionRequest *)request
{
    self.activationMessage = @"Approval required in System Settings";
    [self rebuildMenu];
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

    if (self.activateOnLaunch) {
        [NSApp terminate:nil];
        return;
    }

    self.activationMessage = @"Activation finished";
    [self refreshStatus:nil];
}

- (void)request:(OSSystemExtensionRequest *)request
didFailWithError:(NSError *)error
{
    NSLog(@"P100Host: activation failed: %@", error);

    if (self.activateOnLaunch) {
        [NSApp terminate:nil];
        return;
    }

    self.activationMessage = [NSString
        stringWithFormat:@"Activation failed: %@", error.localizedDescription];
    [self rebuildMenu];
}

- (void)quit:(id)sender
{
    [NSApp terminate:nil];
}

@end
