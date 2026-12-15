#include "vpn_session.h"

#include <chrono>
#include <system_error>
#include <utility>
#include <vector>

#include "private_files.h"
#include "tcp_socket.h"

namespace openvpn_flutter_windows {

namespace {

int64_t NowMilliseconds() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// UTF-8, the encoding of the startup message's fields.
std::string Utf8Path(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return std::string(text.begin(), text.end());
}

bool HasPrefixAndSuffix(const std::string& name, const std::string& prefix,
                        const std::string& suffix) {
  return name.size() > prefix.size() + suffix.size() &&
         name.compare(0, prefix.size(), prefix) == 0 &&
         name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// The files a session writes in the data folder.
constexpr char kConfigPrefix[] = "config-";
constexpr char kConfigSuffix[] = ".ovpn";
constexpr char kPasswordPrefix[] = "management-";
constexpr char kPasswordSuffix[] = ".pw";

}  // namespace

std::optional<ServiceError> ValidateConnectRequest(
    const ConnectRequest& request, int64_t now_ms) {
  if (request.config.empty()) {
    return ServiceError{kErrorInvalidConfig,
                        "The OpenVPN configuration is empty"};
  }
  if (request.expire_at && *request.expire_at <= now_ms) {
    // Android's code and message.
    return ServiceError{kErrorInvalidArgument, "expireAt is in the past"};
  }
  return std::nullopt;
}

VpnSession::VpnSession(std::filesystem::path data_dir,
                       std::unique_ptr<OpenvpnLauncher> launcher,
                       ManagementCallbacks callbacks, SessionTimings timings)
    : data_dir_(std::move(data_dir)),
      launcher_(std::move(launcher)),
      callbacks_(std::move(callbacks)),
      timings_(timings) {}

VpnSession::~VpnSession() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // From now on, no stage and no log line: the plugin is going away.
    shutting_down_ = true;
  }
  changed_.notify_all();
  if (supervisor_.joinable()) {
    supervisor_.join();
  } else {
    RemoveFiles();
  }
  if (client_) {
    client_->Close();
  }
}

std::optional<ServiceError> VpnSession::Start(const ConnectRequest& request) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_) {
      return ServiceError{kErrorStartFailed, "The session already started"};
    }
    started_ = true;
  }
  if (std::optional<ServiceError> invalid =
          ValidateConnectRequest(request, NowMilliseconds())) {
    return Fail(std::move(*invalid));
  }
  expire_at_ = request.expire_at;

  if (!CreatePrivateDirectory(data_dir_)) {
    return Fail({kErrorStartFailed,
                 "Cannot create the data folder " + Utf8Path(data_dir_)});
  }
  RemoveStaleFiles();
  config_path_ =
      data_dir_ / (kConfigPrefix + RandomHex(16) + kConfigSuffix);
  if (!WritePrivateFile(config_path_, request.config)) {
    config_path_.clear();
    return Fail({kErrorStartFailed, "Cannot write the configuration in " +
                                        Utf8Path(data_dir_)});
  }
  password_file_ = ManagementPasswordFile::Create(data_dir_);
  if (!password_file_) {
    return Fail({kErrorStartFailed,
                 "Cannot write the management password file in " +
                     Utf8Path(data_dir_)});
  }
  const uint16_t port = PickFreeLoopbackPort();
  if (port == 0) {
    return Fail({kErrorStartFailed,
                 "No free loopback port for the management interface"});
  }

  OpenvpnLaunch launch;
  launch.config_path = Utf8Path(config_path_);
  launch.management_port = port;
  launch.management_password_file = Utf8Path(password_file_->path());
  StartupData data;
  data.working_dir = Utf8Path(data_dir_);
  data.options = BuildOpenvpnOptions(launch);
  Log("debug", "Starting openvpn.exe " + data.options);

  const LaunchResult launched = launcher_->Launch(
      data, [this](const std::string& message) { OnServiceExit(message); });
  if (launched.error || !launched.pid) {
    launcher_->Close();
    return Fail(launched.error.value_or(
        ServiceError{kErrorStartFailed, "openvpn.exe did not start"}));
  }
  Log("info", "openvpn.exe started (PID " + std::to_string(*launched.pid) +
                  ")");
  if (expire_at_) {
    Log("info", "The connection stops at expire_at (" +
                    std::to_string(*expire_at_) + " ms since the epoch)");
  }

  ManagementCallbacks forward;
  forward.on_stage = [this](const std::string& stage) { Emit(stage); };
  forward.on_log = [this](const std::string& level,
                          const std::string& message) { Log(level, message); };
  ManagementCredentials credentials;
  credentials.username = request.username;
  credentials.password = request.password;
  credentials.private_key_password = request.private_key_password;
  auto client = std::make_unique<ManagementClient>(std::move(forward),
                                                   std::move(credentials));
  client->Start(port, password_file_->password(),
                timings_.management_connect_timeout_ms);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    client_ = std::move(client);
  }
  supervisor_ = std::thread([this] { Supervise(); });
  return std::nullopt;
}

void VpnSession::Disconnect() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    disconnect_requested_ = true;
  }
  changed_.notify_all();
}

bool VpnSession::WaitUntilStopped(int timeout_ms) {
  std::unique_lock<std::mutex> lock(mutex_);
  return changed_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                           [this] { return stopped_; });
}

bool VpnSession::stopped() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stopped_;
}

ManagementStatus VpnSession::status() const {
  ManagementClient* const current = client();
  return current != nullptr ? current->status() : ManagementStatus();
}

std::optional<std::string> VpnSession::last_error() const {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (last_error_) {
      return last_error_;
    }
  }
  ManagementClient* const current = client();
  return current != nullptr ? current->last_error() : std::nullopt;
}

ManagementClient* VpnSession::client() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return client_.get();
}

void VpnSession::Supervise() {
  using Clock = std::chrono::steady_clock;
  const auto elapsed_ms = [](Clock::time_point since) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               Clock::now() - since)
        .count();
  };
  bool stop_sent = false;
  bool terminate_tried = false;
  Clock::time_point stop_at;
  Clock::time_point terminate_at;
  std::optional<Clock::time_point> exit_seen_at;

  for (;;) {
    bool disconnect = false;
    bool shutdown = false;
    std::optional<std::string> exit_message;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      changed_.wait_for(lock, std::chrono::milliseconds(timings_.poll_ms),
                        [&] {
                          return !stop_sent &&
                                 (disconnect_requested_ || shutting_down_);
                        });
      disconnect = disconnect_requested_;
      shutdown = shutting_down_;
      exit_message = service_exit_message_;
    }
    // Never with the lock held: the client calls back into Emit and Log.
    if (client_->WaitForExit(0)) {
      break;
    }

    const bool expired = expire_at_ && NowMilliseconds() >= *expire_at_;
    if (!stop_sent && (disconnect || shutdown || expired)) {
      if (expired && !disconnect && !shutdown) {
        Log("info", "expire_at reached: disconnecting");
      }
      stop_sent = true;
      stop_at = Clock::now();
      client_->Disconnect();
      continue;
    }
    if (exit_message && !exit_seen_at) {
      exit_seen_at = Clock::now();
    }

    if (stop_sent && !terminate_tried &&
        elapsed_ms(stop_at) >= timings_.sigterm_grace_ms) {
      terminate_tried = true;
      terminate_at = Clock::now();
      Log("warning", "openvpn.exe did not exit within " +
                         std::to_string(timings_.sigterm_grace_ms) +
                         " ms of SIGTERM: stopping it");
      if (std::optional<std::string> reason = launcher_->Terminate()) {
        const std::string error =
            "openvpn.exe did not exit after SIGTERM and could not be "
            "stopped: " +
            *reason;
        Log("error", error);
        ForceFinish(error);
        break;
      }
      continue;
    }
    if (terminate_tried && elapsed_ms(terminate_at) >= timings_.exit_grace_ms) {
      // Stopped, but the interface was not seen closing.
      ForceFinish(std::nullopt);
      break;
    }
    if (exit_seen_at && elapsed_ms(*exit_seen_at) >= timings_.exit_grace_ms) {
      // openvpn.exe exited before its management interface could be used.
      std::optional<std::string> error;
      if (!stop_sent) {
        error = client_->last_error().value_or(*exit_message);
      }
      ForceFinish(std::move(error));
      break;
    }
  }

  launcher_->Close();
  RemoveFiles();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopped_ = true;
  }
  changed_.notify_all();
}

void VpnSession::ForceFinish(std::optional<std::string> error) {
  // No callback from the client after this.
  client_->Close();
  std::lock_guard<std::mutex> lock(mutex_);
  if (shutting_down_) {
    return;
  }
  std::vector<std::string> stages;
  if (error) {
    last_error_ = std::move(error);
    stages.push_back("error");
  }
  stages.push_back("disconnected");
  for (const std::string& stage : stages) {
    if (stage != stage_) {
      stage_ = stage;
      if (callbacks_.on_stage) {
        callbacks_.on_stage(stage);
      }
    }
  }
}

void VpnSession::OnServiceExit(const std::string& message) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    service_exit_message_ = message;
  }
  Log("warning", std::string(launcher_->exit_reporter()) + ": " + message);
  changed_.notify_all();
}

void VpnSession::Emit(const std::string& stage) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (shutting_down_) {
    return;
  }
  stage_ = stage;
  if (callbacks_.on_stage) {
    callbacks_.on_stage(stage);
  }
}

void VpnSession::Log(const std::string& level, const std::string& message) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (shutting_down_ || !callbacks_.on_log) {
    return;
  }
  callbacks_.on_log(level, message);
}

std::optional<ServiceError> VpnSession::Fail(ServiceError error) {
  RemoveFiles();
  Log("error", error.message);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    last_error_ = error.message;
    stopped_ = true;
  }
  changed_.notify_all();
  return error;
}

void VpnSession::RemoveStaleFiles() {
  // Left by a session that could not clean up (the app was killed). The
  // configuration may hold keys.
  std::error_code error;
  int removed = 0;
  for (std::filesystem::directory_iterator it(data_dir_, error), end;
       !error && it != end; it.increment(error)) {
    const std::string name = Utf8Path(it->path().filename());
    if (HasPrefixAndSuffix(name, kConfigPrefix, kConfigSuffix) ||
        HasPrefixAndSuffix(name, kPasswordPrefix, kPasswordSuffix)) {
      std::error_code ignored;
      if (std::filesystem::remove(it->path(), ignored)) {
        ++removed;
      }
    }
  }
  if (removed > 0) {
    Log("debug", "Removed " + std::to_string(removed) +
                     " file(s) left by a previous connection");
  }
}

void VpnSession::RemoveFiles() {
  if (!config_path_.empty()) {
    std::error_code ignored;
    std::filesystem::remove(config_path_, ignored);
    config_path_.clear();
  }
  if (password_file_) {
    password_file_->Remove();
    password_file_.reset();
  }
}

}  // namespace openvpn_flutter_windows
