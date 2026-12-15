#include "management_client.h"

#include <chrono>
#include <utility>

namespace openvpn_flutter_windows {

namespace {

// How often the reader checks whether it must stop.
constexpr int kPollMilliseconds = 100;
constexpr auto kConnectRetry = std::chrono::milliseconds(200);

int64_t NowMilliseconds() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

bool StartsWith(const std::string& text, const char* prefix) {
  return text.rfind(prefix, 0) == 0;
}

}  // namespace

ManagementClient::ManagementClient(ManagementCallbacks callbacks,
                                   ManagementCredentials credentials)
    : callbacks_(std::move(callbacks)), credentials_(std::move(credentials)) {}

ManagementClient::~ManagementClient() { Close(); }

void ManagementClient::Start(uint16_t port, std::string management_password,
                             int connect_timeout_ms) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    management_password_ = std::move(management_password);
    // The username is not treated as a secret in free text, only in the
    // commands (RedactCommand).
    secrets_ = {management_password_, credentials_.password,
                credentials_.private_key_password};
    tracker_.OnConnectRequested();
    status_ = ManagementStatus();
    stop_requested_ = false;
    sigterm_sent_ = false;
    // openvpn.exe starts in the CONNECTING state (RESULTATS.md, case 3).
    EmitAll(tracker_.OnManagementState("CONNECTING", ""));
  }
  reader_ = std::thread(
      [this, port, connect_timeout_ms] { Run(port, connect_timeout_ms); });
}

void ManagementClient::Disconnect() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (exited_) {
    return;
  }
  EmitAll(tracker_.OnStopRequested());
  stop_requested_ = true;
  if (authenticated_ && !sigterm_sent_) {
    sigterm_sent_ = true;
    Send("signal SIGTERM");
  }
}

bool ManagementClient::WaitForExit(int timeout_ms) {
  std::unique_lock<std::mutex> lock(mutex_);
  return exited_cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                             [this] { return exited_; });
}

void ManagementClient::Close() {
  closing_ = true;
  if (reader_.joinable()) {
    reader_.join();
  }
}

ManagementStatus ManagementClient::status() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return status_;
}

std::string ManagementClient::stage() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return tracker_.stage();
}

std::optional<std::string> ManagementClient::last_error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return tracker_.last_error();
}

void ManagementClient::Run(uint16_t port, int connect_timeout_ms) {
  // openvpn.exe opens the interface shortly after it starts.
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(connect_timeout_ms);
  TcpSocket socket;
  while (!closing_) {
    socket = TcpSocket::ConnectLoopback(port);
    if (socket.valid() || std::chrono::steady_clock::now() >= deadline) {
      break;
    }
    std::this_thread::sleep_for(kConnectRetry);
  }
  if (!socket.valid()) {
    if (!closing_) {
      std::lock_guard<std::mutex> lock(mutex_);
      const std::string message =
          "Cannot reach the OpenVPN management interface on 127.0.0.1:" +
          std::to_string(port);
      tracker_.OnErrorLog(message);
      Log("error", message);
    }
    OnExit();
    return;
  }
  {
    std::lock_guard<std::mutex> lock(send_mutex_);
    socket_ = std::move(socket);
  }
  if (management_password_.empty()) {
    std::lock_guard<std::mutex> lock(mutex_);
    Subscribe();
  }

  ManagementLineSplitter splitter;
  char buffer[4096];
  while (!closing_) {
    if (!socket_.WaitReadable(kPollMilliseconds)) {
      continue;
    }
    const long count = socket_.Receive(buffer, sizeof(buffer));
    if (count <= 0) {
      break;
    }
    for (const std::string& line :
         splitter.Feed(std::string_view(buffer, static_cast<size_t>(count)))) {
      std::lock_guard<std::mutex> lock(mutex_);
      HandleLine(line);
    }
  }
  {
    std::lock_guard<std::mutex> lock(send_mutex_);
    socket_.Close();
  }
  OnExit();
}

void ManagementClient::HandleLine(const std::string& raw) {
  const ManagementLine line = ParseManagementLine(raw);
  switch (line.type) {
    case ManagementLineType::kPasswordPrompt:
      // Never logged.
      Send(management_password_, /*log=*/false);
      Log("debug", "Management interface: password sent");
      break;
    case ManagementLineType::kSuccess:
      if (!authenticated_ && StartsWith(line.text, "password is correct")) {
        Subscribe();
      }
      Log("debug", "Management interface: SUCCESS: " + line.text);
      break;
    case ManagementLineType::kError:
      if (!authenticated_ && !management_password_.empty()) {
        tracker_.OnErrorLog("OpenVPN refused the management password: " +
                            line.text);
        Log("error", "Management interface: ERROR: " + line.text);
      } else {
        Log("warning", "Management interface: ERROR: " + line.text);
      }
      break;
    case ManagementLineType::kInfo:
      Log("info", line.text);
      break;
    case ManagementLineType::kHold:
      Log("debug", "Management interface: hold (" + line.text + ")");
      if (!stop_requested_) {
        Send("hold release");
      }
      break;
    case ManagementLineType::kState:
      HandleState(line);
      break;
    case ManagementLineType::kLog: {
      const std::string level = LogLevelFromFlags(line.log_flags);
      if (level == "error") {
        tracker_.OnErrorLog(RedactSecrets(line.message, secrets_));
      }
      Log(level, line.message);
      break;
    }
    case ManagementLineType::kByteCount:
      status_.byte_in = line.bytes_in;
      status_.byte_out = line.bytes_out;
      break;
    case ManagementLineType::kPassword:
      HandlePassword(line);
      break;
    case ManagementLineType::kFatal:
      tracker_.OnErrorLog(RedactSecrets(line.text, secrets_));
      Log("error", line.text);
      break;
    case ManagementLineType::kEnd:
      break;
    case ManagementLineType::kOther:
      Log("debug", "Management interface: " + line.text);
      break;
  }
}

void ManagementClient::HandleState(const ManagementLine& line) {
  const std::string before = tracker_.stage();
  const std::vector<std::string> stages =
      tracker_.OnManagementState(line.state, line.message);
  const std::string& after = tracker_.stage();
  if (after == "connected") {
    if (before != "connected") {
      status_.connected_on =
          line.time > 0 ? line.time * 1000 : NowMilliseconds();
    }
  } else {
    status_.connected_on.reset();
  }
  Log("debug", "State: " + line.text);
  EmitAll(stages);
}

void ManagementClient::HandlePassword(const ManagementLine& line) {
  const std::string realm = "'" + line.password_realm + "'";
  switch (line.password_event) {
    case PasswordEvent::kNeed:
      if (line.password_realm == "Auth") {
        Log("debug", "OpenVPN asks for the " + realm + " credentials");
        if (line.text.find(" SC:") != std::string::npos) {
          Log("warning",
              "The server asks for a static challenge answer, which the "
              "plugin does not support; the password is sent alone");
        }
        if (line.needs_username) {
          Send(UsernameCommand("Auth", credentials_.username));
        }
        Send(PasswordCommand("Auth", credentials_.password));
      } else if (line.password_realm == "Private Key") {
        Log("debug", "OpenVPN asks for the " + realm + " password");
        Send(PasswordCommand("Private Key", credentials_.private_key_password));
      } else {
        const std::string message = "OpenVPN asks for " + realm +
                                    " credentials, which the plugin cannot "
                                    "give";
        tracker_.OnErrorLog(message);
        Log("error", message);
      }
      break;
    case PasswordEvent::kVerificationFailed: {
      const std::string message = "Verification Failed: " + realm;
      Log("error", message);
      EmitAll(tracker_.OnManagementState("AUTH_FAILED", message));
      break;
    }
    case PasswordEvent::kAuthToken:
      Log("debug", "OpenVPN received an authentication token");
      break;
    case PasswordEvent::kNone:
    case PasswordEvent::kOther:
      Log("debug", "Management interface: PASSWORD: " + line.text);
      break;
  }
}

void ManagementClient::Subscribe() {
  authenticated_ = true;
  Send("state on");
  Send("bytecount 1");
  Send("log on all");
  if (stop_requested_ && !sigterm_sent_) {
    sigterm_sent_ = true;
    Send("signal SIGTERM");
  }
}

void ManagementClient::Send(const std::string& command, bool log) {
  bool sent = false;
  {
    std::lock_guard<std::mutex> lock(send_mutex_);
    sent = socket_.SendAll(command + "\n");
  }
  if (log) {
    Log("debug", "Management interface: > " + RedactCommand(command) +
                     (sent ? "" : " (not sent)"));
  }
}

void ManagementClient::Log(const std::string& level,
                           const std::string& message) {
  if (callbacks_.on_log) {
    callbacks_.on_log(level, RedactSecrets(message, secrets_));
  }
}

void ManagementClient::EmitAll(const std::vector<std::string>& stages) {
  if (!callbacks_.on_stage) {
    return;
  }
  for (const std::string& stage : stages) {
    callbacks_.on_stage(stage);
  }
}

void ManagementClient::OnExit() {
  std::lock_guard<std::mutex> lock(mutex_);
  // When the plugin closes the client, its callbacks may be going away.
  if (!closing_) {
    EmitAll(tracker_.OnProcessExited());
  }
  status_.connected_on.reset();
  authenticated_ = false;
  exited_ = true;
  exited_cv_.notify_all();
}

}  // namespace openvpn_flutter_windows
