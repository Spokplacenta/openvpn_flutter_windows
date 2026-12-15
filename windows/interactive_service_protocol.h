// Messages exchanged with the OpenVPN 2.7 Interactive Service over its named
// pipe (openvpnserv interactive.c), and the error codes the plugin reports for
// them. Portable C++17 (no Windows header), so that it is also built and
// tested with clang on Linux; the pipe itself is in interactive_service.cpp.
// See tool/risk1/ANALYSE.md and RESULTATS.md, and CONTRACT.md, "Error codes".

#ifndef OPENVPN_FLUTTER_WINDOWS_INTERACTIVE_SERVICE_PROTOCOL_H_
#define OPENVPN_FLUTTER_WINDOWS_INTERACTIVE_SERVICE_PROTOCOL_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openvpn_flutter_windows {

// The service's limit on the whole startup message, in UTF-16 code units,
// terminating NULs included (interactive.c, GetStartupData).
inline constexpr size_t kMaxStartupDataChars = 4096;

// Error codes of the service's answers (openvpnserv service.h).
inline constexpr uint32_t kServiceErrorOpenvpnStartup = 0x20000000;
inline constexpr uint32_t kServiceErrorStartupData = 0x20000001;

// PlatformException codes (CONTRACT.md, "Error codes").
inline constexpr char kErrorNotInstalled[] = "openvpn_not_installed";
inline constexpr char kErrorServiceUnavailable[] =
    "openvpn_service_unavailable";
inline constexpr char kErrorNotAuthorized[] = "openvpn_not_authorized";
inline constexpr char kErrorStartFailed[] = "start_failed";

// The service's pipe, `\\.\pipe\openvpn\service`. OpenVPN installs a second
// service instance only on request; its pipe carries the instance name
// (`\\.\pipe\openvpn<instance>\service`, service
// `OpenVPNServiceInteractive<instance>`). Empty |instance|: the default one.
std::u16string ServicePipeName(std::u16string_view instance = {});

// UTF-8 <-> UTF-16 without any platform API. Invalid input gives nullopt.
std::optional<std::u16string> Utf16FromUtf8(std::string_view text);
std::optional<std::string> Utf8FromUtf16(std::u16string_view text);

// Quotes one argument so that the C runtime of openvpn.exe (and
// CommandLineToArgvW, which the service uses to check the options) reads it
// back unchanged.
std::string QuoteWindowsArgument(std::string_view argument);

// The options the plugin passes to openvpn.exe. Every option is in the
// service's whitelist (ANALYSE.md, § 2), so that a user the service does not
// fully trust can still use a configuration under `config_dir`.
struct OpenvpnLaunch {
  std::string config_path;
  uint16_t management_port = 0;
  std::string management_password_file;
};

// `--config "<path>" --management 127.0.0.1 <port> "<file>" --management-hold
// --management-query-passwords`.
std::string BuildOpenvpnOptions(const OpenvpnLaunch& launch);

// The startup message: working directory, options and standard input, each
// terminated by a NUL, in UTF-16 little-endian.
struct StartupData {
  std::string working_dir;
  std::string options;
  // Always empty for the plugin: `--config stdin` cannot work (RESULTATS.md).
  std::string std_input;
};

// The bytes to write on the pipe, or nullopt when a field is not valid UTF-8
// or the message is longer than kMaxStartupDataChars.
std::optional<std::vector<uint8_t>> EncodeStartupData(const StartupData& data);

// One answer of the service: three lines (interactive.c, ReturnProcessId and
// ReturnError).
//   success: `0x00000000` / `0x<pid>` / `Process ID`
//   error:   `0x<code>`   / <context or validation message> / <system text>
// After a successful start, a second message `0x20000000` / `OpenVPN exited
// with error: exit code = N` comes when openvpn.exe fails.
struct ServiceMessage {
  uint32_t code = 0;
  // The PID in hexadecimal on success; the useful message on error.
  std::string line2;
  // `Process ID`, or the system text (`(null)` in the refusals seen).
  std::string line3;
};

// Parses one message as read from the pipe (UTF-16LE bytes, with or without a
// terminating NUL). nullopt when the first line is not a hexadecimal code.
std::optional<ServiceMessage> ParseServiceMessage(const uint8_t* bytes,
                                                  size_t size);
std::optional<ServiceMessage> ParseServiceMessage(std::u16string_view text);

// The PID of a success answer.
std::optional<uint32_t> ProcessIdOf(const ServiceMessage& message);

// A failure translated for Dart: a PlatformException code and its message.
struct ServiceError {
  std::string code;
  std::string message;
};

// The error of an answer with a non-zero code: `openvpn_not_authorized` for a
// refused configuration or option (0x20000001), `start_failed` otherwise. The
// message is the second line, the only useful one (RESULTATS.md).
ServiceError ErrorFromServiceMessage(const ServiceMessage& message);

// What is known about the machine before opening the pipe
// (openvpn_installation.h).
struct ServicePrerequisites {
  bool openvpn_installed = false;
  bool service_installed = false;
  bool service_running = false;
};

// `openvpn_not_installed` or `openvpn_service_unavailable`, or nullopt when
// the pipe can be tried.
std::optional<ServiceError> CheckServicePrerequisites(
    const ServicePrerequisites& prerequisites);

// Win32 error codes the pipe client can meet, as plain numbers.
inline constexpr uint32_t kWin32FileNotFound = 2;
inline constexpr uint32_t kWin32AccessDenied = 5;
inline constexpr uint32_t kWin32SemTimeout = 121;
inline constexpr uint32_t kWin32PipeBusy = 231;

// The error for a pipe that cannot be opened (GetLastError() of CreateFileW
// or WaitNamedPipeW): `openvpn_service_unavailable` when the pipe does not
// exist or stays busy, `start_failed` otherwise.
ServiceError ErrorFromPipeOpenFailure(uint32_t win32_error);

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_INTERACTIVE_SERVICE_PROTOCOL_H_
