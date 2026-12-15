// Client of the OpenVPN 2.7 Interactive Service named pipe: starts openvpn.exe
// under the user's account and reads the service's answers. The message
// format and the error translation are in interactive_service_protocol.h.

#ifndef FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_INTERACTIVE_SERVICE_H_
#define FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_INTERACTIVE_SERVICE_H_

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>

#include "interactive_service_protocol.h"

namespace openvpn_flutter_windows {

// What a start request gave: the PID of openvpn.exe, or an error.
struct ServiceStartResult {
  std::optional<uint32_t> pid;
  std::optional<ServiceError> error;
};

// `openvpn_not_installed` or `openvpn_service_unavailable` when this machine
// cannot start openvpn.exe through the service (registry, openvpn.exe and
// service state, read-only), nullopt otherwise.
std::optional<ServiceError> CheckInstalledService();

// One connection to the service's pipe, for one openvpn.exe. Closing it does
// not stop openvpn.exe (RESULTATS.md): stop it through the management
// interface (`signal SIGTERM`).
class InteractiveServiceClient {
 public:
  // |pipe_name|: ServicePipeName() for the real service; tests use their own.
  explicit InteractiveServiceClient(std::wstring pipe_name);
  ~InteractiveServiceClient();

  InteractiveServiceClient(const InteractiveServiceClient&) = delete;
  InteractiveServiceClient& operator=(const InteractiveServiceClient&) =
      delete;

  // Opens the pipe, sends |data| and reads the first answer. Waits at most
  // |timeout_ms| for each step. Call once.
  ServiceStartResult Start(const StartupData& data, DWORD timeout_ms);

  // After a successful Start, waits for the next message of the service: the
  // `0x20000000` exit message when openvpn.exe fails. nullopt when the pipe
  // closes, on timeout, or after Cancel().
  std::optional<ServiceMessage> WaitForMessage(DWORD timeout_ms = INFINITE);

  // Makes a pending or later WaitForMessage return. Any thread.
  void Cancel();

 private:
  // Reads one whole pipe message; nullopt on error, timeout or cancel.
  std::optional<std::vector<uint8_t>> ReadMessage(DWORD timeout_ms);
  bool WriteMessage(const std::vector<uint8_t>& bytes, DWORD timeout_ms);
  // Waits for |overlapped| or the cancel event; cancels the I/O otherwise.
  bool Complete(OVERLAPPED& overlapped, DWORD timeout_ms, DWORD* transferred);

  std::wstring pipe_name_;
  HANDLE pipe_ = INVALID_HANDLE_VALUE;
  HANDLE io_event_ = nullptr;
  HANDLE cancel_event_ = nullptr;
};

}  // namespace openvpn_flutter_windows

#endif  // FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_INTERACTIVE_SERVICE_H_
