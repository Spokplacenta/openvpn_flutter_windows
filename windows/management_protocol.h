// Lines of the OpenVPN 2.x management interface (doc/management-notes.txt)
// and the commands the plugin sends on it. Portable C++17 (no Windows
// header), so that it is also built and tested with clang on Linux.

#ifndef OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_PROTOCOL_H_
#define OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_PROTOCOL_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace openvpn_flutter_windows {

// The prompt of a management interface protected by a password file. OpenVPN
// writes it without a line end and waits for the password.
inline constexpr char kManagementPasswordPrompt[] = "ENTER PASSWORD:";

// What replaces a secret in the log.
inline constexpr char kRedacted[] = "***";

enum class ManagementLineType {
  kState,           // >STATE:
  kLog,             // >LOG: (or a history line of `log on all`)
  kByteCount,       // >BYTECOUNT:
  kPassword,        // >PASSWORD:
  kHold,            // >HOLD:
  kInfo,            // >INFO:
  kFatal,           // >FATAL:
  kSuccess,         // SUCCESS:
  kError,           // ERROR:
  kPasswordPrompt,  // ENTER PASSWORD:
  kEnd,             // END, after a multi-line answer
  kOther,           // other notifications (>NEED-OK:, >ECHO:…) and text
};

enum class PasswordEvent {
  kNone,
  // `Need 'Auth' username/password`, `Need 'Private Key' password`…
  kNeed,
  // `Verification Failed: 'Auth'`: the server or the key refused it.
  kVerificationFailed,
  // `Auth-Token:<token>`: a secret, never logged.
  kAuthToken,
  kOther,
};

struct ManagementLine {
  ManagementLineType type = ManagementLineType::kOther;
  // The text after the prefix (`>INFO:`, `SUCCESS: `…), or the whole line.
  std::string text;

  // >STATE:<time>,<state>,<message>,<local IP>,<remote IP>,…
  // >LOG:<time>,<flags>,<message>
  int64_t time = 0;
  std::string state;
  std::string message;
  std::string local_ip;
  std::string remote_ip;
  std::string log_flags;

  // >BYTECOUNT:<in>,<out>
  uint64_t bytes_in = 0;
  uint64_t bytes_out = 0;

  // >PASSWORD:
  PasswordEvent password_event = PasswordEvent::kNone;
  // The quoted type: `Auth`, `Private Key`, `HTTP Proxy`…
  std::string password_realm;
  // `username/password` rather than `password` alone.
  bool needs_username = false;
};

// Parses one line, without its line end.
ManagementLine ParseManagementLine(std::string_view line);

// Splits the byte stream of the management interface into lines (CR LF or
// LF), and also returns the password prompt, which has no line end.
class ManagementLineSplitter {
 public:
  std::vector<std::string> Feed(std::string_view data);

 private:
  std::string buffer_;
};

// The `vpnlog` level of a `>LOG:` flags field: `F` (fatal) and `N` (non-fatal
// error) give `error`, `W` gives `warning`, `D` gives `debug`, and `I` or
// anything else gives `info`. The most severe flag wins.
std::string LogLevelFromFlags(std::string_view flags);

// Quotes a command argument: `"…"`, with `\` and `"` escaped.
std::string QuoteManagementArgument(std::string_view argument);

// `username "Auth" "<value>"`, `password "Private Key" "<value>"`…
std::string UsernameCommand(std::string_view realm, std::string_view value);
std::string PasswordCommand(std::string_view realm, std::string_view value);

// A command as it may be logged: the value of `username` and `password` is
// replaced by kRedacted.
std::string RedactCommand(std::string_view command);

// Replaces every occurrence of a non-empty secret of |secrets| in |text| with
// kRedacted, and the token of an `Auth-Token:` line.
std::string RedactSecrets(std::string text,
                          const std::vector<std::string>& secrets);

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_PROTOCOL_H_
