# openvpn_flutter_windows

Windows implementation of [`openvpn_flutter`](https://pub.dev/packages/openvpn_flutter)
2.x, as a federated plugin (`implements: openvpn_flutter`). Apps keep using
the `OpenVPN` class of `openvpn_flutter`; on Windows, this package answers its
channels by driving the **official OpenVPN 2.7 Interactive Service**
(`OpenVPNServiceInteractive`), with the ovpn-dco or TAP-Windows6 driver
installed by the official OpenVPN installer.

> **Not yet tried on a real machine.** Every part is built and tested in CI
> on x64 and ARM64 Windows runners, against a fake Interactive Service and a
> fake management interface, and the bundled runtime's `openvpn.exe` is run
> there with `--version`. No tunnel has been opened with this version yet,
> neither on a physical PC nor in a VM, and no real OpenVPN server has been
> used. The protocol with the Interactive Service was checked once by hand on
> an ARM64 VM with OpenVPN 2.7.8 (`tool/risk1`, in the repository). Treat
> this release as untested in production until that is done.

**Contents:** [What it does](#what-it-does) ·
[What it does not do](#what-it-does-not-do) · [Installation](#installation) ·
[Requirements](#requirements) · [Installing OpenVPN](#installing-openvpn) ·
[Usage](#usage) · [Diagnostics](#diagnostics) · [Error codes](#error-codes) ·
[What works on Windows](#what-works-on-windows) ·
[Bundled runtime and direct mode](#bundled-runtime-opt-in) ·
[Architectures](#architectures) · [Licenses](#licenses) ·
[Known limitations](#known-limitations) · [Example](#example) · [Contract](#contract) ·
[Development](#development)

## What it does

- Answers `openvpn_flutter`'s channels on Windows (`vpncontrol`, `vpnstage`,
  `vpnlog`): `initialize`, `connect`, `disconnect`, `stage`, `status`, `logs`,
  `last_error`. What it answers, method by method, is written down in
  [CONTRACT.md](CONTRACT.md), and tested against the real `openvpn_flutter`
  Dart code.
- Starts `openvpn.exe` through the **Interactive Service** of the OpenVPN
  installed on the machine (found through `HKLM\SOFTWARE\OpenVPN`), so the app
  runs as a **standard user**: the service does the privileged network
  changes.
- Drives `openvpn.exe` through its **management interface** on the loopback:
  stages, log, byte counts, username and password, private key password.
  Events are delivered on Flutter's platform thread.
- Adds a small Windows-only API, [`OpenVpnFlutterWindows`](#usage):
  `configure()` (data folder, direct mode) and `diagnostics()` (what the
  plugin finds on the machine).
- Ships an **optional** PowerShell helper for the app's installer,
  [`tool/Install-OpenVpn.ps1`](#installing-openvpn), that checks the official
  OpenVPN MSI (pinned SHA-256 and Authenticode) and installs it.
- Offers an **opt-in** CMake mode that bundles the official `openvpn.exe` with
  the app at build time, used only by apps that run as administrator
  ([details and limits](#bundled-runtime-opt-in)).

The plugin is C++ only (no Dart plugin class), built from source by MSVC with
the app.

## What it does not do

- **It does not install OpenVPN, its service or its drivers**, and does not
  download anything at run time. The package holds no binary and no Flutter
  asset. The app's own installer must install OpenVPN 2.7 (see
  [Requirements](#requirements)).
- It never writes to `HKLM` and never runs `pnputil` or any driver
  installation.
- It does not make a standard user able to connect without the
  "OpenVPN Administrators" group: that membership is required by the
  Interactive Service ([below](#requirements)). The bundled runtime does not
  change this: **a standard user always goes through the official installer
  and the Interactive Service**.
- No per-app VPN (`bypass_packages`, `allowed_packages` are ignored, as on
  Darwin), no static challenge (`static-challenge`), no HTTP proxy
  credentials.
- The connection does not survive the app: when the app exits, `openvpn.exe`
  is stopped. `expire_at` is a timer of the app.
- It does not pick the driver: `configure(preferDco:)` is stored but not used
  yet, and the driver fields of `diagnostics()` are always `null`.
- It does not check the OpenVPN version: any installation whose registry key
  and `openvpn.exe` exist is used; `diagnostics().openvpnVersion` reports it.
  Only 2.7.x is targeted.

## Installation

```yaml
dependencies:
  openvpn_flutter: ^2.0.0
  openvpn_flutter_windows: ^2.0.0
```

No code is needed to register the plugin: thanks to
`implements: openvpn_flutter`, Flutter registers its native side in Windows
builds, and `OpenVPN` from `openvpn_flutter` then works on Windows as on the
other platforms. The dependency is still needed, because `openvpn_flutter`
does not (yet) name this package as its Windows implementation.

This package depends on `flutter` and `openvpn_flutter` only. It has no
effect on the other platforms.

## Requirements

- **Windows 10 or 11, x64 or ARM64.** ovpn-dco needs Windows 10 version 2004
  or later; TAP-Windows6 is the fallback.
- **OpenVPN 2.7.x community edition**, installed by **your app's installer**
  from the official signed MSI of the machine's architecture
  ([openvpn.net/community-downloads](https://openvpn.net/community-downloads/)),
  with the Interactive Service and the ovpn-dco driver (TAP-Windows6 as a
  fallback). [`tool/Install-OpenVpn.ps1`](#installing-openvpn) can do it.
- **The Interactive Service (`OpenVPNServiceInteractive`) installed and
  running** (automatic start, the MSI's default).
- **The app's user in the local "OpenVPN Administrators" group** (or an
  administrator). The plugin writes the configuration in its data folder,
  under `%LOCALAPPDATA%`; the Interactive Service only starts a configuration
  from outside OpenVPN's global `config` folder for members of that group,
  and refuses it for other users (`openvpn_not_authorized`). The group's name
  is OpenVPN's `ovpn_admin_group` setting. The membership took effect at
  once, without a new session, in the manual test on the ARM64 VM
  (`tool/risk1/RESULTATS.md`, in the repository). The app's installer, which
  runs elevated, should create the group if needed and add the user, for
  example with `tool/Install-OpenVpn.ps1 -User`, or:

  ```bat
  net localgroup "OpenVPN Administrators" /add
  net localgroup "OpenVPN Administrators" "PC01\alice" /add
  ```

  An elevated installer may run as another account than the app's user (when
  an administrator types their credentials): name the user explicitly rather
  than relying on `%USERNAME%`.

Without OpenVPN, `initialize` still succeeds (stage `disconnected`) and
`connect` fails with `openvpn_not_installed`. `diagnostics()` tells the app
which requirement is missing.

## Installing OpenVPN

`tool/Install-OpenVpn.ps1` is an **optional** helper for your app's
installer. It is published with the package; the plugin never calls it, and
nothing requires it. It downloads nothing: your installer ships the official
MSI for the machine's architecture and passes its path. Run it elevated, with
Windows PowerShell 5.1 or PowerShell 7:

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

| MSI | SHA-256 |
|---|---|
| `OpenVPN-2.7.8-I002-amd64.msi` | `33104dd02c48cba172612882b1af6276422b1b4340d4c9c84dd2afb4b356fe9f` |
| `OpenVPN-2.7.8-I002-arm64.msi` | `abbbc6337d5770639154c9baa8673640a005a0ec829856c2565fd5d84481f12f` |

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
Authenticode check still applies. The script's Pester tests run in CI on
Windows PowerShell 5.1 and PowerShell 7, with msiexec and the group mocked:
no real MSI is installed and no real group is created there.

## Usage

Use `OpenVPN` from `openvpn_flutter` as on the other platforms:

```dart
import 'package:flutter/services.dart';
import 'package:openvpn_flutter/openvpn_flutter.dart';

final vpn = OpenVPN();
await vpn.initialize();
try {
  await vpn.connect(ovpnContent, 'Office',
      username: 'me', password: secret,
      expireAt: DateTime.now().add(const Duration(hours: 8)));
} on PlatformException catch (e) {
  // e.code: see "Error codes" below.
}
// Later:
await vpn.disconnect(); // `disconnected` within about 7 s.
```

The Windows extras live in this package. Both calls are optional:

```dart
import 'package:openvpn_flutter_windows/openvpn_flutter_windows.dart';

// Before OpenVPN.initialize(): where the plugin writes its files.
await OpenVpnFlutterWindows.configure(
    dataDir: r'C:\Users\me\AppData\Local\MyApp\vpn');

final diagnostics = await OpenVpnFlutterWindows.diagnostics();
if (!diagnostics.openvpnInstalled || !diagnostics.serviceRunning) {
  // Ask the user to (re)install the app.
} else if (diagnostics.userAuthorized == false) {
  // The user is not in diagnostics.adminGroup: connect would fail with
  // openvpn_not_authorized.
}
```

`configure` options, each used by the next `connect`:

| Option | Default | Effect |
|---|---|---|
| `dataDir` | `%LOCALAPPDATA%\<exe name>\openvpn_flutter` | folder for the configuration and the management password of the running connection |
| `preferDco` | `true` | stored, **not used yet**: OpenVPN picks its driver as the configuration says |
| `allowDirectMode` | `false` | lets an **elevated** app built with the bundled runtime start `openvpn.exe` itself ([direct mode](#bundled-runtime-opt-in)); no effect otherwise |

An unknown option or a wrong type fails with `invalid_argument`.

## Diagnostics

`OpenVpnFlutterWindows.diagnostics()` reads the machine (registry, file
versions, service manager, the user's token) and changes nothing. Each field
of `WindowsDiagnostics`, with its key in `raw`:

| Field (`raw` key) | Value |
|---|---|
| `openvpnInstalled` (`openvpn_installed`) | `HKLM\SOFTWARE\OpenVPN` exists (64-bit view) |
| `installDir` (`install_dir`) | default value of that key |
| `exePath` (`exe_path`) | the `openvpn.exe` the Interactive Service starts (`exe_path`, else `<installDir>\bin\openvpn.exe`) |
| `configDir` (`config_dir`) | OpenVPN's global configuration folder |
| `openvpnVersion` (`openvpn_version`) | product version of `exePath`, e.g. `2.7.8` |
| `adminGroup` (`ovpn_admin_group`) | the group the service trusts, "OpenVPN Administrators" by default |
| `userAuthorized` (`user_authorized`) | the user's token holds the built-in Administrators group or `adminGroup`; `null` if unknown |
| `serviceInstalled` (`service_installed`) | `OpenVPNServiceInteractive` exists |
| `serviceRunning` (`service_running`) | it is running |
| `serviceState` (`service_state`) | `stopped`, `start_pending`, `running`, `stop_pending`… |
| `serviceStartType` (`service_start_type`) | `auto`, `manual`, `disabled`… |
| `dcoAvailable`, `tapAvailable`, `activeDriver` | always `null`: not detected yet |
| `bundledOpenvpnPath` (`bundled_openvpn_path`) | the bundled `openvpn.exe` next to the app's executable, or `null` without the bundled runtime |
| `bundledOpenvpnVersion` (`bundled_openvpn_version`) | its product version |
| `launchMode` (`launch_mode`) | who would start `openvpn.exe` for a `connect` now: `service` or `direct` |

To follow a connection, use `OpenVPN`'s `stageStream`, `logStream`,
`lastError()` and `status()`: `last_error` tells why the last connection
failed or stopped, and the log (last 1,000 lines, secrets replaced by `***`)
is OpenVPN's own.

## Error codes

`PlatformException` codes, taken from the plugin's C++ code
(`windows/vpn_session.h`, `windows/interactive_service_protocol.h`,
`windows/openvpn_flutter_windows_plugin.cpp`). The same list, with the
Interactive Service's answers, is in [CONTRACT.md](CONTRACT.md#error-codes).

| Code | Channel and method | When |
|---|---|---|
| `invalid_argument` | `vpncontrol` `connect` | the arguments are not a map, a string argument (`config`, `username`, `password`, `private_key_password`) is not a String, `expire_at` is not an int, or `expire_at` is in the past |
| `invalid_config` | `vpncontrol` `connect` | `config` is missing or empty |
| `openvpn_not_installed` | `vpncontrol` `connect` | `HKLM\SOFTWARE\OpenVPN` is missing, or its `openvpn.exe` does not exist |
| `openvpn_service_unavailable` | `vpncontrol` `connect` | `OpenVPNServiceInteractive` is not installed or not running, its pipe `\\.\pipe\openvpn\service` does not exist, or it stays busy |
| `openvpn_not_authorized` | `vpncontrol` `connect` | the service refused the start (`0x20000001`): the user is not in the "OpenVPN Administrators" group, or an option is outside the service's whitelist. The message is the service's own |
| `start_failed` | `vpncontrol` `connect` | any other failure: another service error code (in hexadecimal at the start of the message), no or unexpected answer, a pipe error; the data folder or its files cannot be written, or `%LOCALAPPDATA%` cannot be found; no free loopback port; another `connect` is still starting; in direct mode, the bundled `openvpn.exe` cannot be started |
| `invalid_argument` | `control` `configure` | the arguments are not a map, or an option is unknown or has a wrong type |

Any other method answers `notImplemented` (a `MissingPluginException` in
Dart). Failures after `connect` returned `true` (credentials refused,
`openvpn.exe` stopping) are not exceptions: they come as the stages
`auth_failed` or `error`, then `disconnected`, and `last_error` explains them
([table](CONTRACT.md#connection-on-windows)). In direct mode,
`openvpn_not_installed`, `openvpn_service_unavailable` and
`openvpn_not_authorized` do not occur.

## What works on Windows

| Part | State |
|---|---|
| `connect` | starts `openvpn.exe` through the Interactive Service and drives it through its management interface; `true` once it runs, `PlatformException` otherwise ([error codes](#error-codes)) |
| `username`, `password`, `private_key_password` | given on the management interface when OpenVPN asks (`'Auth'`, `'Private Key'`); never written to a file, never logged |
| `disconnect` | `signal SIGTERM`, then `TerminateProcess` after 5 s; `disconnected` within about 7 s |
| `expire_at` | disconnects at that time while the app runs; in the past: `invalid_argument` |
| `stage`, `vpnstage` | OpenVPN's states translated like Android does ([table](CONTRACT.md#management-interface-states)); `error` on an unexpected stop |
| `status` | `connected_on` (ms) and `byte_in`/`byte_out` from `>BYTECOUNT`, every second |
| `logs`, `vpnlog`, `last_error` | OpenVPN's log (last 1,000 lines) with secrets replaced by `***`; why the last connection failed |
| `request_permission`, `open_vpn_settings` | `true` and `false`, like Darwin |
| ignored, as on Darwin | `name`, `bypass_packages`, `allowed_packages`, `cert_is_required`, and `initialize`'s iOS and Android arguments |

**Files.** The configuration and a random management password are written in
the data folder, readable by the current user only, and deleted when the
connection ends; files left by a killed app are deleted by the next
`connect`. The details are in
[CONTRACT.md](CONTRACT.md#connection-on-windows).

## Bundled runtime (opt-in)

**In short:** the bundled `openvpn.exe` is used **only** by an app that runs
**as administrator** and calls `configure(allowDirectMode: true)`. The
Interactive Service never uses it. An app that runs as a standard user (the
normal case) gets nothing from it: it still needs the official installer,
the Interactive Service and the "OpenVPN Administrators" group.

Off by default. The executable is bundled only in a Windows build of an app
that sets `OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME` to `ON`. That build then
places the **official OpenVPN 2.7.8 runtime of the target architecture
only** next to the app's executable: `openvpn.exe`, `libcrypto-3-<arch>.dll`,
`libssl-3-<arch>.dll`, `libpkcs11-helper-1.dll` and OpenVPN's license as
`openvpn-license.txt` (x64 or ARM64, never both). Nothing is downloaded when
the app runs.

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
   [`tool/Install-OpenVpn.ps1`](#installing-openvpn)).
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

**Who starts `openvpn.exe`** (`diagnostics().launchMode`):

| `allowDirectMode` | bundled `openvpn.exe` | app elevated | Started by |
|---|---|---|---|
| `false` (default) | any | any | the Interactive Service, with the system's `openvpn.exe` (`service`) |
| `true` | no | any | the Interactive Service (`service`) |
| `true` | yes | no | the Interactive Service (`service`) |
| `true` | yes | yes | the plugin, with the bundled `openvpn.exe` (`direct`) |

- **The Interactive Service never uses the bundled `openvpn.exe`.** It only
  starts the `openvpn.exe` of the OpenVPN installation (its `exe_path` in
  `HKLM\SOFTWARE\OpenVPN`). For an app that runs as a standard user, the
  bundled runtime only adds weight, and every [requirement](#requirements)
  stays.
- **Direct mode** needs an app that runs **elevated** (as administrator, for
  example with a `requireAdministrator` manifest): without the service,
  `openvpn.exe` sets up the adapter, routes and DNS itself. It then runs with
  the app's full rights, without the service's checks on options, so any
  script of the configuration (`up`, `down`…) runs as administrator too.
  It needs neither the Interactive Service nor the group. It is stopped like
  in the service mode (`signal SIGTERM`, then `TerminateProcess`), and also
  when the app exits or crashes (job object).
- **The drivers are not bundled.** The ovpn-dco and TAP-Windows6 drivers
  still come from the official OpenVPN installer; without a driver,
  `openvpn.exe` cannot open a tunnel in either mode. Keep the installed
  OpenVPN at a compatible 2.7.x version.
- **Updates.** The bundled version is fixed by this package (2.7.8, pinned
  hashes). An OpenVPN security release means a new version of this package
  and a rebuild of the app.
- Not bundled: the Visual C++ runtime (`vcruntime140.dll`), which the app
  already needs; OpenSSL's `legacy` provider; `openvpnserv.exe`, `tapctl.exe`
  and the GUI. The DLL names are OpenVPN's: another plugin that bundles DLLs
  with the same names (`libcrypto-3-x64.dll`…) would overwrite them or be
  overwritten.
- Building needs Windows PowerShell and `msiexec` (always present). CI runs
  as administrator; `msiexec /a` as a standard user has not been tried (use
  `OPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR` if it is refused). Very deep build
  folders may exceed Windows' path limit during the extraction.

## Architectures

| Architecture | Plugin | Bundled runtime | CI |
|---|---|---|---|
| x64 | built from source by MSVC with the app | `OpenVPN-2.7.8-I002-amd64.msi` | `windows-2022`: example build, C++ tests, with and without the bundled runtime |
| ARM64 | built from source by MSVC with the app | `OpenVPN-2.7.8-I002-arm64.msi` | `windows-11-arm`: same jobs |
| x86 (32-bit) | not supported by Flutter | refused by the build | — |

The OpenVPN installed on the machine must match its architecture (the MSI of
`tool/Install-OpenVpn.ps1 -Architecture`).

## Licenses

- **This package**: GPL-3.0, like `openvpn_flutter` ([LICENSE](LICENSE)).
- **OpenVPN** is not distributed with this package. Without the bundled
  runtime, the app uses the OpenVPN that its installer installed; if that
  installer ships the official MSI, the app redistributes it under
  OpenVPN's license.
- **With the bundled runtime**, the app's build fetches and ships OpenVPN's
  binaries: `openvpn.exe` is under the **GPL-2.0** with linking exceptions
  for OpenSSL and Apache-2.0 libraries; OpenSSL 3 (`libcrypto`, `libssl`)
  is under the Apache-2.0, and pkcs11-helper under a BSD or GPL-2.0 license;
  "OpenVPN" is a trademark of OpenVPN Inc. They are separate programs that
  the plugin starts as a process, not linked to it. **An app that ships them
  must:**
  - keep `openvpn-license.txt` (copied automatically next to the
    executable) with the app;
  - give the **corresponding source code** with the app, or a written offer
    for it (GPL-2.0 section 3), for example the OpenVPN 2.7.8 source
    (`https://swupdate.openvpn.org/community/releases/openvpn-2.7.8.tar.gz`,
    tag `v2.7.8` of `github.com/OpenVPN/openvpn`) and the sources of the
    bundled libraries;
  - respect OpenVPN Inc.'s trademark.

This is a summary, not legal advice.

## Known limitations

- **Not tried on a real machine yet** (see the note at the top): no tunnel,
  no real server, no standard user session, no direct mode connection.
- `configure(preferDco:)` is not used, and `dcoAvailable`, `tapAvailable` and
  `activeDriver` are always `null`.
- The OpenVPN version is not checked; only 2.7.x is targeted.
- No static challenge, no HTTP proxy credentials, no per-app VPN.
- The connection stops with the app; `expire_at` only works while the app
  runs.
- One connection at a time: a new `connect` stops the running one, and a
  second `connect` while the first is starting fails with `start_failed`.
- If Windows refuses to let the user kill `openvpn.exe` after `SIGTERM`, the
  plugin sends `error`, then `disconnected`, and `openvpn.exe` may keep
  running ([CONTRACT.md](CONTRACT.md#connection-on-windows); not seen so
  far).
- The bundled runtime is pinned to OpenVPN 2.7.8 I002; a new OpenVPN release
  needs a new version of this package.
- `tool/Install-OpenVpn.ps1` has only been tested with mocks: a real msiexec
  run and a real group creation are still to be tried.

## Example

[`example/`](example/) is a Windows app that connects with a `.ovpn` file, a
username, a password and an optional expiry, and shows the stage, the last
error, the status, the log and the diagnostics. See its
[README](example/README.md) for the procedure.

## Contract

[CONTRACT.md](CONTRACT.md) describes the channels, methods, arguments,
`status` and log shapes, stages and error codes, against `openvpn_flutter`
2.0.2, and how this package implements them on Windows. Its reference cases
(`test/fixtures/contract_cases.json`) are run by both the Dart and the C++
tests.

## Development

On Windows, with Visual Studio's "Desktop development with C++" workload:

```bat
cd example
flutter build windows --debug
build\windows\x64\plugins\openvpn_flutter_windows\Debug\openvpn_flutter_windows_test.exe
```

The last command runs the plugin's C++ unit tests (GoogleTest), built along
with the example (`build\windows\arm64\…` on ARM64). `flutter analyze`,
`dart format` and `flutter test` also run on macOS and Linux. The C++ code
that does not depend on Windows (the state translation, the service and
management protocols, the management client and the whole session, against
fakes) builds and runs its tests anywhere:

```sh
cmake -S windows/test/portable -B build/portable
cmake --build build/portable
ctest --test-dir build/portable --output-on-failure
```

The install helper's tests need [Pester](https://pester.dev) 5 on Windows:

```powershell
Invoke-Pester -Path tool/test -Output Detailed
```

Issues: [github.com/Spokplacenta/openvpn_flutter_windows/issues](https://github.com/Spokplacenta/openvpn_flutter_windows/issues).
