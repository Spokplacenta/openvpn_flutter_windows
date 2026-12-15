// Client of the management interface of one openvpn.exe, started with
// `--management 127.0.0.1 <port> <password file> --management-hold
// --management-query-passwords` (see interactive_service_protocol.h). A
// reader thread authenticates, subscribes to states, byte counts and logs,
// releases the hold, answers the credential requests, and turns what it reads
// into `vpnstage` stages (through StageTracker) and `vpnlog` lines.
//
// Portable C++17 over tcp_socket.h: the same code runs on Windows and in the
// clang job, against a fake server in the tests.

#ifndef OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_CLIENT_H_
#define OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_CLIENT_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "management_protocol.h"
#include "management_state.h"
#include "tcp_socket.h"

namespace openvpn_flutter_windows {

struct ManagementCredentials {
  // `username "Auth"` and `password "Auth"`, on `>PASSWORD:Need 'Auth'`.
  std::string username;
  std::string password;
  // `password "Private Key"`, on `>PASSWORD:Need 'Private Key'`.
  std::string private_key_password;
};

// Called on the reader thread (or the thread calling Disconnect), in order,
// under the client's lock: they must not call back into the client. The
// plugin's PostStage and PostLog fit.
struct ManagementCallbacks {
  std::function<void(const std::string& stage)> on_stage;
  std::function<void(const std::string& level, const std::string& message)>
      on_log;
};

// `status` of vpncontrol.
struct ManagementStatus {
  // Milliseconds since the epoch, when the connection last entered
  // `connected`; nullopt when not connected.
  std::optional<int64_t> connected_on;
  uint64_t byte_in = 0;
  uint64_t byte_out = 0;
};

class ManagementClient {
 public:
  ManagementClient(ManagementCallbacks callbacks,
                   ManagementCredentials credentials);
  // Stops the reader (Close()).
  ~ManagementClient();

  ManagementClient(const ManagementClient&) = delete;
  ManagementClient& operator=(const ManagementClient&) = delete;

  // Starts the reader thread, which connects to 127.0.0.1:|port| and retries
  // for |connect_timeout_ms| while openvpn.exe opens the interface. An empty
  // |management_password| means the interface has none. Sends `connecting`.
  // Call once.
  void Start(uint16_t port, std::string management_password,
             int connect_timeout_ms);

  // `disconnect`: sends `disconnecting`, then `signal SIGTERM` (as soon as the
  // interface is reached, if it is not yet). The stages that follow come from
  // openvpn.exe, and `disconnected` when it closes the interface.
  void Disconnect();

  // Waits until the interface is closed (openvpn.exe has exited, or the
  // connection failed): true when it is.
  bool WaitForExit(int timeout_ms);

  // Stops the reader thread without stopping openvpn.exe. Idempotent.
  void Close();

  ManagementStatus status() const;
  std::string stage() const;
  std::optional<std::string> last_error() const;

 private:
  void Run(uint16_t port, int connect_timeout_ms);
  void HandleLine(const std::string& raw);
  void HandleState(const ManagementLine& line);
  void HandlePassword(const ManagementLine& line);
  void Subscribe();
  // Sends a command; it is logged with its secrets hidden.
  void Send(const std::string& command, bool log = true);
  void Log(const std::string& level, const std::string& message);
  void EmitAll(const std::vector<std::string>& stages);
  void OnExit();

  const ManagementCallbacks callbacks_;
  const ManagementCredentials credentials_;
  std::string management_password_;
  std::vector<std::string> secrets_;

  // Guards everything below, and the callbacks.
  mutable std::mutex mutex_;
  std::condition_variable exited_cv_;
  StageTracker tracker_;
  ManagementStatus status_;
  bool authenticated_ = false;
  bool stop_requested_ = false;
  bool sigterm_sent_ = false;
  bool exited_ = false;

  std::mutex send_mutex_;
  TcpSocket socket_;
  std::atomic<bool> closing_{false};
  std::thread reader_;
};

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_CLIENT_H_
