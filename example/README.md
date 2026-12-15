# openvpn_flutter_windows_example

Windows app that uses `openvpn_flutter` 2.x with this package. It connects
with a `.ovpn` file, a username, a password and an optional expiry, and shows
the stage (`stageStream`), the last error, the status, the log and
`OpenVpnFlutterWindows.diagnostics()`.

The app uses only the `OpenVPN` class of `openvpn_flutter` to connect; the
dependency on `openvpn_flutter_windows` is enough to register the plugin
(`implements: openvpn_flutter`). It calls `OpenVpnFlutterWindows` only for the
diagnostics.

## Before you start

On the Windows machine (x64 or ARM64), as an administrator, install the
official OpenVPN 2.7 MSI of the machine's architecture and add the test user
to the "OpenVPN Administrators" group, for example with the package's helper
(it checks the MSI's pinned SHA-256 and its signature first):

```bat
powershell.exe -NoProfile -ExecutionPolicy Bypass -File ..\tool\Install-OpenVpn.ps1 ^
  -MsiPath C:\path\to\OpenVPN-2.7.8-I002-amd64.msi -Architecture x64 -User "PC01\alice"
```

Use `OpenVPN-2.7.8-I002-arm64.msi` and `-Architecture arm64` on ARM64. You
also need a `.ovpn` file for a server you can reach, and its credentials if
it asks for them.

## Run

As the test user (a standard user is the normal case):

```sh
cd example
flutter run -d windows
```

## What to check

1. **Diagnostics**, at start or with *Refresh diagnostics* (the app shows
   the raw keys): `openvpn_installed`, `service_running` and
   `user_authorized` are `true`, `openvpn_version` is `2.7.x`, `launch_mode`
   is `service`.
2. **Connect**: type the full path of the `.ovpn` file, the username and
   password if needed, and optionally a number of minutes for `expireAt`.
   Expect `connect: true`, then the stages `connecting` … `connected`, the
   byte counts rising every second, and OpenVPN's log.
3. **Disconnect**: expect `disconnecting`, `exiting`, `disconnected`, and
   "disconnect: done in … ms". `disconnected` comes within about 7 s, and no
   `openvpn.exe` is left (`tasklist | findstr openvpn`).
4. **Errors**: the message line shows `connect: <code> <message>`, and the
   *last error* line shows `lastError()`. For example, a user outside the
   group gets `openvpn_not_authorized`, a stopped service
   `openvpn_service_unavailable`, wrong credentials the stage `auth_failed`
   with "Authentication failed: …". The codes are listed in the package
   README, "Error codes".

None of this has been done on a real machine yet: CI only builds the example
and runs the plugin's unit tests.

## Bundled runtime and direct mode

To build the example with the bundled `openvpn.exe` (package README,
"Bundled runtime (opt-in)"), set the variable for the build:

```bat
set OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME=ON
flutter build windows
```

The diagnostics then show `bundled_openvpn_path` and
`bundled_openvpn_version` (`2.7.8`), but `launch_mode` stays `service`: the example does not call
`OpenVpnFlutterWindows.configure(allowDirectMode: true)`, and direct mode
also needs the app to run as administrator. To try direct mode, add that call
before `initialize()` in `lib/main.dart` and start the app with *Run as
administrator*. A standard user never uses the bundled runtime: it always
goes through the Interactive Service.

## Unit tests

Building the example also builds the plugin's C++ unit tests (GoogleTest):

```bat
flutter build windows --debug
build\windows\x64\plugins\openvpn_flutter_windows\Debug\openvpn_flutter_windows_test.exe
```

(`build\windows\arm64\…` on ARM64.)
