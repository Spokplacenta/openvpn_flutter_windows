// Tests of vpn_session.{h,cpp}: whole sessions against a fake launcher (which
// stands for the Interactive Service: it reads the options openvpn.exe would
// get and plays a fake management interface on their port, with the password
// of their file) and the fake management interface of
// fake_management_server.h. Portable: MSVC on Windows, clang in CI.

#include "vpn_session.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "fake_management_server.h"
#include "management_password_file.h"

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace openvpn_flutter_windows {
namespace test {

namespace {

using Clock = std::chrono::steady_clock;

const char kUsername[] = "risk1";
const char kPassword[] = "s3cr\"et pass";
const char kPrivateKeyPassword[] = "key passphrase";
// Stands for the keys an inline configuration holds.
const char kConfigSecret[] = "CONFIG-SECRET-KEY-MATERIAL";

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  std::ostringstream content;
  content << stream.rdbuf();
  return content.str();
}

std::filesystem::path PathFromUtf8(const std::string& text) {
#if defined(__cpp_char8_t)
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
#else
  return std::filesystem::u8path(text);
#endif
}

// A fresh data folder (its parent exists, the folder itself does not).
class DataDir {
 public:
  DataDir()
      : root_(std::filesystem::temp_directory_path() /
              ("ofw-session-" + RandomHex(8))),
        path_(root_ / "app" / "openvpn_flutter") {}
  ~DataDir() {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }
  const std::filesystem::path& path() const { return path_; }

  std::vector<std::string> Files() const {
    std::vector<std::string> names;
    std::error_code error;
    for (std::filesystem::directory_iterator it(path_, error), end;
         !error && it != end; it.increment(error)) {
      names.push_back(it->path().filename().string());
    }
    return names;
  }

 private:
  std::filesystem::path root_;
  std::filesystem::path path_;
};

// What the fake launcher saw and does; shared with the test, since the
// session owns the launcher.
struct LauncherState {
  std::mutex mutex;
  // Launch answers this error instead of starting anything.
  std::optional<ServiceError> error;
  // Played on the management port once the session connects.
  std::function<void(FakeServer&, LauncherState&)> script;
  // Terminate fails with this reason.
  std::optional<std::string> terminate_failure;

  StartupData data;
  std::string config;
  std::string config_path;
  std::string management_password;
  int launches = 0;
  int terminations = 0;
  int closes = 0;
  OpenvpnLauncher::ExitCallback on_exit;
  // Set by a successful Terminate: the fake openvpn.exe must "die".
  std::atomic<bool> killed{false};
  std::unique_ptr<FakeServer> server;

  void ReportExit(const std::string& message) {
    OpenvpnLauncher::ExitCallback callback;
    {
      std::lock_guard<std::mutex> lock(mutex);
      callback = on_exit;
    }
    callback(message);
  }

  // The script part of a process that ignores SIGTERM until it is killed.
  void WaitUntilKilled() {
    const auto deadline = Clock::now() + std::chrono::seconds(20);
    while (!killed && Clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }

  void JoinServer() {
    if (server) {
      server->Join();
    }
  }
};

class FakeLauncher : public OpenvpnLauncher {
 public:
  explicit FakeLauncher(std::shared_ptr<LauncherState> state)
      : state_(std::move(state)) {}

  LaunchResult Launch(const StartupData& data, ExitCallback on_exit) override {
    LauncherState& state = *state_;
    std::lock_guard<std::mutex> lock(state.mutex);
    ++state.launches;
    state.data = data;
    state.on_exit = std::move(on_exit);
    // What openvpn.exe would read: `--config <path> --management 127.0.0.1
    // <port> <file> ...`.
    std::smatch match;
    // The test paths have no space: quotes are optional.
    const std::regex options(
        "--config \"?([^\" ]+)\"? --management 127\\.0\\.0\\.1 ([0-9]+) "
        "\"?([^\" ]+)\"? --management-hold --management-query-passwords");
    if (!std::regex_match(data.options, match, options)) {
      return {std::nullopt, ServiceError{"test", "bad options " + data.options}};
    }
    state.config_path = match[1];
    state.config = ReadFile(PathFromUtf8(match[1]));
    std::string password = ReadFile(PathFromUtf8(match[3]));
    state.management_password = password.substr(0, password.find('\n'));
    if (state.error) {
      return {std::nullopt, state.error};
    }
    if (state.script) {
      state.server = std::make_unique<FakeServer>(
          static_cast<uint16_t>(std::stoi(match[2])));
      auto script = state.script;
      std::shared_ptr<LauncherState> shared = state_;
      state.server->Play(
          [script, shared](FakeServer& server) { script(server, *shared); });
    }
    return {4242u, std::nullopt};
  }

  std::optional<std::string> Terminate() override {
    std::lock_guard<std::mutex> lock(state_->mutex);
    ++state_->terminations;
    if (state_->terminate_failure) {
      return state_->terminate_failure;
    }
    state_->killed = true;
    return std::nullopt;
  }

  void Close() override {
    std::lock_guard<std::mutex> lock(state_->mutex);
    ++state_->closes;
  }

 private:
  std::shared_ptr<LauncherState> state_;
};

ConnectRequest Request() {
  ConnectRequest request;
  request.config = std::string("client\nremote 192.0.2.1 1194\n<key>\n") +
                   kConfigSecret + "\n</key>\n";
  request.username = kUsername;
  request.password = kPassword;
  request.private_key_password = kPrivateKeyPassword;
  return request;
}

// The management password, subscriptions and hold release.
void Handshake(FakeServer& server, LauncherState& state) {
  server.Send("ENTER PASSWORD:");
  server.Expect(state.management_password);
  server.Send(
      "SUCCESS: password is correct\r\n"
      ">INFO:OpenVPN Management Interface Version 5 -- type 'help' for more "
      "info\r\n");
  server.Expect("state on");
  server.Expect("bytecount 1");
  server.Expect("log on all");
  server.Send(">HOLD:Waiting for hold release:0\r\n");
  server.Expect("hold release");
  server.Send("SUCCESS: hold release succeeded\r\n");
}

void Credentials(FakeServer& server) {
  server.Send(">PASSWORD:Need 'Private Key' password\r\n");
  server.Expect("password \"Private Key\" \"key passphrase\"");
  server.Send(">PASSWORD:Need 'Auth' username/password\r\n");
  server.Expect("username \"Auth\" \"risk1\"");
  server.Expect("password \"Auth\" \"s3cr\\\"et pass\"");
}

void UpToConnected(FakeServer& server, LauncherState& state) {
  Handshake(server, state);
  Credentials(server);
  server.Send(
      ">STATE:1761487201,WAIT,,,,,,\r\n"
      ">STATE:1761487202,AUTH,,,,,,\r\n"
      ">STATE:1761487203,GET_CONFIG,,,,,,\r\n"
      ">STATE:1761487204,ASSIGN_IP,,10.8.0.2,,,,\r\n"
      ">STATE:1761487204,ADD_ROUTES,,,,,,\r\n"
      ">STATE:1761487205,CONNECTED,SUCCESS,10.8.0.2,192.0.2.1,1194,,,\r\n"
      ">LOG:1761487205,I,Initialization Sequence Completed\r\n"
      // A line that should never repeat secrets, but might.
      ">LOG:1761487205,D,echo s3cr\"et pass and key passphrase\r\n"
      ">BYTECOUNT:1024,2048\r\n"
      ">BYTECOUNT:4096,8192\r\n");
}

// openvpn.exe's answer to `signal SIGTERM`, before it exits.
void ExitOnSigterm(FakeServer& server) {
  server.Expect("signal SIGTERM");
  server.Send(
      "SUCCESS: signal SIGTERM thrown\r\n"
      ">STATE:1761487210,EXITING,SIGTERM,,,,,,\r\n");
}

void ExpectNoSecret(Recorder& recorder, const LauncherState& state) {
  const std::vector<std::string> secrets = {
      kPassword, "s3cr\\\"et pass", kPrivateKeyPassword,
      state.management_password, kConfigSecret};
  for (const auto& [level, message] : recorder.logs()) {
    for (const std::string& secret : secrets) {
      ASSERT_FALSE(secret.empty());
      EXPECT_EQ(message.find(secret), std::string::npos)
          << "[" << level << "] " << message;
    }
  }
}

bool HasLogStartingWith(Recorder& recorder, const std::string& level,
                        const std::string& prefix) {
  for (const auto& [l, m] : recorder.logs()) {
    if (l == level && m.rfind(prefix, 0) == 0) {
      return true;
    }
  }
  return false;
}

// Short deadlines, for the tests that do not measure the real ones.
SessionTimings FastTimings() {
  SessionTimings timings;
  timings.management_connect_timeout_ms = 5000;
  timings.sigterm_grace_ms = 300;
  timings.exit_grace_ms = 300;
  timings.poll_ms = 10;
  return timings;
}

void WaitForByteOut(VpnSession& session, uint64_t value) {
  const auto deadline = Clock::now() + std::chrono::seconds(10);
  while (session.status().byte_out != value && Clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

}  // namespace

TEST(ConnectRequest, IsValidated) {
  ConnectRequest request = Request();
  EXPECT_EQ(ValidateConnectRequest(request, 1000), std::nullopt);
  request.expire_at = 1001;
  EXPECT_EQ(ValidateConnectRequest(request, 1000), std::nullopt);
  request.expire_at = 1000;
  std::optional<ServiceError> error = ValidateConnectRequest(request, 1000);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code, "invalid_argument");
  EXPECT_EQ(error->message, "expireAt is in the past");
  request = Request();
  request.config.clear();
  error = ValidateConnectRequest(request, 1000);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code, "invalid_config");
}

// connect, CONNECTED, counters, disconnect within 10 s, no file left, no
// secret logged.
TEST(VpnSession, ConnectsAndDisconnects) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  state->script = [](FakeServer& server, LauncherState& state) {
    UpToConnected(server, state);
    ExitOnSigterm(server);
  };
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks());

  ASSERT_EQ(session.Start(Request()), std::nullopt);
  EXPECT_EQ(state->launches, 1);
  EXPECT_EQ(state->config, Request().config);
  EXPECT_EQ(state->data.working_dir, dir.path().string());
  EXPECT_EQ(state->data.std_input, "");
  EXPECT_EQ(PathFromUtf8(state->config_path).parent_path(), dir.path());
  EXPECT_EQ(dir.Files().size(), 2u);  // The configuration and the password.
#ifndef _WIN32
  struct stat info;
  ASSERT_EQ(::stat(dir.path().c_str(), &info), 0);
  EXPECT_EQ(info.st_mode & 0777, 0700u);
  ASSERT_EQ(::stat(state->config_path.c_str(), &info), 0);
  EXPECT_EQ(info.st_mode & 0777, 0600u);
#endif

  ASSERT_TRUE(recorder.WaitForStage("connected"));
  WaitForByteOut(session, 8192);
  const ManagementStatus status = session.status();
  EXPECT_EQ(status.connected_on, std::optional<int64_t>(1761487205000));
  EXPECT_EQ(status.byte_in, 4096u);
  EXPECT_EQ(status.byte_out, 8192u);

  const auto disconnect_at = Clock::now();
  session.Disconnect();
  ASSERT_TRUE(recorder.WaitForStage("disconnected"));
  EXPECT_LT(Clock::now() - disconnect_at, std::chrono::seconds(10));
  ASSERT_TRUE(session.WaitUntilStopped(10000));
  state->JoinServer();
  EXPECT_EQ(state->server->failures(), std::vector<std::string>());

  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "wait_connection",
                                      "authenticating", "get_config",
                                      "assign_ip", "add_routes", "connected",
                                      "disconnecting", "exiting",
                                      "disconnected"}));
  EXPECT_EQ(session.last_error(), std::nullopt);
  EXPECT_EQ(session.status().connected_on, std::nullopt);
  EXPECT_EQ(state->terminations, 0);
  EXPECT_EQ(state->closes, 1);
  EXPECT_TRUE(dir.Files().empty());
  EXPECT_TRUE(recorder.HasLog("info", "openvpn.exe started (PID 4242)"));
  EXPECT_TRUE(recorder.HasLog("debug", "echo *** and ***"));
  ExpectNoSecret(recorder, *state);
}

TEST(VpnSession, ExpireAtDisconnects) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  state->script = [](FakeServer& server, LauncherState& state) {
    UpToConnected(server, state);
    ExitOnSigterm(server);
  };
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks(), FastTimings());
  ConnectRequest request = Request();
  request.expire_at = NowMs() + 1500;
  ASSERT_EQ(session.Start(request), std::nullopt);
  ASSERT_TRUE(recorder.WaitForStage("connected"));
  // Nobody calls Disconnect.
  ASSERT_TRUE(session.WaitUntilStopped(10000));
  EXPECT_GE(NowMs(), *request.expire_at);
  state->JoinServer();
  EXPECT_EQ(state->server->failures(), std::vector<std::string>());
  const std::vector<std::string> stages = recorder.stages();
  ASSERT_GE(stages.size(), 3u);
  EXPECT_EQ(std::vector<std::string>(stages.end() - 3, stages.end()),
            (std::vector<std::string>{"disconnecting", "exiting",
                                      "disconnected"}));
  EXPECT_TRUE(recorder.HasLog("info", "expire_at reached: disconnecting"));
  EXPECT_EQ(session.last_error(), std::nullopt);
  EXPECT_TRUE(dir.Files().empty());
}

TEST(VpnSession, ExpireAtInThePastIsRefused) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks());
  ConnectRequest request = Request();
  request.expire_at = NowMs() - 1;
  const std::optional<ServiceError> error = session.Start(request);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code, "invalid_argument");
  EXPECT_EQ(state->launches, 0);
  EXPECT_TRUE(session.stopped());
  EXPECT_EQ(session.last_error(),
            std::optional<std::string>("expireAt is in the past"));
  EXPECT_TRUE(recorder.stages().empty());
  EXPECT_TRUE(dir.Files().empty());
}

TEST(VpnSession, EmptyConfigIsRefused) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks());
  ConnectRequest request = Request();
  request.config.clear();
  const std::optional<ServiceError> error = session.Start(request);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code, "invalid_config");
  EXPECT_EQ(state->launches, 0);
  EXPECT_TRUE(recorder.stages().empty());
}

// Service missing, user outside the group, any other refusal: the error of
// the launcher, as last_error too, no stage, no file left.
TEST(VpnSession, LauncherErrorsAreReturned) {
  const std::vector<ServiceError> errors = {
      {"openvpn_not_installed", "OpenVPN 2.7 is not installed"},
      {"openvpn_service_unavailable",
       "The OpenVPN Interactive Service (OpenVPNServiceInteractive) is not "
       "running"},
      {"openvpn_not_authorized",
       "You have specified a config file location (C:\\Users\\risk1\\x) "
       "relative to C:\\Program Files\\OpenVPN\\config that requires admin "
       "approval. This error may be avoided by adding your account to the "
       "\"OpenVPN Administrators\" group"},
      {"start_failed", "0x20000003: something else"},
  };
  for (const ServiceError& expected : errors) {
    DataDir dir;
    auto state = std::make_shared<LauncherState>();
    state->error = expected;
    Recorder recorder;
    VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                       recorder.callbacks());
    const std::optional<ServiceError> error = session.Start(Request());
    ASSERT_TRUE(error.has_value()) << expected.code;
    EXPECT_EQ(error->code, expected.code);
    EXPECT_EQ(error->message, expected.message);
    EXPECT_EQ(session.last_error(),
              std::optional<std::string>(expected.message));
    EXPECT_TRUE(session.stopped());
    EXPECT_EQ(state->launches, 1);
    EXPECT_EQ(state->closes, 1);
    EXPECT_TRUE(recorder.stages().empty()) << expected.code;
    EXPECT_TRUE(recorder.HasLog("error", expected.message));
    EXPECT_TRUE(dir.Files().empty()) << expected.code;
    ExpectNoSecret(recorder, *state);
  }
}

TEST(VpnSession, AuthenticationFailure) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  state->script = [](FakeServer& server, LauncherState& state) {
    Handshake(server, state);
    Credentials(server);
    server.Send(
        ">STATE:1761487201,WAIT,,,,,,\r\n"
        ">STATE:1761487202,AUTH,,,,,,\r\n"
        ">LOG:1761487203,N,AUTH: Received control message: AUTH_FAILED\r\n"
        ">PASSWORD:Verification Failed: 'Auth'\r\n"
        ">STATE:1761487203,EXITING,auth-failure,,,,,,\r\n");
  };
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks(), FastTimings());
  ASSERT_EQ(session.Start(Request()), std::nullopt);
  ASSERT_TRUE(session.WaitUntilStopped(10000));
  state->JoinServer();
  EXPECT_EQ(state->server->failures(), std::vector<std::string>());
  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "wait_connection",
                                      "authenticating", "auth_failed",
                                      "exiting", "disconnected"}));
  EXPECT_EQ(session.last_error(),
            std::optional<std::string>(
                "Authentication failed: Verification Failed: 'Auth'"));
  EXPECT_TRUE(dir.Files().empty());
  ExpectNoSecret(recorder, *state);
}

TEST(VpnSession, UnexpectedStop) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  state->script = [](FakeServer& server, LauncherState& state) {
    UpToConnected(server, state);
    // Then openvpn.exe disappears.
  };
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks(), FastTimings());
  ASSERT_EQ(session.Start(Request()), std::nullopt);
  ASSERT_TRUE(session.WaitUntilStopped(10000));
  state->JoinServer();
  const std::vector<std::string> stages = recorder.stages();
  ASSERT_GE(stages.size(), 3u);
  EXPECT_EQ(std::vector<std::string>(stages.end() - 3, stages.end()),
            (std::vector<std::string>{"connected", "error", "disconnected"}));
  EXPECT_EQ(session.last_error(),
            std::optional<std::string>(kUnexpectedStopError));
  EXPECT_TRUE(dir.Files().empty());
}

// openvpn.exe exits before opening its management interface (a bad
// configuration): the service's exit message ends the wait.
TEST(VpnSession, ExitBeforeTheManagementInterface) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  Recorder recorder;
  SessionTimings timings = FastTimings();
  timings.management_connect_timeout_ms = 60000;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks(), timings);
  const auto start = Clock::now();
  ASSERT_EQ(session.Start(Request()), std::nullopt);
  state->ReportExit("OpenVPN exited with error: exit code = 1");
  ASSERT_TRUE(session.WaitUntilStopped(10000));
  EXPECT_LT(Clock::now() - start, std::chrono::seconds(5));
  EXPECT_EQ(recorder.stages(),
            (std::vector<std::string>{"connecting", "error", "disconnected"}));
  EXPECT_EQ(session.last_error(),
            std::optional<std::string>(
                "OpenVPN exited with error: exit code = 1"));
  EXPECT_TRUE(recorder.HasLog(
      "warning",
      "OpenVPN Interactive Service: OpenVPN exited with error: exit code = "
      "1"));
  EXPECT_TRUE(dir.Files().empty());
}

// openvpn.exe ignores SIGTERM: it is killed, and `disconnected` still comes
// within 10 s with the real deadlines.
TEST(VpnSession, KillsAProcessThatIgnoresSigterm) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  state->script = [](FakeServer& server, LauncherState& state) {
    UpToConnected(server, state);
    server.Expect("signal SIGTERM");
    state.WaitUntilKilled();
  };
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks());
  ASSERT_EQ(session.Start(Request()), std::nullopt);
  ASSERT_TRUE(recorder.WaitForStage("connected"));
  const auto disconnect_at = Clock::now();
  session.Disconnect();
  ASSERT_TRUE(session.WaitUntilStopped(15000));
  EXPECT_LT(Clock::now() - disconnect_at, std::chrono::seconds(10));
  EXPECT_GE(Clock::now() - disconnect_at, std::chrono::seconds(5));
  state->JoinServer();
  EXPECT_EQ(state->terminations, 1);
  const std::vector<std::string> stages = recorder.stages();
  ASSERT_GE(stages.size(), 2u);
  EXPECT_EQ(std::vector<std::string>(stages.end() - 2, stages.end()),
            (std::vector<std::string>{"disconnecting", "disconnected"}));
  EXPECT_EQ(session.last_error(), std::nullopt);
  EXPECT_TRUE(HasLogStartingWith(recorder, "warning",
                                 "openvpn.exe did not exit within 5000 ms"));
  EXPECT_TRUE(dir.Files().empty());
}

// The forced stop is refused (no PROCESS_TERMINATE right): `error`, then
// `disconnected`, still within the deadline, with the reason.
TEST(VpnSession, ReportsAProcessThatCannotBeKilled) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  state->terminate_failure = "Access is denied. (5)";
  state->script = [](FakeServer& server, LauncherState& state) {
    UpToConnected(server, state);
    server.Expect("signal SIGTERM");
    state.WaitUntilKilled();
  };
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks(), FastTimings());
  ASSERT_EQ(session.Start(Request()), std::nullopt);
  ASSERT_TRUE(recorder.WaitForStage("connected"));
  session.Disconnect();
  ASSERT_TRUE(session.WaitUntilStopped(10000));
  state->killed = true;  // Lets the fake process end.
  state->JoinServer();
  const std::vector<std::string> stages = recorder.stages();
  ASSERT_GE(stages.size(), 3u);
  EXPECT_EQ(std::vector<std::string>(stages.end() - 3, stages.end()),
            (std::vector<std::string>{"disconnecting", "error",
                                      "disconnected"}));
  EXPECT_EQ(session.last_error(),
            std::optional<std::string>(
                "openvpn.exe did not exit after SIGTERM and could not be "
                "stopped: Access is denied. (5)"));
  EXPECT_TRUE(dir.Files().empty());
}

// Destroying the session (the plugin goes away) stops openvpn.exe without
// sending anything.
TEST(VpnSession, DestructionStopsOpenvpnSilently) {
  DataDir dir;
  auto state = std::make_shared<LauncherState>();
  state->script = [](FakeServer& server, LauncherState& state) {
    UpToConnected(server, state);
    ExitOnSigterm(server);
  };
  Recorder recorder;
  {
    VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                       recorder.callbacks(), FastTimings());
    ASSERT_EQ(session.Start(Request()), std::nullopt);
    ASSERT_TRUE(recorder.WaitForStage("connected"));
  }
  state->JoinServer();
  EXPECT_EQ(state->server->failures(), std::vector<std::string>());
  EXPECT_EQ(recorder.stages().back(), "connected");
  EXPECT_TRUE(dir.Files().empty());
}

TEST(VpnSession, RemovesFilesLeftByAPreviousSession) {
  DataDir dir;
  std::filesystem::create_directories(dir.path());
  std::ofstream(dir.path() / "config-0123456789abcdef.ovpn") << "old";
  std::ofstream(dir.path() / "management-0123456789abcdef.pw") << "old";
  std::ofstream(dir.path() / "keep.txt") << "not ours";
  auto state = std::make_shared<LauncherState>();
  state->error = ServiceError{"openvpn_service_unavailable", "stopped"};
  Recorder recorder;
  VpnSession session(dir.path(), std::make_unique<FakeLauncher>(state),
                     recorder.callbacks());
  ASSERT_TRUE(session.Start(Request()).has_value());
  EXPECT_EQ(dir.Files(), std::vector<std::string>{"keep.txt"});
}

}  // namespace test
}  // namespace openvpn_flutter_windows
