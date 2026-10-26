#include <flutter/method_call.h>
#include <flutter/method_result_functions.h>
#include <flutter/standard_method_codec.h>
#include <gtest/gtest.h>
#include <windows.h>

#include <memory>
#include <string>
#include <thread>
#include <variant>

#include "openvpn_flutter_windows_plugin.h"
#include "platform_dispatcher.h"

namespace openvpn_flutter_windows {
namespace test {

namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;
using flutter::MethodCall;
using flutter::MethodResultFunctions;

struct Reply {
  bool success = false;
  bool not_implemented = false;
  EncodableValue value;
  std::string error_code;
};

Reply Call(OpenvpnFlutterWindowsPlugin& plugin, const std::string& method,
           bool control_channel = false,
           std::unique_ptr<EncodableValue> arguments =
               std::make_unique<EncodableValue>()) {
  Reply reply;
  auto result = std::make_unique<MethodResultFunctions<>>(
      [&reply](const EncodableValue* value) {
        reply.success = true;
        if (value != nullptr) {
          reply.value = *value;
        }
      },
      [&reply](const std::string& code, const std::string& message,
               const EncodableValue* details) { reply.error_code = code; },
      [&reply]() { reply.not_implemented = true; });
  MethodCall<EncodableValue> call(method, std::move(arguments));
  if (control_channel) {
    plugin.HandleControlCall(call, std::move(result));
  } else {
    plugin.HandleVpnControlCall(call, std::move(result));
  }
  return reply;
}

void PumpMessages() {
  MSG message;
  while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    ::TranslateMessage(&message);
    ::DispatchMessageW(&message);
  }
}

}  // namespace

TEST(OpenvpnFlutterWindowsPlugin, StageAnswersAreDisconnected) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  for (const char* method : {"initialize", "stage"}) {
    const Reply reply = Call(plugin, method);
    ASSERT_TRUE(reply.success) << method;
    EXPECT_EQ(std::get<std::string>(reply.value), "disconnected") << method;
  }
}

TEST(OpenvpnFlutterWindowsPlugin, StatusIsAMap) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  const Reply reply = Call(plugin, "status");
  ASSERT_TRUE(reply.success);
  const auto& map = std::get<EncodableMap>(reply.value);
  EXPECT_TRUE(map.at(EncodableValue("connected_on")).IsNull());
  EXPECT_EQ(std::get<int64_t>(map.at(EncodableValue("byte_in"))), 0);
  EXPECT_EQ(std::get<int64_t>(map.at(EncodableValue("byte_out"))), 0);
}

TEST(OpenvpnFlutterWindowsPlugin, LogsAndLastError) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  const Reply logs = Call(plugin, "logs");
  ASSERT_TRUE(logs.success);
  EXPECT_TRUE(std::get<EncodableList>(logs.value).empty());

  const Reply last_error = Call(plugin, "last_error");
  ASSERT_TRUE(last_error.success);
  EXPECT_TRUE(last_error.value.IsNull());
}

TEST(OpenvpnFlutterWindowsPlugin, ConnectFailsExplicitly) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  const Reply reply = Call(plugin, "connect");
  EXPECT_FALSE(reply.success);
  EXPECT_EQ(reply.error_code, "not_implemented");
}

TEST(OpenvpnFlutterWindowsPlugin, DisconnectAnswersNull) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  const Reply reply = Call(plugin, "disconnect");
  ASSERT_TRUE(reply.success);
  EXPECT_TRUE(reply.value.IsNull());
}

TEST(OpenvpnFlutterWindowsPlugin, UnknownMethodIsNotImplemented) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  EXPECT_TRUE(Call(plugin, "no_such_method").not_implemented);
}

TEST(OpenvpnFlutterWindowsPlugin, DiagnosticsHasTheDocumentedKeys) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  const Reply reply = Call(plugin, "diagnostics", true);
  ASSERT_TRUE(reply.success);
  const auto& map = std::get<EncodableMap>(reply.value);
  for (const char* key :
       {"openvpn_installed", "install_dir", "exe_path", "config_dir",
        "openvpn_version", "ovpn_admin_group", "user_authorized",
        "service_installed", "service_running", "service_state",
        "service_start_type", "dco_available", "tap_available",
        "active_driver"}) {
    EXPECT_NE(map.find(EncodableValue(key)), map.end()) << key;
  }
}

TEST(OpenvpnFlutterWindowsPlugin, ConfigureUpdatesTheSettings) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  const Reply reply = Call(
      plugin, "configure", true,
      std::make_unique<EncodableValue>(EncodableMap{
          {EncodableValue("data_dir"), EncodableValue("C:\\Data\\\xc3\xa9")},
          {EncodableValue("prefer_dco"), EncodableValue(false)},
      }));
  ASSERT_TRUE(reply.success);
  EXPECT_EQ(plugin.settings().data_dir, L"C:\\Data\\\u00e9");
  EXPECT_FALSE(plugin.settings().prefer_dco);
  EXPECT_FALSE(plugin.settings().allow_direct_mode);
}

TEST(OpenvpnFlutterWindowsPlugin, ConfigureRejectsWrongTypes) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  const Reply reply = Call(plugin, "configure", true,
                           std::make_unique<EncodableValue>(EncodableMap{
                               {EncodableValue("prefer_dco"),
                                EncodableValue("yes")},
                           }));
  EXPECT_EQ(reply.error_code, "invalid_argument");
  EXPECT_TRUE(plugin.settings().prefer_dco);
}

TEST(OpenvpnFlutterWindowsPlugin, PostedLogsReachTheBufferOnThePumpingThread) {
  OpenvpnFlutterWindowsPlugin plugin(nullptr);
  plugin.PostStage("connecting");
  plugin.PostLog("info", "hello");
  // Nothing runs before the message loop does.
  EXPECT_EQ(std::get<std::string>(Call(plugin, "stage").value),
            "disconnected");
  PumpMessages();
  EXPECT_EQ(std::get<std::string>(Call(plugin, "stage").value), "connecting");
  const auto logs = std::get<EncodableList>(Call(plugin, "logs").value);
  ASSERT_EQ(logs.size(), 1u);
  const auto& log = std::get<EncodableMap>(logs[0]);
  EXPECT_EQ(std::get<std::string>(log.at(EncodableValue("level"))), "info");
  EXPECT_EQ(std::get<std::string>(log.at(EncodableValue("message"))), "hello");
}

TEST(PlatformDispatcher, RunsTasksPostedFromAnotherThread) {
  PlatformDispatcher dispatcher;
  const DWORD platform_thread = ::GetCurrentThreadId();
  DWORD ran_on = 0;
  std::thread worker([&dispatcher, &ran_on] {
    dispatcher.Post([&ran_on] { ran_on = ::GetCurrentThreadId(); });
  });
  worker.join();
  EXPECT_EQ(ran_on, 0u);
  PumpMessages();
  EXPECT_EQ(ran_on, platform_thread);
}

}  // namespace test
}  // namespace openvpn_flutter_windows
