# openvpn_flutter_windows

> **Under development — not usable yet.** `2.0.0-dev.1` is the package
> skeleton: the channels answer with placeholders, and `connect` fails with
> `not_implemented`. Only the read-only detection of the installed OpenVPN is
> real.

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
- Standard users: the Interactive Service only accepts configurations from
  OpenVPN's global `config` folder unless the user belongs to the
  "OpenVPN Administrators" group. How the installer should handle this is
  being settled (see `tool/risk1/`).

Without OpenVPN, `initialize` still succeeds (stage `disconnected`) and
`connect` will fail with the `openvpn_not_installed` error code.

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

// Optional, before OpenVPN.initialize().
await OpenVpnFlutterWindows.configure(preferDco: true);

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

## Status

| Part | State |
|---|---|
| Channels `vpncontrol`, `vpnstage`, `vpnlog` | registered; placeholder answers (`disconnected`, empty status and logs) |
| `connect` | `PlatformException(not_implemented)` |
| `configure` | stores the options; not used yet |
| `diagnostics` | real: registry, file version, service state, group membership |
| Interactive Service client, management interface | next step |

## Example

`example/` is a Windows app that shows the stage, the status and the
diagnostics:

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
management state translation) builds and runs its tests anywhere:

```sh
cmake -S windows/test/portable -B build/portable
cmake --build build/portable
ctest --test-dir build/portable --output-on-failure
```

## License

GPL-3.0, like `openvpn_flutter`. OpenVPN itself is not distributed with this
package.
