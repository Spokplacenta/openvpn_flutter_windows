#include "openvpn_flutter_windows_plugin.h"

#include <windows.h>

#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

#include "openvpn_installation.h"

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

EncodableValue StringOrNull(const std::wstring& value) {
  return value.empty() ? EncodableValue() : EncodableValue(Utf8FromWide(value));
}

// Read-only snapshot of the machine; see WindowsDiagnostics in Dart.
EncodableValue BuildDiagnostics() {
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
  });
}

}  // namespace

// static
void OpenvpnFlutterWindowsPlugin::RegisterWithRegistrar(
    flutter::PluginRegistrarWindows* registrar) {
  registrar->AddPlugin(
      std::make_unique<OpenvpnFlutterWindowsPlugin>(registrar->messenger()));
}

OpenvpnFlutterWindowsPlugin::OpenvpnFlutterWindowsPlugin(
    flutter::BinaryMessenger* messenger) {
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
}

void OpenvpnFlutterWindowsPlugin::HandleVpnControlCall(
    const flutter::MethodCall<EncodableValue>& call,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  const std::string& method = call.method_name();

  if (method == "initialize" || method == "stage") {
    result->Success(EncodableValue(stage_));
  } else if (method == "status") {
    // Not connected: no start time, no traffic.
    result->Success(EncodableValue(EncodableMap{
        {EncodableValue("connected_on"), EncodableValue()},
        {EncodableValue("byte_in"), EncodableValue(int64_t{0})},
        {EncodableValue("byte_out"), EncodableValue(int64_t{0})},
    }));
  } else if (method == "logs") {
    result->Success(EncodableValue(EncodableList(logs_.begin(), logs_.end())));
  } else if (method == "last_error") {
    result->Success();
  } else if (method == "connect") {
    result->Error("not_implemented",
                  "openvpn_flutter_windows 2.0.0-dev.1 cannot connect yet; "
                  "the Interactive Service client is not implemented.");
  } else if (method == "disconnect" || method == "dispose") {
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

void OpenvpnFlutterWindowsPlugin::HandleControlCall(
    const flutter::MethodCall<EncodableValue>& call,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  const std::string& method = call.method_name();

  if (method == "diagnostics") {
    result->Success(BuildDiagnostics());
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
