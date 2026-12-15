# openvpn_flutter_windows

> **Under development.** `2.0.0-dev.1` connects and disconnects through the
> OpenVPN Interactive Service. It is tested in CI against a fake service and a
> fake management interface (x64 and ARM64), not yet against a real server:
> do not use it in production before the 2.0.0 release.

Windows implementation of [`openvpn_flutter`](https://pub.dev/packages/openvpn_flutter)
2.x, as a federated plugin. Apps keep using the `OpenVPN` class of
`openvpn_flutter`; this package answers its channels on Windows by driving the
**official OpenVPN 2.7 Interactive Service** (`OpenVPNServiceInteractive`),
with the ovpn-dco or TAP-Windows6 driver.

## How it works

- No binaries in the package, no Flutter assets, no download at run time and
  no driver installation: the plugin uses the OpenVPN that the app's
  installer put on the machine, found through `HKLM\SOFTWARE\OpenVPN`. An
  app may opt in to bundling the official `openvpn.exe` at build time; see
  [Bundled runtime (opt-in)](#bundled-runtime-opt-in).
- `openvpn.exe` is started through the Interactive Service, so the app runs
  as a standard user; the service performs the privileged network changes.
- Stages, traffic and logs come from OpenVPN's management interface and are
  delivered on Flutter's platform thread.
- The plugin is C++ only, built from source by MSVC with the app (x64 or
  ARM64). It never writes to `HKLM`.

## Requirements

- Windows 10 or 11, x64 or ARM64.
- **OpenVPN 2.7.x community edition**, installed by **your app's installer**
  with the Interactive Service and the ovpn-dco driver (TAP-Windows6 as a
  fallback). Use the signed MSI from
  [openvpn.net/community-downloads](https://openvpn.net/community-downloads/)
  matching the machine's architecture.
- The Interactive Service (`OpenVPNServiceInteractive`) installed and
  **running** (automatic start, the MSI's default).
- **The user in the local "OpenVPN Administrators" group.** The plugin writes
  the configuration in its data folder, under `%LOCALAPPDATA%`; the
  Interactive Service only starts a configuration from outside OpenVPN's
  global `config` folder for members of that group, and refuses it for other
  users (`openvpn_not_authorized`). The membership takes effect at once, no
  new session is needed (`tool/risk1/RESULTATS.md`). The app's installer,
  which runs elevated, should create the group if needed and add the user:

  ```bat
  net localgroup "OpenVPN Administrators" /add
  net localgroup "OpenVPN Administrators" %USERNAME% /add
  ```

  The group's name is OpenVPN's `ovpn_admin_group` setting;
  `diagnostics().userAuthorized` tells whether the user is in it. An
  elevated installer may run as another account than the app's user: name
  that user explicitly rather than relying on `%USERNAME%`.

Without OpenVPN, `initialize` still succeeds (stage `disconnected`) and
`connect` fails with the `openvpn_not_installed` error code.
`tool/Install-OpenVpn.ps1` can do the installation and the group for your
installer (see [Installing OpenVPN](#installing-openvpn)).

## Installing OpenVPN

`tool/Install-OpenVpn.ps1` is an **optional** helper for your app's
installer. The plugin never calls it, and nothing requires it. It downloads
nothing: your installer ships the official MSI for the machine's
architecture and passes its path. Run it elevated, with Windows PowerShell
5.1 or PowerShell 7:

```bat
powershell.exe -NoProfile -ExecutionPolicy Bypass -File Install-OpenVpn.ps1 ^
  -MsiPath OpenVPN-2.7.8-I002-amd64.msi -Architecture x64 -User "PC01\alice"
```

It:

1. checks the MSI's **SHA-256** against the value pinned in the script for
   `-Architecture` (`x64` or `arm64`), and refuses any other file;
2. checks its **Authenticode** signature: status `Valid`, signer
   `OpenVPN Inc.`;
3. installs it silently, with a verbose log (`-LogPath`, by default in
   `%TEMP%`):
   `msiexec /i <msi> /qn /norestart /l*v <log> ADDLOCAL=OpenVPN,Drivers,Drivers.OvpnDco,Drivers.TAPWindows6`.
   The `OpenVPN` feature holds `openvpn.exe` and the Interactive Service; the
   GUI, the legacy service and EasyRSA are left out;
4. with `-User` (`DOMAIN\name`, a local name, `INTERACTIVE` or a SID),
   creates the group named by `ovpn_admin_group` ("OpenVPN Administrators"
   by default, or `-GroupName`) if it is missing, and adds the user. Without
   `-User`, no group is created or changed.

The MSI is kept open with writes and deletion denied from the hash check
until msiexec ends. `-WhatIf` runs the two checks and only describes steps 3
and 4. `Get-Help .\Install-OpenVpn.ps1 -Full` shows every parameter.

| Exit code | Meaning |
|---|---|
| 0 | done (with `-WhatIf`: checks passed, nothing changed) |
| 1 | unexpected error |
| 2 | invalid argument: missing MSI, bad `-ExpectedSha256`, unknown `-User` |
| 3 | not elevated |
| 4 | SHA-256 mismatch: refused, nothing installed |
| 5 | Authenticode signature not valid or not from "OpenVPN Inc.": refused, nothing installed |
| 6 | msiexec failed (its code and the log path are printed) |
| 7 | the group could not be created or the user not added |
| 3010 | done, Windows must restart to finish (msiexec 3010 or 1641) |

Pinned MSIs: OpenVPN **2.7.8 I002**, `OpenVPN-2.7.8-I002-amd64.msi` and
`OpenVPN-2.7.8-I002-arm64.msi` from
[build.openvpn.net/downloads/releases](https://build.openvpn.net/downloads/releases/),
the files linked from
[openvpn.net/community-downloads](https://openvpn.net/community-downloads/).
OpenVPN publishes GPG signatures (`<file>.asc`) rather than checksums; each
pinned SHA-256 was computed from a file whose signature verifies with
OpenVPN's release key (`F554 A368 7412 CFFE BDEF E0A3 12F5 F7B4 2F2B 01E7`).
To check a pin yourself:

```sh
gpg --recv-keys F554A3687412CFFEBDEFE0A312F5F7B42F2B01E7
gpg --verify OpenVPN-2.7.8-I002-amd64.msi.asc OpenVPN-2.7.8-I002-amd64.msi
sha256sum OpenVPN-2.7.8-I002-amd64.msi
```

For another OpenVPN 2.7 MSI, pass its SHA-256 with `-ExpectedSha256`; the
Authenticode check still applies. The script's Pester tests
(`tool/test`) run in CI on Windows PowerShell 5.1 and PowerShell 7, with
msiexec and the group mocked.

## Usage

```yaml
dependencies:
  openvpn_flutter: ^2.0.0
  openvpn_flutter_windows: ^2.0.0
```

Use `OpenVPN` from `openvpn_flutter` as on the other platforms. What the
plugin answers on its channels (methods, `status` and log shapes, stages,
ignored arguments, error codes) is written down in [CONTRACT.md](CONTRACT.md).
The Windows extras live in this package:

```dart
import 'package:openvpn_flutter_windows/openvpn_flutter_windows.dart';

// Optional, before OpenVPN.initialize(): where the plugin writes its files.
await OpenVpnFlutterWindows.configure(dataDir: r'C:\Users\me\AppData\Local\MyApp\vpn');

final diagnostics = await OpenVpnFlutterWindows.diagnostics();
if (!diagnostics.openvpnInstalled || !diagnostics.serviceRunning) {
  // Ask the user to (re)install the app.
}
```

`diagnostics()` reports the OpenVPN installation (`exePath`, `configDir`,
`openvpnVersion`), the Interactive Service (`serviceInstalled`,
`serviceRunning`, `serviceState`), whether the user may use any
configuration location (`userAuthorized`), the bundled runtime if any
(`bundledOpenvpnPath`, `bundledOpenvpnVersion`) and who would start
`openvpn.exe` (`launchMode`: `service` or `direct`). Driver fields are `null`
until they are implemented.

Connecting is the same as on the other platforms:

```dart
final vpn = OpenVPN();
await vpn.initialize();
try {
  await vpn.connect(ovpnContent, 'Office',
      username: 'me', password: secret,
      expireAt: DateTime.now().add(const Duration(hours: 8)));
} on PlatformException catch (e) {
  // e.code: openvpn_not_installed, openvpn_service_unavailable,
  // openvpn_not_authorized, start_failed, invalid_config, invalid_argument.
}
// Later:
await vpn.disconnect(); // `disconnected` within about 7 s.
```

## What works on Windows

| Part | State |
|---|---|
| `connect` | starts `openvpn.exe` through the Interactive Service and drives it through its management interface; `true` once it runs, `PlatformException` otherwise ([error codes](CONTRACT.md#error-codes)) |
| `username`, `password`, `private_key_password` | given on the management interface when OpenVPN asks (`'Auth'`, `'Private Key'`); never written to a file, never logged |
| `disconnect` | `signal SIGTERM`, then `TerminateProcess` after 5 s; `disconnected` within about 7 s |
| `expire_at` | disconnects at that time while the app runs; in the past: `invalid_argument` |
| `stage`, `vpnstage` | OpenVPN's states translated like Android does ([table](CONTRACT.md#management-interface-states)); `error` on an unexpected stop |
| `status` | `connected_on` (ms) and `byte_in`/`byte_out` from `>BYTECOUNT`, every second |
| `logs`, `vpnlog`, `last_error` | OpenVPN's log (last 1,000 lines) with secrets replaced by `***`; why the last connection failed |
| `configure(dataDir:)` | used; default `%LOCALAPPDATA%\<exe name>\openvpn_flutter` |
| `configure(preferDco:)` | stored, **not used yet**: OpenVPN picks its driver as the configuration says |
| `configure(allowDirectMode:)` | used only with the [bundled runtime](#bundled-runtime-opt-in) in an app that runs elevated; otherwise the service starts `openvpn.exe` |
| `diagnostics` | registry, file version, service state, group membership, bundled runtime, launch mode |
| ignored, as on Darwin | `name`, `bypass_packages`, `allowed_packages` (no per-app VPN on Windows), `cert_is_required` |
| not supported | static challenges (`static-challenge`), HTTP proxy credentials; a connection that survives the app |

**Files.** The configuration and a random management password are written in
the data folder, readable by the current user only, and deleted when the
connection ends. The details, and what each failure gives, are in
[CONTRACT.md](CONTRACT.md#connection-on-windows).

## Bundled runtime (opt-in)

Off by default. When an app turns it on, its build bundles the **official
OpenVPN 2.7.8 runtime of the target architecture only** next to its
executable: `openvpn.exe`, `libcrypto-3-<arch>.dll`, `libssl-3-<arch>.dll`,
`libpkcs11-helper-1.dll` and OpenVPN's license as `openvpn-license.txt`
(x64 or ARM64, never both). Nothing is downloaded when the app runs.

```cmake
# The app's windows/CMakeLists.txt, before include(flutter/generated_plugins.cmake):
set(OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME ON)
```

The same names also work as environment variables of the build
(`OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME=ON`).

**At build time** (`windows/cmake/openvpn_runtime.cmake`, when CMake
configures the app):

1. `OpenVPN-2.7.8-I002-amd64.msi` or `-arm64.msi` is downloaded from
   `https://swupdate.openvpn.org/community/releases/` and must match its
   pinned SHA-256 (the same MSIs and pins as
   [`tool/Install-OpenVpn.ps1`](#installing-openvpn)):

   | MSI | SHA-256 |
   |---|---|
   | `OpenVPN-2.7.8-I002-amd64.msi` | `33104dd02c48cba172612882b1af6276422b1b4340d4c9c84dd2afb4b356fe9f` |
   | `OpenVPN-2.7.8-I002-arm64.msi` | `abbbc6337d5770639154c9baa8673640a005a0ec829856c2565fd5d84481f12f` |

2. It is unpacked by an administrative install (`msiexec /a`): this only
   extracts files in the build folder; no service, driver or registry entry
   is installed on the build machine.
3. The MSI and the four binaries must have a valid Authenticode signature by
   "OpenVPN Inc.", the PE machine of the target (`0x8664` or `0xAA64`), and
   `openvpn.exe` must be version 2.7.8. Any failure stops the build.

Offline builds: set `OPENVPN_FLUTTER_WINDOWS_RUNTIME_MSI` to a local copy of
the same MSI (same SHA-256 check), or `OPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR` to
a folder that already holds the four files, such as `bin` of an OpenVPN
2.7.8 installation of the same architecture (signature, architecture and
version are still checked; there is no SHA-256 to compare). Use absolute
paths. CI builds the example with the option for x64 and ARM64 and checks the
bundled files, and that an altered MSI, an altered `openvpn.exe` and an
`openvpn.exe` of the other architecture are refused.

**What it changes, and what it does not:**

- **The Interactive Service never uses the bundled `openvpn.exe`.** The
  service only starts the `openvpn.exe` of the OpenVPN installation (its
  `exe_path` in `HKLM\SOFTWARE\OpenVPN`). In the default mode, for an app
  that runs as a standard user, the bundled runtime is therefore not used at
  all, and every [requirement](#requirements) stays.
- **Direct mode** is where it is used: with
  `OpenVpnFlutterWindows.configure(allowDirectMode: true)` **and** an app
  that runs **elevated** (as administrator, for example with a
  `requireAdministrator` manifest), `connect` starts the bundled `openvpn.exe`
  itself, without the Interactive Service and without the "OpenVPN
  Administrators" group. Elevation is required: without the service,
  `openvpn.exe` sets up the adapter, routes and DNS itself. It then runs with
  the app's full rights, without the service's checks on options, so any
  script of the configuration (`up`, `down`…) runs as administrator too. It
  is stopped like in the service mode (`signal SIGTERM`, then
  `TerminateProcess`), and also when the app exits or crashes (job object).
  `diagnostics().launchMode` tells which mode the next `connect` uses.
- **The drivers are not bundled.** The ovpn-dco and TAP-Windows6 drivers
  (and the service) still come from the official OpenVPN installer, run by
  the app's installer; without a driver, `openvpn.exe` cannot open a tunnel
  in either mode. Keep the installed OpenVPN at a compatible 2.7.x version.
- **Updates.** The bundled version is fixed by this package (2.7.8, pinned
  hashes). An OpenVPN security release means a new version of this package
  and a rebuild of the app.
- Not bundled: the Visual C++ runtime (`vcruntime140.dll`), which the app
  already needs; OpenSSL's `legacy` provider; `openvpnserv.exe`, `tapctl.exe`
  and the GUI. The DLL names are OpenVPN's: another plugin that bundles DLLs
  with the same names (`libcrypto-3-x64.dll`…) would overwrite them or be
  overwritten.
- Building needs Windows PowerShell and `msiexec` (always present). CI runs
  as administrator; `msiexec /a` as a standard user has not been tried on a
  developer machine (use `OPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR` if it is
  refused). Very deep build folders may exceed Windows' path limit during
  the extraction.

**License of the bundled binaries.** `openvpn.exe` is OpenVPN, under the
**GPL-2.0** with linking exceptions for OpenSSL and Apache-2.0 libraries;
OpenSSL 3 (`libcrypto`, `libssl`) is under the Apache-2.0 and
pkcs11-helper under a BSD or GPL-2.0 license; "OpenVPN" is a trademark of
OpenVPN Inc. They are separate programs that the plugin starts as a process,
not linked to it. An app that ships them redistributes them and must meet
those licenses, in particular for the GPL-2.0: keep `openvpn-license.txt`
with the app, and give the **corresponding source code** with it or a
written offer for it (GPL-2.0 section 3), for example the OpenVPN 2.7.8
source (`https://swupdate.openvpn.org/community/releases/openvpn-2.7.8.tar.gz`,
tag `v2.7.8` of `github.com/OpenVPN/openvpn`) and the sources of the
bundled libraries. This is a summary, not legal advice.

## Example

`example/` is a Windows app that connects with a `.ovpn` file, a username, a
password and an optional expiry, and shows the stage, the last error, the
status, the log and the diagnostics:

```sh
cd example
flutter run -d windows
```

## Development

On Windows, with Visual Studio's "Desktop development with C++" workload:

```bat
cd example
flutter build windows --debug
build\windows\x64\plugins\openvpn_flutter_windows\Debug\openvpn_flutter_windows_test.exe
```

The last command runs the plugin's C++ unit tests (GoogleTest), built along
with the example. `flutter analyze`, `dart format` and `flutter test` also
run on macOS and Linux. The C++ code that does not depend on Windows (the
state translation, the service and management protocols, the management
client and the whole session, against fakes) builds and runs its tests
anywhere:

```sh
cmake -S windows/test/portable -B build/portable
cmake --build build/portable
ctest --test-dir build/portable --output-on-failure
```

The install helper's tests need [Pester](https://pester.dev) 5 on Windows:

```powershell
Invoke-Pester -Path tool/test -Output Detailed
```

## License

GPL-3.0, like `openvpn_flutter`. OpenVPN itself is not distributed with this
package; with the opt-in [bundled runtime](#bundled-runtime-opt-in), the app's
build fetches it, under its own licenses.
