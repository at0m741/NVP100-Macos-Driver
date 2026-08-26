# NVP100-Macos-Driver

Experimental Apple DriverKit support for an AMD Vega 64 (`1002:687f`) connected
to an Apple Silicon Mac over Thunderbolt.

## Local signing

Apple signing identities, certificates, and provisioning profiles are not
stored in this repository. Create the ignored local configuration before a
signed build:

```sh
cp Config/Signing.local.xcconfig.example Config/Signing.local.xcconfig
```

Replace `YOUR_TEAM_ID` with the Team ID shown by your Apple Developer account,
then generate the Xcode project with `xcodegen generate`.
