#include "management_protocol.h"

#include <charconv>

namespace openvpn_flutter_windows {

namespace {

bool StartsWith(std::string_view text, std::string_view prefix) {
  return text.substr(0, prefix.size()) == prefix;
}

std::string_view TrimLeadingSpaces(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  return text;
}

// The next comma-separated field of |rest|, removed from it.
std::string_view NextField(std::string_view& rest) {
  const size_t comma = rest.find(',');
  std::string_view field = rest.substr(0, comma);
  rest = comma == std::string_view::npos ? std::string_view()
                                         : rest.substr(comma + 1);
  return field;
}

template <typename Integer>
Integer ParseInteger(std::string_view text) {
  Integer value = 0;
  std::from_chars(text.data(), text.data() + text.size(), value);
  return value;
}

// `'Auth' username/password` -> `Auth`, and what follows the closing quote.
std::string_view QuotedRealm(std::string_view text, std::string_view* after) {
  if (text.empty() || text.front() != '\'') {
    *after = text;
    return {};
  }
  const size_t end = text.find('\'', 1);
  if (end == std::string_view::npos) {
    *after = {};
    return text.substr(1);
  }
  *after = text.substr(end + 1);
  return text.substr(1, end - 1);
}

void ParsePassword(std::string_view rest, ManagementLine& line) {
  static constexpr std::string_view kNeed = "Need ";
  static constexpr std::string_view kFailed = "Verification Failed: ";
  static constexpr std::string_view kToken = "Auth-Token:";
  std::string_view after;
  if (StartsWith(rest, kNeed)) {
    line.password_event = PasswordEvent::kNeed;
    line.password_realm = std::string(QuotedRealm(rest.substr(kNeed.size()),
                                                  &after));
    line.needs_username =
        StartsWith(TrimLeadingSpaces(after), "username/password");
  } else if (StartsWith(rest, kFailed)) {
    line.password_event = PasswordEvent::kVerificationFailed;
    line.password_realm =
        std::string(QuotedRealm(rest.substr(kFailed.size()), &after));
  } else if (StartsWith(rest, kToken)) {
    line.password_event = PasswordEvent::kAuthToken;
  } else {
    line.password_event = PasswordEvent::kOther;
  }
}

// `1729936805,I,message`: a line of the log history.
bool LooksLikeHistoryLog(std::string_view line) {
  size_t i = 0;
  while (i < line.size() && line[i] >= '0' && line[i] <= '9') {
    ++i;
  }
  if (i == 0 || i >= line.size() || line[i] != ',') {
    return false;
  }
  ++i;
  while (i < line.size() && line[i] >= 'A' && line[i] <= 'Z') {
    ++i;
  }
  return i < line.size() && line[i] == ',';
}

void ParseLog(std::string_view rest, ManagementLine& line) {
  line.type = ManagementLineType::kLog;
  line.time = ParseInteger<int64_t>(NextField(rest));
  line.log_flags = std::string(NextField(rest));
  line.message = std::string(rest);
  line.text = line.message;
}

void ReplaceAll(std::string& text, std::string_view from,
                std::string_view to) {
  if (from.empty()) {
    return;
  }
  size_t position = 0;
  while ((position = text.find(from, position)) != std::string::npos) {
    text.replace(position, from.size(), to);
    position += to.size();
  }
}

}  // namespace

ManagementLine ParseManagementLine(std::string_view raw) {
  while (!raw.empty() && (raw.back() == '\r' || raw.back() == '\n')) {
    raw.remove_suffix(1);
  }
  ManagementLine line;
  line.text = std::string(raw);

  struct Prefix {
    std::string_view prefix;
    ManagementLineType type;
  };
  static constexpr Prefix kSimple[] = {
      {">HOLD:", ManagementLineType::kHold},
      {">INFO:", ManagementLineType::kInfo},
      {">FATAL:", ManagementLineType::kFatal},
      {"SUCCESS:", ManagementLineType::kSuccess},
      {"ERROR:", ManagementLineType::kError},
  };

  if (raw == kManagementPasswordPrompt) {
    line.type = ManagementLineType::kPasswordPrompt;
  } else if (raw == "END") {
    line.type = ManagementLineType::kEnd;
  } else if (StartsWith(raw, ">STATE:")) {
    std::string_view rest = raw.substr(7);
    line.type = ManagementLineType::kState;
    line.text = std::string(rest);
    line.time = ParseInteger<int64_t>(NextField(rest));
    line.state = std::string(NextField(rest));
    line.message = std::string(NextField(rest));
    line.local_ip = std::string(NextField(rest));
    line.remote_ip = std::string(NextField(rest));
  } else if (StartsWith(raw, ">LOG:")) {
    ParseLog(raw.substr(5), line);
  } else if (StartsWith(raw, ">BYTECOUNT:")) {
    std::string_view rest = raw.substr(11);
    line.type = ManagementLineType::kByteCount;
    line.text = std::string(rest);
    line.bytes_in = ParseInteger<uint64_t>(NextField(rest));
    line.bytes_out = ParseInteger<uint64_t>(NextField(rest));
  } else if (StartsWith(raw, ">PASSWORD:")) {
    line.type = ManagementLineType::kPassword;
    line.text = std::string(raw.substr(10));
    ParsePassword(raw.substr(10), line);
  } else if (LooksLikeHistoryLog(raw)) {
    ParseLog(raw, line);
  } else {
    for (const Prefix& simple : kSimple) {
      if (StartsWith(raw, simple.prefix)) {
        line.type = simple.type;
        line.text =
            std::string(TrimLeadingSpaces(raw.substr(simple.prefix.size())));
        break;
      }
    }
  }
  return line;
}

std::vector<std::string> ManagementLineSplitter::Feed(std::string_view data) {
  static constexpr std::string_view kPrompt = kManagementPasswordPrompt;
  buffer_.append(data);
  std::vector<std::string> lines;
  size_t start = 0;
  for (;;) {
    // The prompt has no line end; OpenVPN waits for the password after it.
    if (std::string_view(buffer_).substr(start, kPrompt.size()) == kPrompt) {
      lines.emplace_back(kPrompt);
      start += kPrompt.size();
      continue;
    }
    const size_t end = buffer_.find('\n', start);
    if (end == std::string::npos) {
      break;
    }
    size_t length = end - start;
    if (length > 0 && buffer_[end - 1] == '\r') {
      --length;
    }
    lines.push_back(buffer_.substr(start, length));
    start = end + 1;
  }
  buffer_.erase(0, start);
  return lines;
}

std::string LogLevelFromFlags(std::string_view flags) {
  if (flags.find('F') != std::string_view::npos ||
      flags.find('N') != std::string_view::npos) {
    return "error";
  }
  if (flags.find('W') != std::string_view::npos) {
    return "warning";
  }
  if (flags.find('I') == std::string_view::npos &&
      flags.find('D') != std::string_view::npos) {
    return "debug";
  }
  return "info";
}

std::string QuoteManagementArgument(std::string_view argument) {
  std::string quoted = "\"";
  for (const char c : argument) {
    if (c == '\\' || c == '"') {
      quoted.push_back('\\');
    }
    quoted.push_back(c);
  }
  quoted.push_back('"');
  return quoted;
}

std::string UsernameCommand(std::string_view realm, std::string_view value) {
  return "username " + QuoteManagementArgument(realm) + " " +
         QuoteManagementArgument(value);
}

std::string PasswordCommand(std::string_view realm, std::string_view value) {
  return "password " + QuoteManagementArgument(realm) + " " +
         QuoteManagementArgument(value);
}

std::string RedactCommand(std::string_view command) {
  std::string_view keyword;
  for (const std::string_view candidate : {"username", "password"}) {
    if (StartsWith(command, candidate) &&
        (command.size() == candidate.size() ||
         command[candidate.size()] == ' ')) {
      keyword = candidate;
    }
  }
  if (keyword.empty()) {
    return std::string(command);
  }
  // Keep the realm, the first argument, and hide the rest.
  std::string_view rest = TrimLeadingSpaces(command.substr(keyword.size()));
  size_t end = 0;
  if (!rest.empty() && rest.front() == '"') {
    end = 1;
    while (end < rest.size() && rest[end] != '"') {
      end += rest[end] == '\\' ? 2 : 1;
    }
    end = end < rest.size() ? end + 1 : rest.size();
  } else {
    end = rest.find(' ');
    end = end == std::string_view::npos ? rest.size() : end;
  }
  return std::string(keyword) + " " + std::string(rest.substr(0, end)) + " " +
         kRedacted;
}

std::string RedactSecrets(std::string text,
                          const std::vector<std::string>& secrets) {
  for (const std::string& secret : secrets) {
    if (secret.empty()) {
      continue;
    }
    ReplaceAll(text, secret, kRedacted);
    // As it appears inside a quoted command argument.
    const std::string quoted = QuoteManagementArgument(secret);
    ReplaceAll(text, std::string_view(quoted).substr(1, quoted.size() - 2),
               kRedacted);
  }
  static constexpr std::string_view kToken = "Auth-Token:";
  const size_t token = text.find(kToken);
  if (token != std::string::npos) {
    text.replace(token + kToken.size(), std::string::npos, kRedacted);
  }
  return text;
}

}  // namespace openvpn_flutter_windows
