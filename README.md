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
  installer put on the machine, found through `HKLM\SOFTWARE\OpenVPN`.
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
`serviceRunning`, `serviceState`) and whether the user may use any
configuration location (`userAuthorized`). Driver fields are `null` until
they are implemented.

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
| `configure(preferDco:, allowDirectMode:)` | stored, **not used yet**: OpenVPN picks its driver as the configuration says, and `openvpn.exe` is always started by the service |
| `diagnostics` | registry, file version, service state, group membership |
| ignored, as on Darwin | `name`, `bypass_packages`, `allowed_packages` (no per-app VPN on Windows), `cert_is_required` |
| not supported | static challenges (`static-challenge`), HTTP proxy credentials; a connection that survives the app |

**Files.** The configuration and a random management password are written in
the data folder, readable by the current user only, and deleted when the
connection ends. The details, and what each failure gives, are in
[CONTRACT.md](CONTRACT.md#connection-on-windows).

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
package.
