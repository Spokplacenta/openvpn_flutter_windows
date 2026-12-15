#include "management_state.h"

#include <utility>

namespace openvpn_flutter_windows {

namespace {

bool IsAsciiSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' ||
         c == '\f';
}

std::string ToUpperAscii(std::string_view text) {
  std::string upper(text);
  for (char& c : upper) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  return upper;
}

std::string_view TrimAscii(std::string_view text) {
  while (!text.empty() && IsAsciiSpace(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && IsAsciiSpace(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

// OpenVPN reports the signal that ended it in the EXITING message; SIGTERM
// and SIGINT mean it was stopped on purpose (by `disconnect`, the service or
// the system).
bool IsSignalExit(std::string_view reason) {
  const std::string upper = ToUpperAscii(reason);
  return upper.find("SIGINT") != std::string::npos ||
         upper.find("SIGTERM") != std::string::npos;
}

struct StateMapping {
  const char* state;
  const char* stage;
};

// VpnController.mapState, openvpn_flutter 2.0.2, without the states that
// only ics-openvpn's user interface reports.
constexpr StateMapping kStateMappings[] = {
    {"CONNECTED", "connected"},
    {"DISCONNECTED", "disconnected"},
    {"NOPROCESS", "disconnected"},
    {"EXITING", "exiting"},
    {"CONNECTING", "connecting"},
    {"WAIT", "wait_connection"},
    {"WAIT_ORBOT", "wait_connection"},
    {"AUTH", "authenticating"},
    {"GET_CONFIG", "get_config"},
    {"ASSIGN_IP", "assign_ip"},
    {"ADD_ROUTES", "add_routes"},
    {"RECONNECTING", "reconnect"},
    {"CONNECTRETRY", "reconnect"},
    {"RESOLVE", "resolve"},
    {"TCP_CONNECT", "tcp_connect"},
    {"UDP_CONNECT", "udp_connect"},
    {"AUTH_PENDING", "auth_pending"},
    {"NEED", "auth_pending"},
    {"USER_INPUT", "auth_pending"},
    {"AUTH_FAILED", "auth_failed"},
};

}  // namespace

std::optional<std::string> MapManagementState(std::string_view state) {
  const std::string name = ToUpperAscii(TrimAscii(state));
  for (const StateMapping& mapping : kStateMappings) {
    if (name == mapping.state) {
      return std::string(mapping.stage);
    }
  }
  return std::nullopt;
}

void StageTracker::OnConnectRequested() {
  ResetConnection();
  last_error_.reset();
  connection_requested_ = true;
}

std::vector<std::string> StageTracker::OnStopRequested() {
  std::vector<std::string> emitted;
  if (!connection_requested_ && stage_ == "disconnected") {
    return emitted;
  }
  stop_requested_ = true;
  Emit("disconnecting", emitted);
  return emitted;
}

std::vector<std::string> StageTracker::OnManagementState(
    std::string_view state, std::string_view message) {
  std::vector<std::string> emitted;
  const std::optional<std::string> mapped = MapManagementState(state);
  if (!mapped) {
    return emitted;
  }
  if (*mapped == "auth_failed") {
    auth_failed_ = true;
    const std::string_view reason = TrimAscii(message);
    last_error_ = reason.empty()
                      ? std::string("Authentication failed")
                      : "Authentication failed: " + std::string(reason);
  } else if (*mapped == "exiting") {
    last_exit_reason_ = std::string(message);
  } else if (*mapped == "disconnected") {
    OnDisconnected(emitted);
    return emitted;
  }
  Emit(*mapped, emitted);
  return emitted;
}

void StageTracker::OnErrorLog(std::string message) {
  last_error_ = std::move(message);
}

std::vector<std::string> StageTracker::OnProcessExited() {
  std::vector<std::string> emitted;
  OnDisconnected(emitted);
  return emitted;
}

void StageTracker::OnDisconnected(std::vector<std::string>& emitted) {
  const bool intended =
      stop_requested_ || auth_failed_ || IsSignalExit(last_exit_reason_);
  const bool failed = connection_requested_ && !intended &&
                      stage_ != "denied" && stage_ != "disconnected";
  if (failed) {
    if (!last_error_) {
      last_error_ = kUnexpectedStopError;
    }
    Emit("error", emitted);
  }
  ResetConnection();
  Emit("disconnected", emitted);
}

void StageTracker::Emit(const std::string& stage,
                        std::vector<std::string>& emitted) {
  if (stage == stage_) {
    return;
  }
  stage_ = stage;
  emitted.push_back(stage);
}

void StageTracker::ResetConnection() {
  connection_requested_ = false;
  stop_requested_ = false;
  auth_failed_ = false;
  last_exit_reason_.clear();
}

}  // namespace openvpn_flutter_windows
