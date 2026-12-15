## Unreleased

First stable release, prepared for 2.0.0. **Not yet tried on a real machine
or against a real OpenVPN server:** everything below is built and tested in
CI only (x64 and ARM64 Windows runners, fake Interactive Service and fake
management interface).

* `connect` and `disconnect` work from end to end: `openvpn.exe` is started
  by the OpenVPN 2.7 Interactive Service and driven through its management
  interface (stages, log, byte counts, credentials, private key password).
* `connect` answers `true` once `openvpn.exe` runs, or a `PlatformException`:
  `invalid_config`, `invalid_argument` (including an `expire_at` in the past),
  `openvpn_not_installed`, `openvpn_service_unavailable`,
  `openvpn_not_authorized` or `start_failed`. `name`, `bypass_packages`,
  `allowed_packages` and `cert_is_required` are ignored, as on Darwin.
* `disconnect` sends `signal SIGTERM`, then kills `openvpn.exe` after 5 s;
  `disconnected` comes within about 7 s. `expire_at` disconnects at that time
  while the app runs.
* `status` (`connected_on`, `byte_in`, `byte_out`) and `last_error` are real.
* The configuration and the management password are written in the data
  folder (default `%LOCALAPPDATA%\<exe name>\openvpn_flutter`, or
  `configure(dataDir:)`), readable by the current user only, and deleted when
  the connection ends. No secret is logged.
* The example app connects with a `.ovpn` file and shows the log.
* Optional `tool/Install-OpenVpn.ps1` for an app's elevated installer: checks
  the shipped OpenVPN MSI against a pinned SHA-256 (2.7.8 I002, x64 and
  arm64) and its Authenticode signature ("OpenVPN Inc."), installs it with
  `msiexec /qn`, and can add a user to the OpenVPN administrators group.
  It downloads nothing. Tested with Pester in CI.
* Opt-in bundled runtime: `OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME=ON` bundles
  the official OpenVPN 2.7.8 `openvpn.exe` and its DLLs of the target
  architecture, obtained at build time from the SHA-256-pinned MSI and
  checked (Authenticode "OpenVPN Inc.", PE machine, version), with
  OpenVPN's license. A local MSI or folder serves offline builds. Off by
  default: nothing changes for apps that do not opt in.
* `configure(allowDirectMode: true)` now starts the bundled `openvpn.exe`
  directly when the app runs elevated; otherwise the Interactive Service
  still starts the system's `openvpn.exe`. Direct mode stays off by default
  and only serves apps that run as administrator: the Interactive Service
  never uses the bundled runtime, so a standard user still needs the
  official installer and the "OpenVPN Administrators" group.
* `diagnostics()`: `bundledOpenvpnPath`, `bundledOpenvpnVersion`,
  `launchMode`.
* Documentation: README rewritten for the release (what the package does
  and does not do, requirements, diagnostics, every error code, bundled
  runtime and direct mode, architectures, licenses, known limitations);
  every public Dart API documented (`public_member_api_docs` enabled);
  example README with the test procedure.
* pub.dev metadata: description, `documentation`, topics.

## 2.0.0-dev.1

* Package skeleton, implementing `openvpn_flutter` 2.x on Windows (C++
  plugin, no Dart plugin class).
* Registers the `vpncontrol`, `vpnstage` and `vpnlog` channels with
  placeholder answers: stage `disconnected`, empty status and logs; `connect`
  fails with `not_implemented`.
* `OpenVpnFlutterWindows.configure()` and `diagnostics()` on the package's own
  channel; diagnostics read the installed OpenVPN (`HKLM\SOFTWARE\OpenVPN`,
  version of `openvpn.exe`) and the `OpenVPNServiceInteractive` service.
* Events are delivered on the platform thread.
* Targets OpenVPN 2.7.x (not tested yet).
