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
