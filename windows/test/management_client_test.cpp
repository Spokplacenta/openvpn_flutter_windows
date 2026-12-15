// Tests of management_client.{h,cpp} and management_password_file.{h,cpp}
// against a fake management interface: a loopback TCP server, in a thread,
// that plays openvpn.exe's side of a whole dialogue. Portable: built by MSVC
// with the example on Windows and by clang in the cpp-portable CI job.

#include "management_client.h"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "management_password_file.h"
#include "tcp_socket.h"

#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#else
#include <sys/stat.h>
#endif

namespace openvpn_flutter_windows {
namespace test {

namespace {

constexpr int kTimeoutMs = 10000;

const ManagementCredentials kCredentials = {"risk1", "s3cr\"et pass",
                                            "key passphrase"};
const char kManagementPassword[] = "0123456789abcdef0123456789abcdef";

// openvpn.exe's side of the management interface.
class FakeServer {
 public:
  FakeServer() : listener_(TcpSocket::ListenLoopback()) {}

  uint16_t port() const { return listener_.LocalPort(); }

  // Runs |script| in a thread once a client connects.
  void Play(std::function<void(FakeServer&)> script) {
    thread_ = std::thread([this, script = std::move(script)] {
      client_ = listener_.Accept(kTimeoutMs);
      if (!client_.valid()) {
        Fail("no client");
        return;
      }
      script(*this);
      client_.Close();
    });
  }

  void Join() {
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  ~FakeServer() { Join(); }

  void Send(const std::string& text) { client_.SendAll(text); }

  // The next line the client sent, without its line end; empty on timeout.
  std::string ReadLine() {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(kTimeoutMs);
    for (;;) {
      const size_t end = buffer_.find('\n');
      if (end != std::string::npos) {
        std::string line = buffer_.substr(0, end);
        buffer_.erase(0, end + 1);
        return line;
      }
      if (std::chrono::steady_clock::now() > deadline ||
          !client_.WaitReadable(100)) {
        if (std::chrono::steady_clock::now() > deadline) {
          return "";
        }
        continue;
      }
      char data[512];
      const long count = client_.Receive(data, sizeof(data));
      if (count <= 0) {
        return "";
      }
      buffer_.append(data, static_cast<size_t>(count));
    }
  }

  // Reads the next line and records it; a mismatch fails the test.
  void Expect(const std::string& expected) {
    const std::string line = ReadLine();
    std::lock_guard<std::mutex> lock(mutex_);
    received_.push_back(line);
    if (line != expected) {
      failures_.push_back("expected [" + expected + "], got [" + line + "]");
    }
  }

  void Fail(const std::string& failure) {
    std::lock_guard<std::mutex> lock(mutex_);
    failures_.push_back(failure);
  }

  std::vector<std::string> failures() {
    std::lock_guard<std::mutex> lock(mutex_);
    return failures_;
  }

 private:
  TcpSocket listener_;
  TcpSocket client_;
  std::string buffer_;
  std::thread thread_;
  std::mutex mutex_;
  std::vector<std::string> received_;
  std::vector<std::string> failures_;
};

// What the client reported through its callbacks.
class Recorder {
 public:
  ManagementCallbacks callbacks() {
    return {[this](const std::string& stage) {
              std::lock_guard<std::mutex> lock(mutex_);
              stages_.push_back(stage);
              changed_.notify_all();
            },
            [this](const std::string& level, const std::string& message) {
              std::lock_guard<std::mutex> lock(mutex_);
              logs_.push_back({level, message});
            }};
  }

  bool WaitForStage(const std::string& stage) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(
        lock, std::chrono::milliseconds(kTimeoutMs), [this, &stage] {
          return !stages_.empty() && stages_.back() == stage;
        });
  }

  std::vector<std::string> stages() {
    std::lock_guard<std::mutex> lock(mutex_);
    return stages_;
  }

  std::vector<std::pair<std::string, std::string>> logs() {
    std::lock_guard<std::mutex> lock(mutex_);
    return logs_;
  }

  bool HasLog(const std::string& level, const std::string& message) {
    for (const auto& [l, m] : logs()) {
      if (l == level && m == message) {
        return true;
      }
    }
    return false;
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<std::string> stages_;
  std::vector<std::pair<std::string, std::string>> logs_;
};

// No log line may contain a secret, even quoted for a command.
void ExpectNoSecretIn(Recorder& recorder) {
  const std::vector<std::string> secrets = {
      kCredentials.password, "s3cr\\\"et pass", kCredentials.private_key_password,
      kManagementPassword, "c2VjcmV0"};
  for (const auto& [level, message] : recorder.logs()) {
    for (const std::string& secret : secrets) {
      EXPECT_EQ(message.find(secret), std::string::npos)
          << "[" << level << "] " << message;
    }
  }
}

// The start of every dialogue: password, subscriptions, hold release.
void Handshake(FakeServer& server) {
  server.Send("ENTER PASSWORD:");
  server.Expect(kManagementPassword);
  server.Send(
      "SUCCESS: password is correct\r\n"
      ">INFO:OpenVPN Management Interface Version 5 -- type 'help' for more "
      "info\r\n");
  server.Expect("state on");
  server.Expect("bytecount 1");
  server.Expect("log on all");
  server.Send(
      "SUCCESS: real-time state notification set to ON\r\n"
      "SUCCESS: bytecount interval changed\r\n"
      ">LOG:1761487200,D,MANAGEMENT: Client connected from "
      "[AF_INET]127.0.0.1:50000\r\n"
      "END\r\n"
      "SUCCESS: real-time log notification set to ON\r\n"
      ">HOLD:Waiting for hold release:0\r\n");
  server.Expect("hold release");
  server.Send("SUCCESS: hold release succeeded\r\n");
}

void SendCredentialsRequest(FakeServer& server) {
  server.Send(">PASSWORD:Need 'Auth' username/password\r\n");
  server.Expect("username \"Auth\" \"risk1\"");
  server.Expect("password \"Auth\" \"s3cr\\\"et pass\"");
  server.Send(
      "SUCCESS: 'Auth' username entered, but not yet verified\r\n"
      "SUCCESS: 'Auth' password entered, but not yet verified\r\n");
}

}  // namespace

TEST(ManagementClient, PlaysAWholeConnection) {
  FakeServer server;
  ASSERT_NE(server.port(), 0);
  server.Play([](FakeServer& server) {
    Handshake(server);
    server.Send(">PASSWORD:Need 'Private Key' password\r\n");
    server.Expect("password \"Private Key\" \"key passphrase\"");
    SendCredentialsRequest(server);
    server.Send(
        ">STATE:1761487201,WAIT,,,,,,\r\n"
        ">STATE:1761487202,AUTH,,,,,,\r\n"
        ">PASSWORD:Auth-Token:c2VjcmV0\r\n"
        ">STATE:1761487203,GET_CONFIG,,,,,,\r\n"
        ">STATE:1761487204,ASSIGN_IP,,10.8.0.2,,,,\r\n"
        ">STATE:1761487204,ADD_ROUTES,,,,,,\r\n"
        ">STATE:1761487205,CONNECTED,SUCCESS,10.8.0.2,192.0.2.1,1194,,,\r\n"
        ">LOG:1761487205,I,Initialization Sequence Completed\r\n"
        ">LOG:1761487205,W,WARNING: this configuration may cache passwords\r\n"
        // Secrets a log line should never show, but might.
        ">LOG:1761487205,D,echo s3cr\"et pass and key passphrase\r\n"
        ">BYTECOUNT:1024,2048\r\n"
        ">BYTECOUNT:4096,8192\r\n");
    server.Expect("signal SIGTERM");
    server.Send(
        "SUCCESS: signal SIGTERM thrown\r\n"
        ">LOG:1761487210,I,SIGTERM[hard,] received, process exiting\r\n"
        ">STATE:1761487210,EXITING,SIGTERM,,,,,,\r\n");
  });

  Recorder recorder;
  ManagementClient client(recorder.callbacks(), kCredentials);
  client.Start(server.port(), kManagementPassword, kTimeoutMs);

  ASSERT_TRUE(recorder.WaitForStage("connected"));
  // Byte counts follow the connected state; wait for the last one.
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(kTimeoutMs);
  while (client.status().byte_out != 8192 &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  const ManagementStatus status = client.status();
  EXPECT_EQ(status.connected_on, std::optional<int64_t>(1761487205000));
  EXPECT_EQ(status.byte_in, 4096u);
  EXPECT_EQ(status.byte_out, 8192u);
  EXPECT_EQ(client.stage(), "connected");

  client.Disconnect();
  ASSERT_TRUE(client.WaitForExit(kTimeoutMs));
  server.Join();
  EXPECT_EQ(server.failures(), std::vector<std::string>());

  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "wait_connection",
                                      "authenticating", "get_config", "assign_ip", "add_routes",
                                      "connected", "disconnecting", "exiting",
                                      "disconnected"}));
  EXPECT_EQ(client.stage(), "disconnected");
  EXPECT_EQ(client.last_error(), std::nullopt);
  EXPECT_EQ(client.status().connected_on, std::nullopt);

  EXPECT_TRUE(recorder.HasLog(
      "info",
      "OpenVPN Management Interface Version 5 -- type 'help' for more info"));
  EXPECT_TRUE(recorder.HasLog("info", "Initialization Sequence Completed"));
  EXPECT_TRUE(recorder.HasLog(
      "warning", "WARNING: this configuration may cache passwords"));
  EXPECT_TRUE(recorder.HasLog("debug", "echo *** and ***"));
  EXPECT_TRUE(recorder.HasLog(
      "debug", "Management interface: > password \"Auth\" ***"));
  EXPECT_TRUE(recorder.HasLog(
      "debug", "Management interface: > password \"Private Key\" ***"));
  EXPECT_TRUE(recorder.HasLog(
      "debug", "Management interface: > username \"Auth\" ***"));
  EXPECT_TRUE(
      recorder.HasLog("debug", "Management interface: > signal SIGTERM"));
  ExpectNoSecretIn(recorder);
}

TEST(ManagementClient, VerificationFailedIsAuthFailedWithoutError) {
  FakeServer server;
  server.Play([](FakeServer& server) {
    Handshake(server);
    SendCredentialsRequest(server);
    server.Send(
        ">STATE:1761487201,WAIT,,,,,,\r\n"
        ">STATE:1761487202,AUTH,,,,,,\r\n"
        ">LOG:1761487203,N,AUTH: Received control message: AUTH_FAILED\r\n"
        ">PASSWORD:Verification Failed: 'Auth'\r\n"
        ">STATE:1761487203,EXITING,auth-failure,,,,,,\r\n");
  });

  Recorder recorder;
  ManagementClient client(recorder.callbacks(), kCredentials);
  client.Start(server.port(), kManagementPassword, kTimeoutMs);
  ASSERT_TRUE(client.WaitForExit(kTimeoutMs));
  server.Join();
  EXPECT_EQ(server.failures(), std::vector<std::string>());

  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "wait_connection",
                                      "authenticating", "auth_failed", "exiting",
                                      "disconnected"}));
  EXPECT_EQ(client.last_error(),
            std::optional<std::string>(
                "Authentication failed: Verification Failed: 'Auth'"));
  EXPECT_TRUE(recorder.HasLog("error",
                              "AUTH: Received control message: AUTH_FAILED"));
  EXPECT_TRUE(recorder.HasLog("error", "Verification Failed: 'Auth'"));
  ExpectNoSecretIn(recorder);
}

TEST(ManagementClient, UnexpectedEndIsAnError) {
  FakeServer server;
  server.Play([](FakeServer& server) {
    // No management password: the client subscribes right away.
    server.Send(
        ">INFO:OpenVPN Management Interface Version 5 -- type 'help' for more "
        "info\r\n");
    server.Expect("state on");
    server.Expect("bytecount 1");
    server.Expect("log on all");
    server.Send(">HOLD:Waiting for hold release:0\r\n");
    server.Expect("hold release");
    server.Send(
        ">STATE:1761487205,CONNECTED,SUCCESS,10.8.0.2,192.0.2.1,1194,,,\r\n"
        ">LOG:1761487206,N,TAP-WIN32 device lost\r\n");
    // Then openvpn.exe disappears.
  });

  Recorder recorder;
  ManagementClient client(recorder.callbacks(), kCredentials);
  client.Start(server.port(), "", kTimeoutMs);
  ASSERT_TRUE(client.WaitForExit(kTimeoutMs));
  server.Join();
  EXPECT_EQ(server.failures(), std::vector<std::string>());

  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "connected", "error",
                                      "disconnected"}));
  EXPECT_EQ(client.last_error(),
            std::optional<std::string>("TAP-WIN32 device lost"));
}

TEST(ManagementClient, NoInterfaceIsAnError) {
  // A port nobody listens on.
  const uint16_t port = PickFreeLoopbackPort();
  ASSERT_NE(port, 0);
  Recorder recorder;
  ManagementClient client(recorder.callbacks(), kCredentials);
  client.Start(port, "", 300);
  ASSERT_TRUE(client.WaitForExit(kTimeoutMs));
  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "error", "disconnected"}));
  ASSERT_TRUE(client.last_error().has_value());
  EXPECT_EQ(client.last_error()->rfind(
                "Cannot reach the OpenVPN management interface", 0),
            0u);
}

TEST(ManagementClient, DisconnectBeforeTheInterfaceAnswers) {
  FakeServer server;
  server.Play([](FakeServer& server) {
    server.Send("ENTER PASSWORD:");
    server.Expect(kManagementPassword);
    server.Send("SUCCESS: password is correct\r\n");
    server.Expect("state on");
    server.Expect("bytecount 1");
    server.Expect("log on all");
    // No hold release: SIGTERM right after the subscriptions.
    server.Expect("signal SIGTERM");
  });

  Recorder recorder;
  ManagementClient client(recorder.callbacks(), kCredentials);
  client.Disconnect();  // Before Start: ignored by the tracker.
  client.Start(server.port(), kManagementPassword, kTimeoutMs);
  client.Disconnect();
  ASSERT_TRUE(client.WaitForExit(kTimeoutMs));
  server.Join();
  EXPECT_EQ(server.failures(), std::vector<std::string>());
  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "disconnecting",
                                      "disconnected"}));
  EXPECT_EQ(client.last_error(), std::nullopt);
}

TEST(ManagementPasswordFile, IsPrivateAndRemoved) {
  const std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("ofw-test-" + RandomHex(8));
  std::filesystem::create_directories(directory);
  std::filesystem::path path;
  {
    std::optional<ManagementPasswordFile> file =
        ManagementPasswordFile::Create(directory);
    ASSERT_TRUE(file.has_value());
    path = file->path();
    EXPECT_EQ(path.parent_path(), directory);
    EXPECT_EQ(file->password().size(), 32u);
    EXPECT_NE(file->password(), ManagementPasswordFile::Create(directory)
                                    ->password());

    std::ifstream stream(path);
    std::string first_line;
    std::getline(stream, first_line);
    EXPECT_EQ(first_line, file->password());
    stream.close();

#ifdef _WIN32
    // A protected DACL with one entry: the current user.
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    ASSERT_EQ(::GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT,
                                      DACL_SECURITY_INFORMATION, nullptr,
                                      nullptr, &dacl, nullptr, &descriptor),
              ERROR_SUCCESS);
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    ::GetSecurityDescriptorControl(descriptor, &control, &revision);
    EXPECT_TRUE(control & SE_DACL_PROTECTED);
    ASSERT_NE(dacl, nullptr);
    EXPECT_EQ(dacl->AceCount, 1);
    void* ace = nullptr;
    ASSERT_TRUE(::GetAce(dacl, 0, &ace));
    const auto* allowed = static_cast<ACCESS_ALLOWED_ACE*>(ace);
    EXPECT_EQ(allowed->Header.AceType, ACCESS_ALLOWED_ACE_TYPE);
    HANDLE token = nullptr;
    ASSERT_TRUE(::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token));
    DWORD size = 0;
    ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buffer(size);
    ASSERT_TRUE(
        ::GetTokenInformation(token, TokenUser, buffer.data(), size, &size));
    ::CloseHandle(token);
    EXPECT_TRUE(::EqualSid(
        reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid,
        const_cast<DWORD*>(&allowed->SidStart)));
    ::LocalFree(descriptor);
#else
    struct stat info;
    ASSERT_EQ(::stat(path.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600u);
#endif
    EXPECT_TRUE(std::filesystem::exists(path));
  }
  EXPECT_FALSE(std::filesystem::exists(path));
  std::filesystem::remove_all(directory);
}

}  // namespace test
}  // namespace openvpn_flutter_windows
