#include "openvpn_flutter_windows_plugin.h"

#include <windows.h>

#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <utility>
#include <variant>

#include "openvpn_installation.h"
#include "direct_launcher.h"
#include "launch_mode.h"
#include "service_launcher.h"

namespace openvpn_flutter_windows {

namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;

// Android keeps as many.
constexpr size_t kMaxLogs = 1000;

std::wstring WideFromUtf8(const std::string& text) {
  if (text.empty()) {
    return std::wstring();
  }
  const int size = ::MultiByteToWideChar(
      CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  if (size <= 0) {
    return std::wstring();
  }
  std::wstring result(size, L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(),
                        static_cast<int>(text.size()), result.data(), size);
  return result;
}

int64_t NowMilliseconds() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// A string argument of a call's map: absent and null give "", another type
// gives false.
bool ReadString(const EncodableMap& map, const char* key, std::string* out) {
  const auto found = map.find(EncodableValue(key));
  if (found == map.end() || found->second.IsNull()) {
    out->clear();
    return true;
  }
  const auto* text = std::get_if<std::string>(&found->second);
  if (text == nullptr) {
    return false;
  }
  *out = *text;
  return true;
}

// `connect`'s map, in a ConnectRequest. Errors are PlatformException codes.
std::optional<ServiceError> ReadConnectArguments(
    const EncodableValue* arguments, ConnectRequest* request) {
  const auto* map =
      arguments != nullptr ? std::get_if<EncodableMap>(arguments) : nullptr;
  if (map == nullptr) {
    return ServiceError{kErrorInvalidArgument, "connect expects a map"};
  }
  for (const char* key :
       {"config", "username", "password", "private_key_password"}) {
    std::string value;
    if (!ReadString(*map, key, &value)) {
      return ServiceError{kErrorInvalidArgument,
                          std::string(key) + " must be a String"};
    }
    if (std::string(key) == "config") {
      request->config = std::move(value);
    } else if (std::string(key) == "username") {
      request->username = std::move(value);
    } else if (std::string(key) == "password") {
      request->password = std::move(value);
    } else {
      request->private_key_password = std::move(value);
    }
  }
  request->expire_at.reset();
  const auto expire_at = map->find(EncodableValue("expire_at"));
  if (expire_at != map->end() && !expire_at->second.IsNull()) {
    int64_t value = 0;
    if (const auto* int32 = std::get_if<int32_t>(&expire_at->second)) {
      value = *int32;
    } else if (const auto* int64 = std::get_if<int64_t>(&expire_at->second)) {
      value = *int64;
    } else {
      return ServiceError{kErrorInvalidArgument,
                          "expire_at must be an int (ms since the epoch)"};
    }
    // Like Android: 0 or less means none.
    if (value > 0) {
      request->expire_at = value;
    }
  }
  // `name`, `bypass_packages`, `allowed_packages` and `cert_is_required`
  // are ignored, as on Darwin (CONTRACT.md).
  return std::nullopt;
}

EncodableValue StringOrNull(const std::wstring& value) {
  return value.empty() ? EncodableValue() : EncodableValue(Utf8FromWide(value));
}

// Who would start openvpn.exe for a `connect` now, and with which file.
LaunchMode CurrentLaunchMode(const PluginSettings& settings,
                             std::filesystem::path* bundled) {
  *bundled = BundledOpenvpnPath();
  return ChooseLaunchMode(settings.allow_direct_mode, !bundled->empty(),
                          IsProcessElevated());
}

// Read-only snapshot of the machine; see WindowsDiagnostics in Dart.
EncodableValue BuildDiagnostics(const PluginSettings& settings) {
  std::filesystem::path bundled;
  const LaunchMode mode = CurrentLaunchMode(settings, &bundled);
  const OpenvpnInstallation installation = DetectOpenvpnInstallation();
  const InteractiveServiceInfo service = QueryInteractiveService();
  const std::optional<bool> authorized =
      IsUserAuthorized(installation.admin_group);

  return EncodableValue(EncodableMap{
      {EncodableValue("openvpn_installed"),
       EncodableValue(installation.installed)},
      {EncodableValue("install_dir"), StringOrNull(installation.install_dir)},
      {EncodableValue("exe_path"), StringOrNull(installation.exe_path)},
      {EncodableValue("config_dir"), StringOrNull(installation.config_dir)},
      {EncodableValue("openvpn_version"), StringOrNull(installation.version)},
      {EncodableValue("ovpn_admin_group"),
       StringOrNull(installation.admin_group)},
      {EncodableValue("user_authorized"),
       authorized ? EncodableValue(*authorized) : EncodableValue()},
      {EncodableValue("service_installed"), EncodableValue(service.installed)},
      {EncodableValue("service_running"),
       EncodableValue(service.state == SERVICE_RUNNING)},
      {EncodableValue("service_state"),
       service.installed ? EncodableValue(ServiceStateName(service.state))
                         : EncodableValue()},
      {EncodableValue("service_start_type"),
       service.installed
           ? EncodableValue(ServiceStartTypeName(service.start_type))
           : EncodableValue()},
      // Adapters and active driver: not detected yet.
      {EncodableValue("dco_available"), EncodableValue()},
      {EncodableValue("tap_available"), EncodableValue()},
      {EncodableValue("active_driver"), EncodableValue()},
      // The opt-in bundled runtime (README, "Bundled runtime (opt-in)").
      {EncodableValue("bundled_openvpn_path"),
       StringOrNull(bundled.wstring())},
      {EncodableValue("bundled_openvpn_version"),
       bundled.empty() ? EncodableValue()
                       : StringOrNull(FileProductVersion(bundled.wstring()))},
      {EncodableValue("launch_mode"), EncodableValue(LaunchModeName(mode))},
  });
}

}  // namespace

EncodableValue StatusValue(const ManagementStatus& status) {
  return EncodableValue(EncodableMap{
      {EncodableValue("connected_on"),
       status.connected_on ? EncodableValue(*status.connected_on)
                           : EncodableValue()},
      {EncodableValue("byte_in"),
       EncodableValue(static_cast<int64_t>(status.byte_in))},
      {EncodableValue("byte_out"),
       EncodableValue(static_cast<int64_t>(status.byte_out))},
  });
}

// static
void OpenvpnFlutterWindowsPlugin::RegisterWithRegistrar(
    flutter::PluginRegistrarWindows* registrar) {
  registrar->AddPlugin(
      std::make_unique<OpenvpnFlutterWindowsPlugin>(registrar->messenger()));
}

OpenvpnFlutterWindowsPlugin::OpenvpnFlutterWindowsPlugin(
    flutter::BinaryMessenger* messenger)
    : launcher_factory_([this]() -> std::unique_ptr<OpenvpnLauncher> {
        // Called on the platform thread, like configure.
        std::filesystem::path bundled;
        if (CurrentLaunchMode(settings_, &bundled) == LaunchMode::kDirect) {
          return std::make_unique<DirectLauncher>(bundled);
        }
        return std::make_unique<ServiceLauncher>();
      }) {
  if (messenger == nullptr) {
    return;
  }
  const auto* codec = &flutter::StandardMethodCodec::GetInstance();

  vpn_control_channel_ =
      std::make_unique<flutter::MethodChannel<EncodableValue>>(
          messenger, kVpnControlChannel, codec);
  vpn_control_channel_->SetMethodCallHandler(
      [this](const auto& call, auto result) {
        HandleVpnControlCall(call, std::move(result));
      });

  control_channel_ = std::make_unique<flutter::MethodChannel<EncodableValue>>(
      messenger, kControlChannel, codec);
  control_channel_->SetMethodCallHandler(
      [this](const auto& call, auto result) {
        HandleControlCall(call, std::move(result));
      });

  stage_channel_ = std::make_unique<flutter::EventChannel<EncodableValue>>(
      messenger, kVpnStageChannel, codec);
  stage_channel_->SetStreamHandler(
      std::make_unique<flutter::StreamHandlerFunctions<EncodableValue>>(
          [this](const EncodableValue* arguments,
                 std::unique_ptr<flutter::EventSink<EncodableValue>>&& events)
              -> std::unique_ptr<flutter::StreamHandlerError<EncodableValue>> {
            stage_sink_ = std::move(events);
            // Like Android: the current stage right away.
            stage_sink_->Success(EncodableValue(stage_));
            return nullptr;
          },
          [this](const EncodableValue* arguments)
              -> std::unique_ptr<flutter::StreamHandlerError<EncodableValue>> {
            stage_sink_.reset();
            return nullptr;
          }));

  log_channel_ = std::make_unique<flutter::EventChannel<EncodableValue>>(
      messenger, kVpnLogChannel, codec);
  log_channel_->SetStreamHandler(
      std::make_unique<flutter::StreamHandlerFunctions<EncodableValue>>(
          [this](const EncodableValue* arguments,
                 std::unique_ptr<flutter::EventSink<EncodableValue>>&& events)
              -> std::unique_ptr<flutter::StreamHandlerError<EncodableValue>> {
            log_sink_ = std::move(events);
            return nullptr;
          },
          [this](const EncodableValue* arguments)
              -> std::unique_ptr<flutter::StreamHandlerError<EncodableValue>> {
            log_sink_.reset();
            return nullptr;
          }));
}

OpenvpnFlutterWindowsPlugin::~OpenvpnFlutterWindowsPlugin() {
  if (vpn_control_channel_) {
    vpn_control_channel_->SetMethodCallHandler(nullptr);
  }
  if (control_channel_) {
    control_channel_->SetMethodCallHandler(nullptr);
  }
  if (stage_channel_) {
    stage_channel_->SetStreamHandler(nullptr);
  }
  if (log_channel_) {
    log_channel_->SetStreamHandler(nullptr);
  }
  // Stops openvpn.exe, if it runs, before the dispatcher goes away.
  if (connect_thread_.joinable()) {
    connect_thread_.join();
  }
  session_.reset();
}

void OpenvpnFlutterWindowsPlugin::HandleVpnControlCall(
    const flutter::MethodCall<EncodableValue>& call,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  const std::string& method = call.method_name();

  if (method == "initialize" || method == "stage") {
    result->Success(EncodableValue(stage_));
  } else if (method == "status") {
    // Without a connection: no start time, no traffic.
    result->Success(
        StatusValue(session_ ? session_->status() : ManagementStatus()));
  } else if (method == "logs") {
    result->Success(EncodableValue(EncodableList(logs_.begin(), logs_.end())));
  } else if (method == "last_error") {
    const std::optional<std::string> error =
        session_ ? session_->last_error() : std::nullopt;
    result->Success(error ? EncodableValue(*error) : EncodableValue());
  } else if (method == "connect") {
    Connect(call.arguments(), std::move(result));
  } else if (method == "disconnect") {
    // The stages follow, down to `disconnected`.
    if (session_) {
      session_->Disconnect();
    }
    result->Success();
  } else if (method == "dispose") {
    result->Success();
  } else if (method == "request_permission") {
    // No VPN permission on Windows; same answers as the Apple side.
    result->Success(EncodableValue(true));
  } else if (method == "open_vpn_settings") {
    result->Success(EncodableValue(false));
  } else {
    result->NotImplemented();
  }
}

void OpenvpnFlutterWindowsPlugin::Connect(
    const EncodableValue* arguments,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  if (connecting_) {
    result->Error(kErrorStartFailed,
                  "Another connect call is still starting the connection");
    return;
  }
  ConnectRequest request;
  if (std::optional<ServiceError> error =
          ReadConnectArguments(arguments, &request)) {
    result->Error(error->code, error->message);
    return;
  }
  if (std::optional<ServiceError> error =
          ValidateConnectRequest(request, NowMilliseconds())) {
    result->Error(error->code, error->message);
    return;
  }
  const std::filesystem::path data_dir =
      settings_.data_dir.empty() ? DefaultDataDirectory()
                                 : std::filesystem::path(settings_.data_dir);
  if (data_dir.empty()) {
    result->Error(kErrorStartFailed,
                  "Cannot find the data folder (%LOCALAPPDATA%); set one "
                  "with OpenVpnFlutterWindows.configure(dataDir:)");
    return;
  }

  // The previous start has answered, so its thread is over.
  if (connect_thread_.joinable()) {
    connect_thread_.join();
  }
  std::unique_ptr<VpnSession> previous = std::move(session_);
  ManagementCallbacks callbacks;
  callbacks.on_stage = [this](const std::string& stage) { PostStage(stage); };
  callbacks.on_log = [this](const std::string& level,
                            const std::string& message) {
    PostLog(level, message);
  };
  session_ = std::make_unique<VpnSession>(data_dir, launcher_factory_(),
                                          std::move(callbacks),
                                          session_timings_);
  connecting_ = true;
  VpnSession* const session = session_.get();
  std::shared_ptr<flutter::MethodResult<EncodableValue>> shared_result(
      std::move(result));
  connect_thread_ = std::thread([this, session, shared_result,
                                 previous = std::move(previous),
                                 request = std::move(request)]() mutable {
    if (previous) {
      // One connection at a time: stop the previous one first.
      previous->Disconnect();
      previous->WaitUntilStopped(15000);
      previous.reset();
    }
    std::optional<ServiceError> error = session->Start(request);
    dispatcher_.Post([this, shared_result, error = std::move(error)] {
      connecting_ = false;
      if (error) {
        shared_result->Error(error->code, error->message);
      } else {
        shared_result->Success(EncodableValue(true));
      }
    });
  });
}

void OpenvpnFlutterWindowsPlugin::HandleControlCall(
    const flutter::MethodCall<EncodableValue>& call,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  const std::string& method = call.method_name();

  if (method == "diagnostics") {
    result->Success(BuildDiagnostics(settings_));
  } else if (method == "configure") {
    const EncodableValue* arguments = call.arguments();
    const auto* map =
        arguments ? std::get_if<EncodableMap>(arguments) : nullptr;
    if (arguments != nullptr && !arguments->IsNull() && map == nullptr) {
      result->Error("invalid_argument", "configure expects a map.");
      return;
    }
    PluginSettings updated = settings_;
    if (map != nullptr) {
      for (const auto& [key, value] : *map) {
        const auto* name = std::get_if<std::string>(&key);
        if (name != nullptr && *name == "data_dir" &&
            std::holds_alternative<std::string>(value)) {
          updated.data_dir = WideFromUtf8(std::get<std::string>(value));
        } else if (name != nullptr && *name == "prefer_dco" &&
                   std::holds_alternative<bool>(value)) {
          updated.prefer_dco = std::get<bool>(value);
        } else if (name != nullptr && *name == "allow_direct_mode" &&
                   std::holds_alternative<bool>(value)) {
          updated.allow_direct_mode = std::get<bool>(value);
        } else {
          result->Error("invalid_argument",
                        "configure: unknown option or wrong type: " +
                            (name != nullptr ? *name : std::string("?")));
          return;
        }
      }
    }
    settings_ = std::move(updated);
    result->Success();
  } else {
    result->NotImplemented();
  }
}

void OpenvpnFlutterWindowsPlugin::PostStage(std::string stage) {
  dispatcher_.Post(
      [this, stage = std::move(stage)]() mutable { SetStage(std::move(stage)); });
}

void OpenvpnFlutterWindowsPlugin::PostLog(std::string level,
                                          std::string message) {
  dispatcher_.Post([this, level = std::move(level),
                    message = std::move(message)]() mutable {
    AddLog(std::move(level), std::move(message));
  });
}

void OpenvpnFlutterWindowsPlugin::SetStage(std::string stage) {
  stage_ = std::move(stage);
  if (stage_sink_) {
    stage_sink_->Success(EncodableValue(stage_));
  }
}

void OpenvpnFlutterWindowsPlugin::AddLog(std::string level,
                                         std::string message) {
  EncodableValue log(EncodableMap{
      {EncodableValue("time"), EncodableValue(NowMilliseconds())},
      {EncodableValue("level"), EncodableValue(std::move(level))},
      {EncodableValue("message"), EncodableValue(std::move(message))},
  });
  if (log_sink_) {
    log_sink_->Success(log);
  }
  logs_.push_back(std::move(log));
  if (logs_.size() > kMaxLogs) {
    logs_.pop_front();
  }
}

}  // namespace openvpn_flutter_windows
