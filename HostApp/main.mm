#import <AppKit/AppKit.h>

#include <cstdlib>
#include <cstdio>
#include <cstring>

#include "MenuBarController.h"
#include "Probe.h"
#include "RegistrySnapshot.h"

int main(int argc, const char *argv[])
{
    @autoreleasepool
    {
        if (argc == 2 && std::strcmp(argv[1], "--probe") == 0)
            return RunProbe();

        if (argc == 2 && std::strcmp(argv[1], "--status") == 0)
            return RunRegistryStatus();

        const bool activate =
            argc == 2 && std::strcmp(argv[1], "--activate") == 0;

        if (argc != 1 && !activate) {
            std::fprintf(stderr,
                         "Usage: %s [--activate|--probe|--status]\n",
                         argv[0]);
            return EXIT_FAILURE;
        }

        NSApplication *application = [NSApplication sharedApplication];
        __attribute__((objc_precise_lifetime)) MenuBarController *controller =
            [MenuBarController new];
        controller.activateOnLaunch = activate;
        application.delegate = controller;
        [application run];
    }

    return 0;
}
