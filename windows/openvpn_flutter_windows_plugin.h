#ifndef FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_PLUGIN_H_
#define FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_PLUGIN_H_

#include <flutter/binary_messenger.h>
#include <flutter/encodable_value.h>
#include <flutter/event_channel.h>
#include <flutter/event_sink.h>
#include <flutter/method_channel.h>
#include <flutter/plugin_registrar_windows.h>

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "management_client.h"
#include "platform_dispatcher.h"
#include "vpn_session.h"

namespace openvpn_flutter_windows {

// Channel names. The first three are the openvpn_flutter 2.x contract; they
// are mirrored in lib/src/channel_names.dart.
inline constexpr char kVpnControlChannel[] =
    "id.laskarmedia.openvpn_flutter/vpncontrol";
inline constexpr char kVpnStageChannel[] =
    "id.laskarmedia.openvpn_flutter/vpnstage";
inline constexpr char kVpnLogChannel[] =
    "id.laskarmedia.openvpn_flutter/vpnlog";
inline constexpr char kControlChannel[] =
    "id.spokplacenta.openvpn_flutter_windows/control";

// Windows-only options set through `configure` on kControlChannel.
struct PluginSettings {
  // Empty: the default folder under %LOCALAPPDATA%.
  std::wstring data_dir;
  bool prefer_dco = true;
  bool allow_direct_mode = false;
};

// The `status` answer: `connected_on` (ms or null), `byte_in`, `byte_out`.
flutter::EncodableValue StatusValue(const ManagementStatus& status);

class OpenvpnFlutterWindowsPlugin : public flutter::Plugin {
 public:
  static void RegisterWithRegistrar(flutter::PluginRegistrarWindows* registrar);

  // Registers the channels on |messenger|; a null |messenger| (unit tests)
  // registers none. Must be constructed on the platform thread.
  explicit OpenvpnFlutterWindowsPlugin(flutter::BinaryMessenger* messenger);

  ~OpenvpnFlutterWindowsPlugin() override;

  OpenvpnFlutterWindowsPlugin(const OpenvpnFlutterWindowsPlugin&) = delete;
  OpenvpnFlutterWindowsPlugin& operator=(const OpenvpnFlutterWindowsPlugin&) =
      delete;

  // `id.laskarmedia.openvpn_flutter/vpncontrol` (openvpn_flutter 2.x).
  void HandleVpnControlCall(
      const flutter::MethodCall<flutter::EncodableValue>& call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

  // `id.spokplacenta.openvpn_flutter_windows/control` (this package).
  void HandleControlCall(
      const flutter::MethodCall<flutter::EncodableValue>& call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

  // Report a stage or a log line from any thread (the engine's workers); they
  // reach Dart on the platform thread. Workers must be stopped before the
  // plugin is destroyed.
  void PostStage(std::string stage);
  void PostLog(std::string level, std::string message);

  const PluginSettings& settings() const { return settings_; }

  // Tests replace the Interactive Service and the deadlines.
  using LauncherFactory = std::function<std::unique_ptr<OpenvpnLauncher>()>;
  void SetLauncherFactoryForTesting(LauncherFactory factory) {
    launcher_factory_ = std::move(factory);
  }
  void SetSessionTimingsForTesting(SessionTimings timings) {
    session_timings_ = timings;
  }

 private:
  void Connect(const flutter::EncodableValue* arguments,
               std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>>
                   result);

  // Platform thread only.
  void SetStage(std::string stage);
  void AddLog(std::string level, std::string message);

  // Declared first so that it outlives everything its tasks touch.
  PlatformDispatcher dispatcher_;

  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>>
      vpn_control_channel_;
  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>>
      control_channel_;
  std::unique_ptr<flutter::EventChannel<flutter::EncodableValue>>
      stage_channel_;
  std::unique_ptr<flutter::EventChannel<flutter::EncodableValue>> log_channel_;
  std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> stage_sink_;
  std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> log_sink_;

  std::string stage_ = "disconnected";
  // The last kMaxLogs lines, as `{time, level, message}` maps.
  std::deque<flutter::EncodableValue> logs_;
  PluginSettings settings_;

  LauncherFactory launcher_factory_;
  SessionTimings session_timings_;
  // The current or last connection. Platform thread only, like
  // connect_thread_ and connecting_.
  std::unique_ptr<VpnSession> session_;
  // Starts session_ (and stops the previous one) without blocking the
  // platform thread.
  std::thread connect_thread_;
  bool connecting_ = false;
};

}  // namespace openvpn_flutter_windows

#endif  // FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_PLUGIN_H_
