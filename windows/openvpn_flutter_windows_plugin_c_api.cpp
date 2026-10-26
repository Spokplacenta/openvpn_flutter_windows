#include "include/openvpn_flutter_windows/openvpn_flutter_windows_plugin_c_api.h"

#include <flutter/plugin_registrar_windows.h>

#include "openvpn_flutter_windows_plugin.h"

void OpenvpnFlutterWindowsPluginCApiRegisterWithRegistrar(
    FlutterDesktopPluginRegistrarRef registrar) {
  openvpn_flutter_windows::OpenvpnFlutterWindowsPlugin::RegisterWithRegistrar(
      flutter::PluginRegistrarManager::GetInstance()
          ->GetRegistrar<flutter::PluginRegistrarWindows>(registrar));
}
