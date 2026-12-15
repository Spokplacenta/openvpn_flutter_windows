// Tests of interactive_service.{h,cpp} against a fake service: a named pipe
// in message mode, on a private name, that answers like openvpnserv
// (interactive.c) with the frames of tool/risk1/RESULTATS.md. Windows only.

#include "interactive_service.h"

#include <gtest/gtest.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace openvpn_flutter_windows {
namespace test {

namespace {

std::vector<uint8_t> Frame(const std::u16string& text) {
  std::vector<uint8_t> bytes;
  for (const char16_t c : text) {
    bytes.push_back(static_cast<uint8_t>(c & 0xFF));
    bytes.push_back(static_cast<uint8_t>(c >> 8));
  }
  return bytes;
}

std::wstring UniquePipeName() {
  static std::atomic<int> counter{0};
  return L"\\\\.\\pipe\\openvpn_flutter_windows_test_" +
         std::to_wstring(::GetCurrentProcessId()) + L"_" +
         std::to_wstring(counter++) + L"\\service";
}

// One fake service instance: accepts one client, reads its startup message,
// then writes |answers| in order, waiting |pause| before each later one.
class FakeService {
 public:
  FakeService(std::wstring name, std::vector<std::u16string> answers,
              std::chrono::milliseconds pause = std::chrono::milliseconds(0))
      : name_(std::move(name)) {
    pipe_ = ::CreateNamedPipeW(
        name_.c_str(), PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1, 4096, 4096,
        0, nullptr);
    thread_ = std::thread([this, answers = std::move(answers), pause] {
      if (!::ConnectNamedPipe(pipe_, nullptr) &&
          ::GetLastError() != ERROR_PIPE_CONNECTED) {
        return;
      }
      std::vector<uint8_t> buffer(8192 * 2);
      DWORD read = 0;
      if (::ReadFile(pipe_, buffer.data(), static_cast<DWORD>(buffer.size()),
                     &read, nullptr)) {
        buffer.resize(read);
        received_ = buffer;
      }
      for (size_t i = 0; i < answers.size(); ++i) {
        if (i > 0) {
          std::this_thread::sleep_for(pause);
        }
        // Like ReturnProcessId and ReturnError: no terminating NUL.
        const std::vector<uint8_t> bytes = Frame(answers[i]);
        DWORD written = 0;
        ::WriteFile(pipe_, bytes.data(), static_cast<DWORD>(bytes.size()),
                    &written, nullptr);
      }
      ::FlushFileBuffers(pipe_);
      if (hold_open_) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
      }
      ::DisconnectNamedPipe(pipe_);
    });
  }

  ~FakeService() {
    thread_.join();
    ::CloseHandle(pipe_);
  }

  bool ok() const { return pipe_ != INVALID_HANDLE_VALUE; }
  void hold_open() { hold_open_ = true; }
  // Valid once the client got its first answer.
  const std::vector<uint8_t>& received() const { return received_; }

 private:
  std::wstring name_;
  HANDLE pipe_ = INVALID_HANDLE_VALUE;
  std::atomic<bool> hold_open_{false};
  std::vector<uint8_t> received_;
  std::thread thread_;
};

const StartupData kStartup = {
    "C:\\Users\\risk1\\AppData\\Local\\app\\openvpn_flutter",
    "--config config.ovpn --management 127.0.0.1 51234 management.pw "
    "--management-hold --management-query-passwords",
    ""};

}  // namespace

TEST(InteractiveServiceClient, StartsAndReadsTheExitMessage) {
  const std::wstring name = UniquePipeName();
  FakeService service(
      name,
      {u"0x00000000\n0x00001a2c\nProcess ID",
       u"0x20000000\nOpenVPN exited with error: exit code = 1\n(null)"},
      std::chrono::milliseconds(200));
  ASSERT_TRUE(service.ok());

  InteractiveServiceClient client(name);
  const ServiceStartResult result = client.Start(kStartup, 5000);
  ASSERT_FALSE(result.error.has_value()) << result.error->message;
  EXPECT_EQ(result.pid, std::optional<uint32_t>(0x1a2c));
  EXPECT_EQ(service.received(), *EncodeStartupData(kStartup));

  const std::optional<ServiceMessage> exit = client.WaitForMessage(5000);
  ASSERT_TRUE(exit.has_value());
  EXPECT_EQ(exit->code, kServiceErrorOpenvpnStartup);
  EXPECT_EQ(exit->line2, "OpenVPN exited with error: exit code = 1");

  // The service then closes the pipe.
  EXPECT_EQ(client.WaitForMessage(5000), std::nullopt);
}

TEST(InteractiveServiceClient, RefusalIsNotAuthorizedWithLine2) {
  const std::wstring name = UniquePipeName();
  FakeService service(
      name, {u"0x20000001\nYou have specified a config file location "
             u"(C:\\Users\\risk1\\AppData\\Local\\OpenVpnFlutterWindowsRisk1\\"
             u"risk1-test.ovpn relative to "
             u"C:\\Users\\risk1\\AppData\\Local\\OpenVpnFlutterWindowsRisk1) "
             u"that requires admin approval. This error may be avoided by "
             u"adding your account to the \"OpenVPN Administrators\" group\n"
             u"(null)"});
  ASSERT_TRUE(service.ok());

  InteractiveServiceClient client(name);
  const ServiceStartResult result = client.Start(kStartup, 5000);
  EXPECT_FALSE(result.pid.has_value());
  ASSERT_TRUE(result.error.has_value());
  EXPECT_EQ(result.error->code, "openvpn_not_authorized");
  EXPECT_EQ(result.error->message.rfind(
                "You have specified a config file location", 0),
            0u);
}

TEST(InteractiveServiceClient, MissingPipeIsServiceUnavailable) {
  InteractiveServiceClient client(UniquePipeName());
  const ServiceStartResult result = client.Start(kStartup, 1000);
  ASSERT_TRUE(result.error.has_value());
  EXPECT_EQ(result.error->code, "openvpn_service_unavailable");
}

TEST(InteractiveServiceClient, TooLongRequestIsRefusedLocally) {
  InteractiveServiceClient client(UniquePipeName());
  StartupData data = kStartup;
  data.options.assign(kMaxStartupDataChars, 'a');
  const ServiceStartResult result = client.Start(data, 1000);
  ASSERT_TRUE(result.error.has_value());
  EXPECT_EQ(result.error->code, "start_failed");
}

TEST(InteractiveServiceClient, CancelStopsTheWait) {
  const std::wstring name = UniquePipeName();
  FakeService service(name, {u"0x00000000\n0x00000010\nProcess ID"});
  service.hold_open();
  ASSERT_TRUE(service.ok());

  InteractiveServiceClient client(name);
  ASSERT_EQ(client.Start(kStartup, 5000).pid, std::optional<uint32_t>(16));

  const auto start = std::chrono::steady_clock::now();
  std::thread canceller([&client] {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    client.Cancel();
  });
  EXPECT_EQ(client.WaitForMessage(), std::nullopt);
  canceller.join();
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(3));
}

}  // namespace test
}  // namespace openvpn_flutter_windows
