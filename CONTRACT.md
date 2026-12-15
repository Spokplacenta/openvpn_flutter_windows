# Channel contract

`openvpn_flutter` has no platform interface class: its contract with the
native side is the set of platform channels below, as used by the Dart code
of `openvpn_flutter` 2.x. This document describes that contract and how this
package implements it on Windows.

- **Reference version**: `openvpn_flutter` **2.0.2**, commit
  [`9c4717fa7b50f77a06583fbd879f87370c43e6eb`](https://github.com/nizwar/openvpn_flutter/commit/9c4717fa7b50f77a06583fbd879f87370c43e6eb)
  ("Release 2.0.2").
- **Sources**: `lib/src/vpn_engine.dart`, `lib/src/model/*.dart`,
  `android/…/OpenVPNFlutterPlugin.java`, `android/…/VpnController.java` and
  `darwin/…/OpenVPNFlutterPlugin.swift` at that commit.
- **Reference cases**: [`test/fixtures/contract_cases.json`](test/fixtures/contract_cases.json).
  [`test/contract_test.dart`](test/contract_test.dart) runs them through the
  real `openvpn_flutter` code (`VPNStage.fromRaw`, `VpnStatus.fromNative`,
  `VpnLog.fromMap`), after a round trip through the channels' codec. The C++
  tests under `windows/test` read the same file, so the Dart and the native
  sides cannot drift apart.

Package status: `2.0.0-dev.1`. Every method below is implemented on Windows;
see [Connection on Windows](#connection-on-windows) for what `connect` and
`disconnect` do there.

## Channels

| Channel | Kind | Owner |
|---|---|---|
| `id.laskarmedia.openvpn_flutter/vpncontrol` | `MethodChannel` | `openvpn_flutter` |
| `id.laskarmedia.openvpn_flutter/vpnstage` | `EventChannel` | `openvpn_flutter` |
| `id.laskarmedia.openvpn_flutter/vpnlog` | `EventChannel` | `openvpn_flutter` |
| `id.spokplacenta.openvpn_flutter_windows/control` | `MethodChannel` | this package (Windows-only options, see the README) |

All channels use the standard codec. The names are checked against the C++
constants by `test/channel_names_test.dart`.

## Methods of `vpncontrol`

| Method | Arguments sent by the Dart side | Answer |
|---|---|---|
| `initialize` | map: `groupIdentifier`, `providerBundleIdentifier`, `localizedDescription` (always present, may be `null`); `show_traffic_in_notification`, `disconnect_on_task_removed` (only when not `null`) | `String`: the current raw stage |
| `connect` | map: `config` (String), `name`, `username`, `password`, `bypass_packages` (List, `[]` by default), `allowed_packages` (List, `[]`), `cert_is_required` (bool or `null`), `private_key_password`, `expire_at` (int, ms since the epoch, or `null`) | `bool`: `true` once the connection is starting, `false` when it does not start (permission refused). `null` is read as `true`. Failures are `PlatformException`s. |
| `disconnect` | none | `null`. The Dart side then waits up to 10 s for a stage of the *disconnected* group. |
| `stage` | none | `String`: the current raw stage |
| `status` | none | map, see [`status`](#status). Only called while the stage is `connected`, then every second. |
| `logs` | none | `List` of maps, see [`vpnlog`](#vpnlog-and-logs) |
| `last_error` | none | `String` or `null`: why the last connection failed or stopped |
| `request_permission` | none | Only called on Android. Windows answers `true`, like Darwin. |
| `open_vpn_settings` | none | Only called on Android. Windows answers `false`, like Darwin. |
| `dispose` | none | No longer called by the 2.0.2 Dart code. Windows answers `null`. |

Any other method answers `notImplemented`.

### Arguments ignored on Windows

As on Darwin, which only reads `config`, `name`, `username`, `password`,
`private_key_password` and `expire_at`, the Windows plugin ignores without
error:

- `initialize`: `groupIdentifier`, `providerBundleIdentifier`,
  `localizedDescription`, `show_traffic_in_notification`,
  `disconnect_on_task_removed`;
- `connect`: `bypass_packages`, `allowed_packages` (per-app VPN has no
  Windows equivalent) and `cert_is_required` (OpenVPN 2.7 reads the
  configuration as it is).

`name` has no system-level use on Windows. `expire_at` disconnects at that
time while the app runs (a timer of the plugin: unlike Android, nothing ends
the connection once the app is gone, see below); a time in the past fails
with `invalid_argument`, as on Android, and `0` or less means none.

## `status`

A map:

| Key | Type | Meaning |
|---|---|---|
| `connected_on` | int (ms since the epoch) or `null` | when the tunnel came up; `null` when not connected |
| `byte_in` | int (64-bit) | bytes received through the tunnel |
| `byte_out` | int (64-bit) | bytes sent through the tunnel |

`VpnStatus.fromNative` also accepts `connected_on` as a numeric or ISO 8601
string, counters as strings, and the optional `packets_in`, `packets_out`,
`speed_in` and `speed_out`. Windows sends none of the optional keys: the Dart
side computes the speeds from two successive counters. A `connected_on` of `0`
is read as `null`.

On Windows, `byte_in` and `byte_out` come from the management interface's
`>BYTECOUNT:` lines (`bytecount 1`: every second), and `connected_on` is the
time of the `>STATE:` line that entered `CONNECTED`.

## `vpnlog` and `logs`

Each log line is a map, sent as one event on `vpnlog` and kept for the
`logs` answer (the last 1,000 lines, like Android):

| Key | Type | Meaning |
|---|---|---|
| `time` | int (ms since the epoch) | when the line was logged. Must be an int: `VpnLog.fromMap` reads anything else as a date string, then falls back to "now". |
| `level` | String | `debug`, `verbose`, `info`, `warning` or `error`, in lower case. Any other value, including another case, becomes `info`. Windows uses `debug`, `info`, `warning` and `error`. |
| `message` | String | the line, in UTF-8 |

On Windows, the lines come from the management interface (`log on all`). The
flags of a `>LOG:` line give the level: `F` (fatal) and `N` (non-fatal error)
give `error`, `W` gives `warning`, `D` gives `debug`, `I` gives `info`. An
`error` line also becomes `last_error`. The plugin adds its own `debug` lines
for the commands it sends and the notifications it receives.

**No secret reaches the log.** The value of every `username` and `password`
command is replaced by `***`, and so is every occurrence of the connection
password, the private key password and the management password in any line,
as well as the token of an `Auth-Token:` notification.

## Stages

### `vpnstage`

One `String` event per stage change. Like Android and Darwin, the plugin sends
the current stage as soon as Dart subscribes. The same raw names answer
`initialize` and `stage`.

### `VPNStage.fromRaw`

The Dart side compares the raw stage after `trim().toLowerCase()`. An empty or
`null` stage means `disconnected`; an unknown name becomes `unknown`.

Canonical names: `prepare`, `authenticating`, `connecting`, `authentication`,
`connected`, `disconnected`, `disconnecting`, `denied`, `error`,
`wait_connection`, `vpn_generate_config`, `get_config`, `tcp_connect`,
`udp_connect`, `assign_ip`, `resolve`, `exiting`, `add_routes`, `reconnect`,
`auth_pending`, `auth_failed`, `no_network`, `paused`, `unknown`.

Aliases:

| Alias | Stage |
|---|---|
| `idle`, `invalid`, `noprocess`, `no_process` | `disconnected` |
| `reasserting`, `reconnecting`, `connectretry` | `reconnect` |
| `wait_orbot`, `wait` | `wait_connection` |
| `auth` | `authenticating` |
| `no_connection`, `nonetwork` | `no_network` |
| `screenoff`, `userpause` | `paused` |
| `need`, `user_input` | `auth_pending` |
| `user_vpn_permission` | `prepare` |
| `user_vpn_permission_cancelled` | `denied` |

Groups:

| Group | Stages |
|---|---|
| `isConnected` | `connected` |
| `isConnecting` | `prepare`, `authenticating`, `connecting`, `authentication`, `wait_connection`, `vpn_generate_config`, `get_config`, `tcp_connect`, `udp_connect`, `assign_ip`, `resolve`, `add_routes`, `reconnect`, `auth_pending`, `no_network`, `paused` |
| `isDisconnected` | `disconnected`, `denied`, `error`, `auth_failed` |
| none | `disconnecting`, `exiting`, `unknown` |

### Stages emitted by Windows

Windows only sends canonical names, never an alias and never a name that
`fromRaw` would turn into `unknown`.

| Stage | Group | When |
|---|---|---|
| `disconnected` | disconnected | at rest, and once `openvpn.exe` has exited |
| `connecting`, `wait_connection`, `authenticating`, `get_config`, `assign_ip`, `add_routes`, `resolve`, `tcp_connect`, `udp_connect`, `reconnect`, `auth_pending` | connecting | from the management interface, see below |
| `connected` | connected | from the management interface |
| `disconnecting` | none | after `disconnect`, until `openvpn.exe` has exited |
| `exiting` | none | from the management interface |
| `auth_failed` | disconnected | the server rejected the credentials |
| `error` | disconnected | `openvpn.exe` stopped without being asked to; see below |

`prepare`, `denied`, `vpn_generate_config`, `no_network` and `paused` are
Android-only and are never sent by Windows.

### Management interface states

The Windows plugin drives `openvpn.exe` (OpenVPN 2.7) through its management
interface and receives its states in `>STATE:` lines. It translates them like
`VpnController.mapState` does on Android, since ics-openvpn reports the same
OpenVPN 2.x states:

| Management state | Stage |
|---|---|
| `CONNECTED` | `connected` |
| `DISCONNECTED`, `NOPROCESS` | `disconnected` |
| `EXITING` | `exiting` |
| `CONNECTING` | `connecting` |
| `WAIT`, `WAIT_ORBOT` | `wait_connection` |
| `AUTH` | `authenticating` |
| `GET_CONFIG` | `get_config` |
| `ASSIGN_IP` | `assign_ip` |
| `ADD_ROUTES` | `add_routes` |
| `RECONNECTING`, `CONNECTRETRY` | `reconnect` |
| `RESOLVE` | `resolve` |
| `TCP_CONNECT` | `tcp_connect` |
| `UDP_CONNECT` | `udp_connect` |
| `AUTH_PENDING`, `NEED`, `USER_INPUT` | `auth_pending` |
| `AUTH_FAILED` | `auth_failed` |

The translation is `MapManagementState` in
[`windows/management_state.cpp`](windows/management_state.cpp), portable C++
tested on Linux too. It differs from Android's `mapState` in two deliberate
ways: the state name is compared after trimming white space and ignoring the
case, and a state missing from the table gives no stage at all (the current
stage is kept), where Android would send the
lower-case state name, which `fromRaw` reads as `unknown`.

Android's `mapState` also maps the ics-openvpn user interface states
(`VPN_GENERATE_CONFIG`, `NONETWORK`, `SCREENOFF`, `USERPAUSE`,
`USER_VPN_PERMISSION`, `USER_VPN_PERMISSION_CANCELLED`); `openvpn.exe` never
reports them, so Windows leaves them out.

**Unexpected stop.** `StageTracker` in the same file follows
`VpnController.onState`. Like Android, when `openvpn.exe` stops although nobody
asked it to (no `disconnect`, no authentication failure, no `SIGTERM` or
`SIGINT` exit), the plugin sets `last_error` (by default "The OpenVPN process
stopped unexpectedly") and sends `error`, then `disconnected`.

### Management interface dialogue

`windows/management_client.{h,cpp}`, on a reader thread, for each
`openvpn.exe` started with `--management 127.0.0.1 <port> <file>
--management-hold --management-query-passwords`:

1. The port is a free loopback port chosen by the plugin. The file holds a
   random management password; it is created in the data folder, readable by
   the current user only, and deleted when the connection stops.
2. `ENTER PASSWORD:` is answered with that password.
3. `state on`, `bytecount 1` and `log on all`, then `hold release` on
   `>HOLD:`.
4. `>PASSWORD:Need 'Auth' username/password` is answered with
   `username "Auth" …` and `password "Auth" …`, and
   `>PASSWORD:Need 'Private Key' password` with `password "Private Key" …`
   (`private_key_password`).
5. `>PASSWORD:Verification Failed: '…'` sends `auth_failed`, as the
   `AUTH_FAILED` state does on Android.
6. `disconnect` sends `disconnecting` and `signal SIGTERM`. When the interface
   closes, `openvpn.exe` has exited: the unexpected stop rule above applies.

## Connection on Windows

`windows/vpn_session.{h,cpp}` (portable) runs one `connect`, and
`windows/service_launcher.{h,cpp}` is its Windows side.

**Data folder.** `%LOCALAPPDATA%\<name of the app's executable>\openvpn_flutter`
by default, or the folder given to `OpenVpnFlutterWindows.configure(dataDir:)`.
When the plugin creates it, it gets a protected DACL: full access for the
current user and for `SYSTEM`, nothing inherited (mode `0700` elsewhere). A
folder that already exists keeps its permissions. Each connection writes two
files in it, each readable by the current user only:

- `config-<random>.ovpn`: the `config` given to `connect`, as is;
- `management-<random>.pw`: the random management password.

Both are deleted when the connection ends (`disconnect`, `expire_at`, failure
or unexpected stop) and when the plugin goes away. Files of this form left by
a killed app are deleted by the next `connect`.

**`connect`**:

1. The arguments are checked first, and the call fails at once with
   `invalid_argument` (not a map, wrong types, `expire_at` in the past) or
   `invalid_config` (missing or empty `config`).
2. The rest runs on a worker thread, so the platform thread never waits on
   the service. A connection that still runs is stopped first: one
   connection at a time. A second `connect` while the first one is still
   starting fails with `start_failed`.
3. The plugin checks the OpenVPN installation and the Interactive Service
   (`openvpn_not_installed`, `openvpn_service_unavailable`), writes the files,
   and sends the start request to the service:
   `--config <file> --management 127.0.0.1 <free port> <password file>
   --management-hold --management-query-passwords`, with the data folder as
   working directory.
4. When the service answers with the PID of `openvpn.exe`, `connect` returns
   `true` and the stages follow on `vpnstage`, from `connecting`. Otherwise
   it fails with the service's code (`openvpn_not_authorized`,
   `start_failed`, see [Error codes](#error-codes)), `last_error` is the same
   message, no stage is sent (the stage stays `disconnected`) and no file is
   left.
5. The management client answers the credential requests: `username` and
   `password` for `'Auth'`, `private_key_password` for `'Private Key'`.

**`disconnect`** returns `null` at once; then:

1. `disconnecting`, and `signal SIGTERM` on the management interface;
2. if `openvpn.exe` is still running 5 s later, the plugin kills it with
   `TerminateProcess`, through a handle opened right after the start (so a
   reused PID is never killed);
3. `disconnected` once the management interface closes, or at most 2 s after
   the kill.

`disconnected` therefore comes within about 7 s of `disconnect`, inside the
10 s the Dart side waits for (unless `disconnect` is called while `connect` is
still waiting for the service, which answers within 10 s). **Limit:** the Interactive Service starts `openvpn.exe` under the
user's account, but the security of the process decides whether the user
may kill it. When `OpenProcess` or `TerminateProcess` is refused, the plugin
sends `error`, then `disconnected`, with `last_error` = "openvpn.exe did not
exit after SIGTERM and could not be stopped: …", and `openvpn.exe` may keep
running. This has not been seen yet: `openvpn.exe` exits on `SIGTERM`.

**`expire_at`** sends the same `signal SIGTERM` at that time, with the log
line "expire_at reached: disconnecting", and no `last_error`. It is a timer of
the plugin: it does not survive the app.

**When the app exits**, the plugin stops `openvpn.exe` the same way, without
sending stages any more.

**`status`**: `connected_on` and the counters of the current connection,
`null` and `0` otherwise.

**`last_error`**: the error of the last `connect` (start failure), or why the
last connection failed or stopped: `Authentication failed: …`, the last
error logged by OpenVPN, "The OpenVPN process stopped unexpectedly", or the
service's exit message ("OpenVPN exited with error: exit code = 1") when
`openvpn.exe` exits before its management interface could be reached.
`null` after a normal `disconnect` or `expire_at`. A new `connect` clears it.

| Situation | `connect` | Stages | `last_error` |
|---|---|---|---|
| OpenVPN or its service missing | `openvpn_not_installed`, `openvpn_service_unavailable` | none | the error's message |
| user outside "OpenVPN Administrators" | `openvpn_not_authorized` | none | the service's message |
| credentials refused | `true` | … `authenticating`, `auth_failed`, `exiting`, `disconnected` | `Authentication failed: Verification Failed: 'Auth'` |
| `openvpn.exe` stops on its own | `true` | … `error`, `disconnected` | its last error line, or "The OpenVPN process stopped unexpectedly" |
| `openvpn.exe` exits at once (bad configuration) | `true` | `connecting`, `error`, `disconnected` | the service's exit message |
| `disconnect` | `true` | … `disconnecting`, `exiting`, `disconnected` | `null` |

### Bundled runtime and direct mode

Without the opt-in bundled runtime (README, "Bundled runtime (opt-in)"),
nothing above changes. With it, the app's folder also holds the official
`openvpn.exe` 2.7.8 of its architecture, and one more case exists:

| `allowDirectMode` | bundled `openvpn.exe` | app elevated | Who starts `openvpn.exe` (`launchMode`) |
|---|---|---|---|
| `false` (default) | any | any | the Interactive Service, with the system's `openvpn.exe` (`service`) |
| `true` | no | any | the Interactive Service (`service`) |
| `true` | yes | no | the Interactive Service (`service`) |
| `true` | yes | yes | the plugin, with the bundled `openvpn.exe` (`direct`) |

In direct mode (`windows/direct_launcher.{h,cpp}`), `connect` writes the same
files and starts the bundled `openvpn.exe` with the same options and working
folder, in a job object that stops it when the app exits. There is no
service check, so `openvpn_not_installed`, `openvpn_service_unavailable` and
`openvpn_not_authorized` do not occur; a failed `CreateProcess` gives
`start_failed`. A non-zero exit of `openvpn.exe` gives the same message as the
service ("OpenVPN exited with error: exit code = N"). `disconnect`,
`expire_at`, stages, `status` and `last_error` are the same, and
`TerminateProcess` is always allowed (the plugin created the process). The
drivers must still be installed by the official installer.

## Error codes

`PlatformException` codes of `vpncontrol` on Windows:

| Code | Method | Meaning |
|---|---|---|
| `invalid_argument` | `connect` | the arguments are not a map or have a wrong type, or `expire_at` is in the past (same code and message as Android) |
| `invalid_config` | `connect` | `config` is missing or empty (same code as Android and Darwin) |
| `openvpn_not_installed` | `connect` | no OpenVPN 2.7 installation found: `HKLM\SOFTWARE\OpenVPN` is missing, or its `openvpn.exe` is missing |
| `openvpn_service_unavailable` | `connect` | the OpenVPN Interactive Service (`OpenVPNServiceInteractive`) is not installed or not running, its pipe `\\.\pipe\openvpn\service` does not exist, or it stays busy |
| `openvpn_not_authorized` | `connect` | the Interactive Service refused the start request with `0x20000001` (`ERROR_STARTUP_DATA`): the user is not in the "OpenVPN Administrators" group and the configuration is outside OpenVPN's `config` folder, or an option is outside the service's whitelist. The message is the service's own, from the second line of its answer |
| `start_failed` | `connect` | any other failure of the Interactive Service: another error code (the message starts with it, in hexadecimal, followed by the service's text), no answer, or a pipe error; the data folder or its files cannot be written; no free loopback port; another `connect` is still starting. Same code as Android |

For reference, the upstream platforms use `invalid_config` and
`not_initialized` (Darwin), and `invalid_argument`, `permission_required`,
`start_failed` and `native_libraries_not_extracted` (Android).

The package's own `control` channel answers `invalid_argument` when
`configure` receives an unknown option or a wrong type.

### Interactive Service answers

`windows/interactive_service_protocol.{h,cpp}` reads them; its tests replay the
frames recorded in `tool/risk1/RESULTATS.md`. Each answer is three UTF-16
lines:

| Answer | Line 1 | Line 2 | Line 3 | Result |
|---|---|---|---|---|
| started | `0x00000000` | `0x<pid>` | `Process ID` | `openvpn.exe` runs under the user's account |
| refused | `0x20000001` | why (configuration location or option) | `(null)` | `openvpn_not_authorized` with line 2 |
| other error | `0x<code>` | context | system text | `start_failed` |

After a start, the service writes a second message, `0x20000000` /
`OpenVPN exited with error: exit code = N`, when `openvpn.exe` exits with a
non-zero code. Closing the pipe does not stop `openvpn.exe`.
