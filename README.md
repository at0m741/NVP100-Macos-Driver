# NVP100-Macos-Driver

Experimental Apple DriverKit support for an AMD Vega 64 (`1002:687f`) connected
to an Apple Silicon Mac over Thunderbolt.

The current driver is a passive hardware probe. It inventories the PCI device
and performs bounded read-only MMIO checks; it does not enable bus mastering,
write MMIO, access VRAM, load firmware, or submit compute work.

## Requirements and dependencies

- Apple Silicon Mac running macOS 14 or later.
- Full Xcode installation with the macOS and DriverKit SDKs. Xcode 26.6 and
  DriverKit 25.5 are the currently tested versions.
- [XcodeGen](https://github.com/yonaskolb/XcodeGen) 2.46 or later.
- AMD Vega 64 (`1002:687f`) in a Thunderbolt PCIe enclosure.
- An Apple Developer signing identity.
- Apple-approved DriverKit and DriverKit PCI entitlements for a normally signed
  and provisioned DEXT. Personal Teams cannot create the required DriverKit PCI
  development provisioning profile.

There are no third-party runtime libraries. DriverKit, PCIDriverKit, AppKit,
Foundation, IOKit, and SystemExtensions are supplied by Xcode/macOS.

Install Xcode from Apple, then perform its one-time setup:

```sh
sudo xcode-select --switch /Applications/Xcode.app/Contents/Developer
sudo xcodebuild -runFirstLaunch
```

Install XcodeGen with Homebrew:

```sh
brew install xcodegen
```

Verify the toolchain:

```sh
xcodebuild -version
xcodegen --version
xcrun --sdk driverkit --show-sdk-path
```

## Local signing setup

Apple signing identities, certificates, and provisioning profiles are not
stored in this repository. Create the ignored local configuration before a
signed build:

```sh
cp Config/Signing.local.xcconfig.example Config/Signing.local.xcconfig
```

Edit `Config/Signing.local.xcconfig` and replace `YOUR_TEAM_ID` with the Team ID
shown by your Apple Developer account. Confirm that a signing identity exists:

```sh
security find-identity -v -p codesigning
```

The DEXT requires these capabilities:

- `com.apple.developer.driverkit`
- `com.apple.developer.driverkit.transport.pci`

Device matching is independently restricted by `Driver/Info.plist` and the
runtime identity checks to PCI identity `0x687f1002` (`1002:687f`).

The host app also requests system-extension installation and DriverKit
UserClient access. Developer mode helps with repeated local replacement of a
DEXT, but does not grant missing Apple entitlements:

```sh
sudo systemextensionsctl developer on
```

Only enable this mode on a development machine.

## Generate and build

Generate the Xcode project after changing `project.yml`:

```sh
xcodegen generate
```

For an unsigned compile-only verification:

```sh
make build
```

This verifies that both the host app and DEXT compile, but the resulting app
cannot activate the system extension because code signing is disabled.

For a signed local build, use the local Team ID and allow Xcode to obtain the
available provisioning profiles:

```sh
xcodebuild \
  -project P100Driver.xcodeproj \
  -scheme P100Host \
  -configuration Debug \
  -destination 'platform=macOS,arch=arm64' \
  -derivedDataPath build \
  -allowProvisioningUpdates \
  build
```

If Apple has not granted the DriverKit capabilities to the selected team, the
signed build will fail during provisioning. The unsigned build can still be
used as a compile check.

## Install and activate

Copy the signed host app, including its embedded DEXT, into `/Applications`:

```sh
sudo ditto \
  build/Build/Products/Debug/P100Host.app \
  /Applications/P100Host.app
```

Submit the system-extension activation request:

```sh
open -n /Applications/P100Host.app --args --activate
```

If macOS requests approval, allow the system extension in **System Settings →
Privacy & Security**. Reconnect the Thunderbolt enclosure if the PCI device does
not bind immediately. Then launch the menu bar app:

```sh
open -n /Applications/P100Host.app
```

## Verify and diagnose

Check the Vega and DEXT state using IORegistry data:

```sh
/Applications/P100Host.app/Contents/MacOS/P100Host --status
```

List active system extensions:

```sh
systemextensionsctl list
```

Attempt the DriverKit UserClient probe:

```sh
/Applications/P100Host.app/Contents/MacOS/P100Host --probe
```

`--probe` requires the Apple-issued DriverKit signature, entitlements, and
provisioning profile. Without them, macOS is expected to return
`kIOReturnNotPermitted`; the passive startup inventory remains visible in the
DEXT logs and menu bar status.

Stream host and DEXT logs during activation or device attachment:

```sh
/usr/bin/log stream --style compact \
  --predicate 'process == "P100Host" OR process == "dev.tensorium.P100Driver"'
```
