// One `connect` of vpncontrol, from the start request to the end of
// openvpn.exe: it writes the configuration and the management password file
// in the data folder, has openvpn.exe started (by the Interactive Service on
// Windows, see service_launcher.h), drives it through ManagementClient, stops
// it on `disconnect` or at `expire_at` (`signal SIGTERM`, then a forced stop),
// and deletes its files.
//
// Portable C++17: the start and the forced stop go through OpenvpnLauncher,
// so the tests run the whole session against a fake launcher and a fake
// management interface, with clang too.

#ifndef OPENVPN_FLUTTER_WINDOWS_VPN_SESSION_H_
#define OPENVPN_FLUTTER_WINDOWS_VPN_SESSION_H_

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "interactive_service_protocol.h"
#include "management_client.h"
#include "management_password_file.h"

namespace openvpn_flutter_windows {

// PlatformException codes of `connect` besides the service's ones
// (CONTRACT.md, "Error codes").
inline constexpr char kErrorInvalidArgument[] = "invalid_argument";
inline constexpr char kErrorInvalidConfig[] = "invalid_config";

// The arguments of `connect` the plugin uses. `name`, `bypass_packages`,
// `allowed_packages` and `cert_is_required` are ignored, as on Darwin.
struct ConnectRequest {
  // The content of the `.ovpn` file.
  std::string config;
  std::string username;
  std::string password;
  std::string private_key_password;
  // Milliseconds since the epoch; nullopt (or <= 0 in the call) for none.
  std::optional<int64_t> expire_at;
};

// `invalid_config` for an empty configuration (as on Android), and
// `invalid_argument` for an `expire_at` not after |now_ms| (as on Android);
// nullopt when the request can be tried.
std::optional<ServiceError> ValidateConnectRequest(
    const ConnectRequest& request, int64_t now_ms);

// What starting openvpn.exe gave.
struct LaunchResult {
  std::optional<uint32_t> pid;
  std::optional<ServiceError> error;
};

// Starts and, as a last resort, kills openvpn.exe.
class OpenvpnLauncher {
 public:
  // Called once, from any thread, when the launcher learns that openvpn.exe
  // has exited (the Interactive Service's `0x20000000` message), with that
  // message.
  using ExitCallback = std::function<void(const std::string& message)>;

  virtual ~OpenvpnLauncher() = default;

  // Starts openvpn.exe with |data|; blocks until it runs or fails.
  virtual LaunchResult Launch(const StartupData& data,
                              ExitCallback on_exit) = 0;

  // Forcibly stops the process started by Launch. nullopt once it is stopped
  // (or already gone), otherwise why it could not be stopped.
  virtual std::optional<std::string> Terminate() = 0;

  // The process is gone: stop watching it. No callback after it returns.
  virtual void Close() {}

  // Who reports the exit, as the log line about it says.
  virtual const char* exit_reporter() const {
    return "OpenVPN Interactive Service";
  }
};

struct SessionTimings {
  // How long openvpn.exe may take to open its management interface.
  int management_connect_timeout_ms = 15000;
  // After `signal SIGTERM`, how long openvpn.exe may take to exit before it
  // is forcibly stopped.
  int sigterm_grace_ms = 5000;
  // After the forced stop, or after the service reported the exit, how long
  // the management interface may stay open before the session gives up on
  // it. Together with sigterm_grace_ms, `disconnected` comes well within
  // the 10 s the Dart side waits for.
  int exit_grace_ms = 2000;
  // How often the supervisor thread checks the deadlines.
  int poll_ms = 50;
};

class VpnSession {
 public:
  // Stages and log lines go to |callbacks| (the plugin's PostStage and
  // PostLog), from the session's threads.
  VpnSession(std::filesystem::path data_dir,
             std::unique_ptr<OpenvpnLauncher> launcher,
             ManagementCallbacks callbacks, SessionTimings timings = {});
  // Stops openvpn.exe if it still runs (like Disconnect, without sending any
  // stage or log line), then deletes the files.
  ~VpnSession();

  VpnSession(const VpnSession&) = delete;
  VpnSession& operator=(const VpnSession&) = delete;

  // Writes the files, starts openvpn.exe and its management client. Blocks
  // until openvpn.exe runs or fails to start; on failure, the error is also
  // `last_error`, no stage is sent and no file is left. Call once.
  std::optional<ServiceError> Start(const ConnectRequest& request);

  // `disconnect`: asks openvpn.exe to stop. Returns at once; the stages
  // follow, down to `disconnected`. Any thread, any time.
  void Disconnect();

  // Waits until the session is over: openvpn.exe stopped (or never started)
  // and the files deleted.
  bool WaitUntilStopped(int timeout_ms);
  bool stopped() const;

  ManagementStatus status() const;
  std::optional<std::string> last_error() const;

 private:
  void Supervise();
  // Gives up on the management interface: closes it and sends the last
  // stages itself.
  void ForceFinish(std::optional<std::string> error);
  void OnServiceExit(const std::string& message);
  // Take the lock themselves: never call them with it held.
  void Emit(const std::string& stage);
  void Log(const std::string& level, const std::string& message);
  std::optional<ServiceError> Fail(ServiceError error);
  void RemoveStaleFiles();
  void RemoveFiles();
  ManagementClient* client() const;

  const std::filesystem::path data_dir_;
  const std::unique_ptr<OpenvpnLauncher> launcher_;
  const ManagementCallbacks callbacks_;
  const SessionTimings timings_;

  std::filesystem::path config_path_;
  std::optional<ManagementPasswordFile> password_file_;
  std::unique_ptr<ManagementClient> client_;
  std::optional<int64_t> expire_at_;
  std::thread supervisor_;

  // Guards everything below, and the callbacks.
  mutable std::mutex mutex_;
  std::condition_variable changed_;
  std::string stage_ = "disconnected";
  std::optional<std::string> last_error_;
  std::optional<std::string> service_exit_message_;
  bool started_ = false;
  bool disconnect_requested_ = false;
  bool shutting_down_ = false;
  bool stopped_ = false;
};

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_VPN_SESSION_H_
