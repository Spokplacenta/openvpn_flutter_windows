// Translation of OpenVPN management interface states into openvpn_flutter
// stages. Portable C++17 (no Windows header), so that it is also built and
// tested with clang on Linux. See CONTRACT.md, "Management interface states".

#ifndef OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_STATE_H_
#define OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_STATE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openvpn_flutter_windows {

// The `last_error` set when openvpn.exe stops without being asked to, unless
// an error was logged before (same text as on Android).
inline constexpr char kUnexpectedStopError[] =
    "The OpenVPN process stopped unexpectedly";

// Translates the state name of a `>STATE:` line (its second field, such as
// `CONNECTED`) into the raw stage the Dart side expects, like
// `VpnController.mapState` of openvpn_flutter 2.0.2 on Android.
//
// Unlike Android, the name is compared after trimming ASCII white space and
// ignoring the case, and a state this table does not know gives no stage
// (std::nullopt) instead of its lower-case name: the caller keeps the current
// stage, so Windows never sends a stage that Dart reads as `unknown`.
std::optional<std::string> MapManagementState(std::string_view state);

// Follows the stage of one OpenVPN process and decides what to send on the
// `vpnstage` channel, like `VpnController.onState` on Android. Not
// thread-safe: use it from one thread.
//
// Each event returns the stages to send, in order; a stage equal to the
// current one is not repeated.
class StageTracker {
 public:
  // Current raw stage; `disconnected` at rest.
  const std::string& stage() const { return stage_; }

  // Why the last connection failed or stopped, for `last_error`.
  const std::optional<std::string>& last_error() const { return last_error_; }

  // `connect` started a new openvpn.exe: forgets the previous connection.
  void OnConnectRequested();

  // `disconnect` was called. Sends `disconnecting` when a connection is
  // running or starting; does nothing otherwise.
  std::vector<std::string> OnStopRequested();

  // A `>STATE:` line: its state name and its message (the third field, such
  // as `SIGTERM` for EXITING).
  std::vector<std::string> OnManagementState(std::string_view state,
                                             std::string_view message);

  // An error-level log line, which becomes `last_error` as on Android.
  void OnErrorLog(std::string message);

  // openvpn.exe has exited. When nobody asked for it (no `disconnect`, no
  // authentication failure, no SIGTERM or SIGINT exit), sends `error` with
  // `last_error` set, then `disconnected`; otherwise only `disconnected`.
  std::vector<std::string> OnProcessExited();

 private:
  void OnDisconnected(std::vector<std::string>& emitted);
  void Emit(const std::string& stage, std::vector<std::string>& emitted);
  void ResetConnection();

  std::string stage_ = "disconnected";
  std::optional<std::string> last_error_;
  std::string last_exit_reason_;
  bool connection_requested_ = false;
  bool stop_requested_ = false;
  bool auth_failed_ = false;
};

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_STATE_H_
