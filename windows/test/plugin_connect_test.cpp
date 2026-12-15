// `connect` and `disconnect` of the plugin from end to end, on Windows: the
// real channel handlers, VpnSession and ServiceLauncher, against a fake
// Interactive Service (a message-mode named pipe on a private name, which
// reads the start request like openvpnserv) and the fake management
// interface of fake_management_server.h, on the port and with the password
// file of that request.

#include <flutter/method_call.h>
#include <flutter/method_result_functions.h>
#include <gtest/gtest.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "fake_management_server.h"
#include "interactive_service_protocol.h"
#include "management_password_file.h"
#include "openvpn_flutter_windows_plugin.h"
#include "service_launcher.h"

namespace openvpn_flutter_windows {
namespace test {

namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;
using Clock = std::chrono::steady_clock;

const char kPassword[] = "s3cr\"et pass";
const char kPrivateKeyPassword[] = "key passphrase";
const char kConfigSecret[] = "CONFIG-SECRET-KEY-MATERIAL";
// No process has this PID (PIDs are multiples of 4).
const char16_t kFakePid[] = u"0x7ffffff1";

struct AsyncReply {
  bool done = false;
  bool success = false;
  EncodableValue value;
  std::string error_code;
  std::string error_message;
};

void PumpMessages() {
  MSG message;
  while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    ::TranslateMessage(&message);
    ::DispatchMessageW(&message);
  }
}

// Pumps the platform thread's messages until |done| or |timeout|.
template <typename Predicate>
bool PumpUntil(Predicate done,
               std::chrono::milliseconds timeout = std::chrono::seconds(15)) {
  const auto deadline = Clock::now() + timeout;
  for (;;) {
    PumpMessages();
    if (done()) {
      return true;
    }
    if (Clock::now() > deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

std::shared_ptr<AsyncReply> Call(OpenvpnFlutterWindowsPlugin& plugin,
                                 const std::string& method,
                                 EncodableValue arguments = EncodableValue()) {
  auto reply = std::make_shared<AsyncReply>();
  auto result = std::make_unique<flutter::MethodResultFunctions<>>(
      [reply](const EncodableValue* value) {
        reply->done = true;
        reply->success = true;
        if (value != nullptr) {
          reply->value = *value;
        }
      },
      [reply](const std::string& code, const std::string& message,
              const EncodableValue*) {
        reply->done = true;
        reply->error_code = code;
        reply->error_message = message;
      },
      [reply] { reply->done = true; });
  flutter::MethodCall<EncodableValue> call(
      method, std::make_unique<EncodableValue>(std::move(arguments)));
  plugin.HandleVpnControlCall(call, std::move(result));
  return reply;
}

std::shared_ptr<AsyncReply> CallAndWait(OpenvpnFlutterWindowsPlugin& plugin,
                                        const std::string& method,
                                        EncodableValue arguments = {}) {
  auto reply = Call(plugin, method, std::move(arguments));
  EXPECT_TRUE(PumpUntil([&] { return reply->done; })) << method;
  return reply;
}

std::string Stage(OpenvpnFlutterWindowsPlugin& plugin) {
  return std::get<std::string>(Call(plugin, "stage")->value);
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  std::ostringstream content;
  content << stream.rdbuf();
  return content.str();
}

std::wstring UniquePipeName() {
  static std::atomic<int> counter{0};
  return L"\\\\.\\pipe\\openvpn_flutter_windows_connect_test_" +
         std::to_wstring(::GetCurrentProcessId()) + L"_" +
         std::to_wstring(counter++) + L"\\service";
}

std::vector<uint8_t> Utf16Bytes(const std::u16string& text) {
  std::vector<uint8_t> bytes;
  for (const char16_t c : text) {
    bytes.push_back(static_cast<uint8_t>(c & 0xFF));
    bytes.push_back(static_cast<uint8_t>(c >> 8));
  }
  return bytes;
}

// The Interactive Service: reads one start request, then answers |answer|.
// On success it also starts a fake management interface on the requested
// port, which plays |script| with the management password of the requested
// file.
class FakeInteractiveService {
 public:
  using Script =
      std::function<void(FakeServer&, const std::string& management_password)>;

  FakeInteractiveService(std::wstring name, std::u16string answer,
                         Script script = nullptr)
      : name_(std::move(name)) {
    pipe_ = ::CreateNamedPipeW(
        name_.c_str(), PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1, 8192, 8192,
        0, nullptr);
    thread_ = std::thread([this, answer = std::move(answer),
                           script = std::move(script)] {
      if (!::ConnectNamedPipe(pipe_, nullptr) &&
          ::GetLastError() != ERROR_PIPE_CONNECTED) {
        return;
      }
      std::vector<uint8_t> buffer(16384);
      DWORD read = 0;
      if (!::ReadFile(pipe_, buffer.data(), static_cast<DWORD>(buffer.size()),
                      &read, nullptr)) {
        return;
      }
      // working directory \0 options \0 standard input \0, in UTF-16LE.
      std::u16string text(read / 2, u'\0');
      for (size_t i = 0; i < text.size(); ++i) {
        text[i] = static_cast<char16_t>(buffer[2 * i] | (buffer[2 * i + 1] << 8));
      }
      const size_t first = text.find(u'\0');
      const size_t second = text.find(u'\0', first + 1);
      working_dir_ =
          Utf8FromUtf16(text.substr(0, first)).value_or("<invalid>");
      options_ = Utf8FromUtf16(text.substr(first + 1, second - first - 1))
                     .value_or("<invalid>");

      if (script) {
        std::smatch match;
        const std::regex pattern(
            "--config \"?([^\"]+?)\"? --management 127\\.0\\.0\\.1 ([0-9]+) "
            "\"?([^\"]+?)\"? --management-hold --management-query-passwords");
        if (std::regex_match(options_, match, pattern)) {
          config_ = ReadFile(std::filesystem::u8path(match[1].str()));
          std::string password =
              ReadFile(std::filesystem::u8path(match[3].str()));
          password = password.substr(0, password.find('\n'));
          server_ = std::make_unique<FakeServer>(
              static_cast<uint16_t>(std::stoi(match[2].str())));
          server_->Play([script, password](FakeServer& server) {
            script(server, password);
          });
        }
      }

      const std::vector<uint8_t> bytes = Utf16Bytes(answer);
      DWORD written = 0;
      ::WriteFile(pipe_, bytes.data(), static_cast<DWORD>(bytes.size()),
                  &written, nullptr);
      ::FlushFileBuffers(pipe_);
      // Like openvpnserv, keep the pipe until the client closes it.
      std::vector<uint8_t> ignored(64);
      while (::ReadFile(pipe_, ignored.data(),
                        static_cast<DWORD>(ignored.size()), &read, nullptr) ||
             ::GetLastError() == ERROR_MORE_DATA) {
      }
      ::DisconnectNamedPipe(pipe_);
    });
  }

  ~FakeInteractiveService() { Join(); }

  void Join() {
    if (thread_.joinable()) {
      thread_.join();
    }
    if (server_) {
      server_->Join();
    }
    if (pipe_ != INVALID_HANDLE_VALUE) {
      ::CloseHandle(pipe_);
      pipe_ = INVALID_HANDLE_VALUE;
    }
  }

  const std::string& working_dir() const { return working_dir_; }
  const std::string& options() const { return options_; }
  const std::string& config() const { return config_; }
  FakeServer* server() { return server_.get(); }

 private:
  std::wstring name_;
  HANDLE pipe_ = INVALID_HANDLE_VALUE;
  std::thread thread_;
  std::string working_dir_;
  std::string options_;
  std::string config_;
  std::unique_ptr<FakeServer> server_;
};

class TempDir {
 public:
  TempDir()
      : root_(std::filesystem::temp_directory_path() /
              ("ofw-connect-" + RandomHex(8))),
        path_(root_ / "openvpn_flutter") {}
  ~TempDir() {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }
  const std::filesystem::path& path() const { return path_; }
  bool Empty() const {
    std::error_code error;
    return !std::filesystem::exists(path_, error) ||
           std::filesystem::is_empty(path_, error);
  }

 private:
  std::filesystem::path root_;
  std::filesystem::path path_;
};

// A plugin on |pipe| and |dir|, with short deadlines.
std::unique_ptr<OpenvpnFlutterWindowsPlugin> MakePlugin(
    const std::wstring& pipe, const TempDir& dir) {
  auto plugin = std::make_unique<OpenvpnFlutterWindowsPlugin>(nullptr);
  plugin->SetLauncherFactoryForTesting([pipe] {
    return std::make_unique<ServiceLauncher>(pipe, /*check_installation=*/false,
                                             5000);
  });
  SessionTimings timings;
  timings.management_connect_timeout_ms = 5000;
  timings.sigterm_grace_ms = 1000;
  timings.exit_grace_ms = 500;
  timings.poll_ms = 10;
  plugin->SetSessionTimingsForTesting(timings);

  auto reply = std::make_shared<AsyncReply>();
  auto result = std::make_unique<flutter::MethodResultFunctions<>>(
      [reply](const EncodableValue*) { reply->done = reply->success = true; },
      [reply](const std::string&, const std::string&, const EncodableValue*) {
        reply->done = true;
      },
      [reply] { reply->done = true; });
  flutter::MethodCall<EncodableValue> configure(
      "configure", std::make_unique<EncodableValue>(EncodableMap{
                       {EncodableValue("data_dir"),
                        EncodableValue(dir.path().u8string())}}));
  plugin->HandleControlCall(configure, std::move(result));
  EXPECT_TRUE(reply->success);
  return plugin;
}

EncodableValue ConnectArguments() {
  return EncodableValue(EncodableMap{
      {EncodableValue("config"),
       EncodableValue(std::string("client\nremote 192.0.2.1 1194\n<key>\n") +
                      kConfigSecret + "\n</key>\n")},
      {EncodableValue("name"), EncodableValue("Test")},
      {EncodableValue("username"), EncodableValue("risk1")},
      {EncodableValue("password"), EncodableValue(kPassword)},
      {EncodableValue("bypass_packages"),
       EncodableValue(EncodableList{EncodableValue("com.example")})},
      {EncodableValue("allowed_packages"), EncodableValue(EncodableList{})},
      {EncodableValue("cert_is_required"), EncodableValue(true)},
      {EncodableValue("private_key_password"),
       EncodableValue(kPrivateKeyPassword)},
      {EncodableValue("expire_at"), EncodableValue()},
  });
}

void ConnectedScript(FakeServer& server, const std::string& password) {
  server.Send("ENTER PASSWORD:");
  server.Expect(password);
  server.Send("SUCCESS: password is correct\r\n");
  server.Expect("state on");
  server.Expect("bytecount 1");
  server.Expect("log on all");
  server.Send(">HOLD:Waiting for hold release:0\r\n");
  server.Expect("hold release");
  server.Send(">PASSWORD:Need 'Private Key' password\r\n");
  server.Expect("password \"Private Key\" \"key passphrase\"");
  server.Send(">PASSWORD:Need 'Auth' username/password\r\n");
  server.Expect("username \"Auth\" \"risk1\"");
  server.Expect("password \"Auth\" \"s3cr\\\"et pass\"");
  server.Send(
      ">STATE:1761487201,WAIT,,,,,,\r\n"
      ">STATE:1761487202,AUTH,,,,,,\r\n"
      ">STATE:1761487205,CONNECTED,SUCCESS,10.8.0.2,192.0.2.1,1194,,,\r\n"
      ">LOG:1761487205,I,Initialization Sequence Completed\r\n"
      ">LOG:1761487205,D,echo s3cr\"et pass and key passphrase\r\n"
      ">BYTECOUNT:4096,8192\r\n");
}

std::vector<std::string> LogMessages(OpenvpnFlutterWindowsPlugin& plugin) {
  std::vector<std::string> messages;
  // Kept alive for the loop: the list lives in the reply.
  const std::shared_ptr<AsyncReply> reply = Call(plugin, "logs");
  for (const EncodableValue& line : std::get<EncodableList>(reply->value)) {
    const auto& map = std::get<EncodableMap>(line);
    messages.push_back(
        std::get<std::string>(map.at(EncodableValue("message"))));
  }
  return messages;
}

void ExpectNoSecretInLogs(OpenvpnFlutterWindowsPlugin& plugin) {
  for (const std::string& message : LogMessages(plugin)) {
    for (const char* secret :
         {kPassword, "s3cr\\\"et pass", kPrivateKeyPassword, kConfigSecret}) {
      EXPECT_EQ(message.find(secret), std::string::npos) << message;
    }
  }
}

}  // namespace

TEST(PluginConnect, ConnectsCountsAndDisconnectsWithinTenSeconds) {
  TempDir dir;
  const std::wstring pipe = UniquePipeName();
  std::string management_password;
  FakeInteractiveService service(
      pipe, std::u16string(u"0x00000000\n") + kFakePid + u"\nProcess ID",
      [&management_password](FakeServer& server, const std::string& password) {
        management_password = password;
        ConnectedScript(server, password);
        server.Expect("signal SIGTERM");
        server.Send(
            "SUCCESS: signal SIGTERM thrown\r\n"
            ">STATE:1761487210,EXITING,SIGTERM,,,,,,\r\n");
      });
  {
    auto plugin = MakePlugin(pipe, dir);
    const auto connect = CallAndWait(*plugin, "connect", ConnectArguments());
    ASSERT_TRUE(connect->success) << connect->error_code << ": "
                                  << connect->error_message;
    EXPECT_EQ(std::get<bool>(connect->value), true);
    EXPECT_EQ(service.working_dir(), dir.path().u8string());
    // The configuration as given, "client\n" first.
    EXPECT_EQ(service.config().find("remote 192.0.2.1 1194"), size_t{7});

    ASSERT_TRUE(PumpUntil([&] { return Stage(*plugin) == "connected"; }));
    ASSERT_TRUE(PumpUntil([&] {
      const EncodableMap status =
          std::get<EncodableMap>(Call(*plugin, "status")->value);
      return std::get<int64_t>(status.at(EncodableValue("byte_out"))) == 8192;
    }));
    const EncodableMap status =
        std::get<EncodableMap>(Call(*plugin, "status")->value);
    EXPECT_EQ(std::get<int64_t>(status.at(EncodableValue("connected_on"))),
              int64_t{1761487205000});
    EXPECT_EQ(std::get<int64_t>(status.at(EncodableValue("byte_in"))), 4096);
    EXPECT_FALSE(dir.Empty());

    const auto disconnect_at = Clock::now();
    const auto disconnect = CallAndWait(*plugin, "disconnect");
    EXPECT_TRUE(disconnect->success);
    EXPECT_TRUE(disconnect->value.IsNull());
    ASSERT_TRUE(PumpUntil(
        [&] { return Stage(*plugin) == "disconnected"; },
        std::chrono::seconds(10)));
    EXPECT_LT(Clock::now() - disconnect_at, std::chrono::seconds(10));
    EXPECT_TRUE(PumpUntil([&] { return dir.Empty(); },
                          std::chrono::seconds(5)));
    EXPECT_TRUE(Call(*plugin, "last_error")->value.IsNull());
    EXPECT_TRUE(std::get<EncodableMap>(Call(*plugin, "status")->value)
                    .at(EncodableValue("connected_on"))
                    .IsNull());

    bool started_logged = false;
    for (const std::string& message : LogMessages(*plugin)) {
      started_logged |= message.rfind("openvpn.exe started (PID ", 0) == 0;
      ASSERT_FALSE(management_password.empty());
      EXPECT_EQ(message.find(management_password), std::string::npos);
    }
    EXPECT_TRUE(started_logged);
    ExpectNoSecretInLogs(*plugin);
  }
  service.Join();
  ASSERT_NE(service.server(), nullptr);
  EXPECT_EQ(service.server()->failures(), std::vector<std::string>());
}

// The user is not in "OpenVPN Administrators": the service refuses the
// configuration's location.
TEST(PluginConnect, NotAuthorizedIsAPlatformException) {
  TempDir dir;
  const std::wstring pipe = UniquePipeName();
  const std::u16string refusal =
      u"You have specified a config file location (C:\\Users\\risk1\\x.ovpn "
      u"relative to C:\\Program Files\\OpenVPN\\config) that requires admin "
      u"approval. This error may be avoided by adding your account to the "
      u"\"OpenVPN Administrators\" group";
  FakeInteractiveService service(pipe, u"0x20000001\n" + refusal + u"\n(null)");
  {
    auto plugin = MakePlugin(pipe, dir);
    const auto connect = CallAndWait(*plugin, "connect", ConnectArguments());
    EXPECT_FALSE(connect->success);
    EXPECT_EQ(connect->error_code, "openvpn_not_authorized");
    const std::string message = Utf8FromUtf16(refusal).value();
    EXPECT_EQ(connect->error_message, message);
    PumpMessages();
    EXPECT_EQ(Stage(*plugin), "disconnected");
    EXPECT_EQ(std::get<std::string>(Call(*plugin, "last_error")->value),
              message);
    EXPECT_TRUE(dir.Empty());
    ExpectNoSecretInLogs(*plugin);
  }
}

// No service listens: its pipe does not exist.
TEST(PluginConnect, MissingServiceIsAPlatformException) {
  TempDir dir;
  auto plugin = MakePlugin(UniquePipeName(), dir);
  const auto connect = CallAndWait(*plugin, "connect", ConnectArguments());
  EXPECT_FALSE(connect->success);
  EXPECT_EQ(connect->error_code, "openvpn_service_unavailable");
  EXPECT_EQ(Stage(*plugin), "disconnected");
  EXPECT_FALSE(Call(*plugin, "last_error")->value.IsNull());
  EXPECT_TRUE(dir.Empty());
}

// openvpn.exe disappears while connected.
TEST(PluginConnect, UnexpectedStopIsAnError) {
  TempDir dir;
  const std::wstring pipe = UniquePipeName();
  FakeInteractiveService service(
      pipe, std::u16string(u"0x00000000\n") + kFakePid + u"\nProcess ID",
      [](FakeServer& server, const std::string& password) {
        ConnectedScript(server, password);
      });
  {
    auto plugin = MakePlugin(pipe, dir);
    // Follows every stage, like the Dart side.
    const auto connect = CallAndWait(*plugin, "connect", ConnectArguments());
    ASSERT_TRUE(connect->success);
    ASSERT_TRUE(PumpUntil([&] { return Stage(*plugin) == "disconnected"; }));
    EXPECT_EQ(std::get<std::string>(Call(*plugin, "last_error")->value),
              kUnexpectedStopError);
    EXPECT_TRUE(PumpUntil([&] { return dir.Empty(); },
                          std::chrono::seconds(5)));
  }
}

// expire_at: the plugin disconnects by itself.
TEST(PluginConnect, ExpireAtDisconnects) {
  TempDir dir;
  const std::wstring pipe = UniquePipeName();
  FakeInteractiveService service(
      pipe, std::u16string(u"0x00000000\n") + kFakePid + u"\nProcess ID",
      [](FakeServer& server, const std::string& password) {
        ConnectedScript(server, password);
        server.Expect("signal SIGTERM");
        server.Send(">STATE:1761487210,EXITING,SIGTERM,,,,,,\r\n");
      });
  {
    auto plugin = MakePlugin(pipe, dir);
    EncodableValue arguments = ConnectArguments();
    const int64_t expire_at =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count() +
        2000;
    std::get<EncodableMap>(arguments)[EncodableValue("expire_at")] =
        EncodableValue(expire_at);
    const auto connect = CallAndWait(*plugin, "connect", arguments);
    ASSERT_TRUE(connect->success);
    ASSERT_TRUE(PumpUntil([&] { return Stage(*plugin) == "connected"; }));
    ASSERT_TRUE(PumpUntil([&] { return Stage(*plugin) == "disconnected"; }));
    EXPECT_TRUE(Call(*plugin, "last_error")->value.IsNull());
    EXPECT_TRUE(PumpUntil([&] { return dir.Empty(); },
                          std::chrono::seconds(5)));
  }
  service.Join();
  EXPECT_EQ(service.server()->failures(), std::vector<std::string>());
}

TEST(DefaultDataDirectory, IsUnderLocalAppDataAndNamedAfterTheExe) {
  const std::filesystem::path path = DefaultDataDirectory();
  ASSERT_FALSE(path.empty());
  EXPECT_EQ(path.filename().wstring(), L"openvpn_flutter");
  EXPECT_EQ(path.parent_path().filename().wstring(),
            L"openvpn_flutter_windows_test");
  wchar_t local[MAX_PATH];
  ASSERT_GT(::GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH), 0u);
  EXPECT_EQ(path.parent_path().parent_path().wstring(),
            std::filesystem::path(local).wstring());
}

}  // namespace test
}  // namespace openvpn_flutter_windows
