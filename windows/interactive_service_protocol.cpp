#include "interactive_service_protocol.h"

namespace openvpn_flutter_windows {

namespace {

bool IsSpace(char16_t c) {
  return c == u' ' || c == u'\t' || c == u'\r' || c == u'\n' || c == u'\0';
}

std::u16string_view Trim(std::u16string_view text) {
  while (!text.empty() && IsSpace(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && IsSpace(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

// `0x1a2b` (or `1a2b`) as a 32-bit number.
std::optional<uint32_t> ParseHex(std::u16string_view text) {
  text = Trim(text);
  if (text.size() > 2 && text[0] == u'0' && (text[1] == u'x' || text[1] == u'X')) {
    text.remove_prefix(2);
  }
  if (text.empty() || text.size() > 8) {
    return std::nullopt;
  }
  uint32_t value = 0;
  for (const char16_t c : text) {
    uint32_t digit = 0;
    if (c >= u'0' && c <= u'9') {
      digit = static_cast<uint32_t>(c - u'0');
    } else if (c >= u'a' && c <= u'f') {
      digit = static_cast<uint32_t>(c - u'a' + 10);
    } else if (c >= u'A' && c <= u'F') {
      digit = static_cast<uint32_t>(c - u'A' + 10);
    } else {
      return std::nullopt;
    }
    value = (value << 4) | digit;
  }
  return value;
}

std::string Utf8OrReplacement(std::u16string_view text) {
  std::optional<std::string> utf8 = Utf8FromUtf16(text);
  if (utf8) {
    return *utf8;
  }
  // Lone surrogates: keep the ASCII part rather than nothing.
  std::string ascii;
  for (const char16_t c : text) {
    ascii.push_back(c < 0x80 ? static_cast<char>(c) : '?');
  }
  return ascii;
}

}  // namespace

std::u16string ServicePipeName(std::u16string_view instance) {
  std::u16string name = u"\\\\.\\pipe\\openvpn";
  name.append(instance);
  name.append(u"\\service");
  return name;
}

std::optional<std::u16string> Utf16FromUtf8(std::string_view text) {
  std::u16string result;
  result.reserve(text.size());
  size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<unsigned char>(text[i]);
    uint32_t code_point = 0;
    size_t length = 0;
    if (lead < 0x80) {
      code_point = lead;
      length = 1;
    } else if ((lead & 0xE0) == 0xC0) {
      code_point = lead & 0x1Fu;
      length = 2;
    } else if ((lead & 0xF0) == 0xE0) {
      code_point = lead & 0x0Fu;
      length = 3;
    } else if ((lead & 0xF8) == 0xF0) {
      code_point = lead & 0x07u;
      length = 4;
    } else {
      return std::nullopt;
    }
    if (i + length > text.size()) {
      return std::nullopt;
    }
    for (size_t k = 1; k < length; ++k) {
      const auto next = static_cast<unsigned char>(text[i + k]);
      if ((next & 0xC0) != 0x80) {
        return std::nullopt;
      }
      code_point = (code_point << 6) | (next & 0x3Fu);
    }
    // Overlong forms, surrogates and values beyond Unicode are invalid.
    static constexpr uint32_t kMinimum[] = {0, 0, 0x80, 0x800, 0x10000};
    if (code_point < kMinimum[length] || code_point > 0x10FFFF ||
        (code_point >= 0xD800 && code_point <= 0xDFFF)) {
      return std::nullopt;
    }
    if (code_point >= 0x10000) {
      code_point -= 0x10000;
      result.push_back(static_cast<char16_t>(0xD800 + (code_point >> 10)));
      result.push_back(static_cast<char16_t>(0xDC00 + (code_point & 0x3FF)));
    } else {
      result.push_back(static_cast<char16_t>(code_point));
    }
    i += length;
  }
  return result;
}

std::optional<std::string> Utf8FromUtf16(std::u16string_view text) {
  std::string result;
  result.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    uint32_t code_point = text[i];
    if (code_point >= 0xD800 && code_point <= 0xDBFF) {
      if (i + 1 >= text.size() || text[i + 1] < 0xDC00 ||
          text[i + 1] > 0xDFFF) {
        return std::nullopt;
      }
      code_point = 0x10000 + ((code_point - 0xD800) << 10) +
                   (static_cast<uint32_t>(text[i + 1]) - 0xDC00);
      ++i;
    } else if (code_point >= 0xDC00 && code_point <= 0xDFFF) {
      return std::nullopt;
    }
    if (code_point < 0x80) {
      result.push_back(static_cast<char>(code_point));
    } else if (code_point < 0x800) {
      result.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
      result.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else if (code_point < 0x10000) {
      result.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
      result.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
      result.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else {
      result.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
      result.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
      result.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
      result.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
  }
  return result;
}

std::string QuoteWindowsArgument(std::string_view argument) {
  if (!argument.empty() &&
      argument.find_first_of(" \t\n\v\"") == std::string_view::npos) {
    return std::string(argument);
  }
  // Backslashes are literal, except in front of a quote, where each one must
  // be doubled (and the quote itself escaped), including the closing quote.
  std::string quoted = "\"";
  size_t backslashes = 0;
  for (const char c : argument) {
    if (c == '\\') {
      ++backslashes;
      continue;
    }
    if (c == '"') {
      quoted.append(backslashes * 2 + 1, '\\');
    } else {
      quoted.append(backslashes, '\\');
    }
    backslashes = 0;
    quoted.push_back(c);
  }
  quoted.append(backslashes * 2, '\\');
  quoted.push_back('"');
  return quoted;
}

std::string BuildOpenvpnOptions(const OpenvpnLaunch& launch) {
  return "--config " + QuoteWindowsArgument(launch.config_path) +
         " --management 127.0.0.1 " + std::to_string(launch.management_port) +
         " " + QuoteWindowsArgument(launch.management_password_file) +
         " --management-hold --management-query-passwords";
}

std::optional<std::vector<uint8_t>> EncodeStartupData(const StartupData& data) {
  std::u16string message;
  for (const std::string* field :
       {&data.working_dir, &data.options, &data.std_input}) {
    const std::optional<std::u16string> wide = Utf16FromUtf8(*field);
    if (!wide || wide->find(u'\0') != std::u16string::npos) {
      return std::nullopt;
    }
    message.append(*wide);
    message.push_back(u'\0');
  }
  if (message.size() > kMaxStartupDataChars) {
    return std::nullopt;
  }
  std::vector<uint8_t> bytes;
  bytes.reserve(message.size() * 2);
  for (const char16_t c : message) {
    bytes.push_back(static_cast<uint8_t>(c & 0xFF));
    bytes.push_back(static_cast<uint8_t>(c >> 8));
  }
  return bytes;
}

std::optional<ServiceMessage> ParseServiceMessage(const uint8_t* bytes,
                                                  size_t size) {
  std::u16string text;
  text.reserve(size / 2);
  for (size_t i = 0; i + 1 < size; i += 2) {
    text.push_back(static_cast<char16_t>(bytes[i] | (bytes[i + 1] << 8)));
  }
  return ParseServiceMessage(text);
}

std::optional<ServiceMessage> ParseServiceMessage(std::u16string_view text) {
  // Stop at the first NUL, if the writer included one.
  const size_t nul = text.find(u'\0');
  if (nul != std::u16string_view::npos) {
    text = text.substr(0, nul);
  }
  std::u16string_view lines[3];
  for (size_t index = 0; index < 2; ++index) {
    const size_t end = text.find(u'\n');
    if (end == std::u16string_view::npos) {
      lines[index] = text;
      text = {};
      break;
    }
    lines[index] = text.substr(0, end);
    text.remove_prefix(end + 1);
  }
  // The system text may span several lines; keep all of it.
  lines[2] = text;

  const std::optional<uint32_t> code = ParseHex(lines[0]);
  if (!code) {
    return std::nullopt;
  }
  ServiceMessage message;
  message.code = *code;
  message.line2 = Utf8OrReplacement(Trim(lines[1]));
  message.line3 = Utf8OrReplacement(Trim(lines[2]));
  return message;
}

std::optional<uint32_t> ProcessIdOf(const ServiceMessage& message) {
  if (message.code != 0) {
    return std::nullopt;
  }
  const std::optional<std::u16string> line = Utf16FromUtf8(message.line2);
  if (!line) {
    return std::nullopt;
  }
  const std::optional<uint32_t> pid = ParseHex(*line);
  if (!pid || *pid == 0) {
    return std::nullopt;
  }
  return pid;
}

ServiceError ErrorFromServiceMessage(const ServiceMessage& message) {
  std::string text = message.line2;
  if (text.empty()) {
    text = message.line3;
  }
  if (message.code == kServiceErrorStartupData) {
    if (text.empty()) {
      text =
          "The OpenVPN Interactive Service refused the configuration or an "
          "option.";
    }
    return {kErrorNotAuthorized, text};
  }
  char hex[11];
  static constexpr char kDigits[] = "0123456789abcdef";
  hex[0] = '0';
  hex[1] = 'x';
  for (int i = 0; i < 8; ++i) {
    hex[2 + i] = kDigits[(message.code >> (28 - 4 * i)) & 0xF];
  }
  hex[10] = '\0';
  std::string prefix = "OpenVPN Interactive Service error " +
                       std::string(hex);
  return {kErrorStartFailed, text.empty() ? prefix : prefix + ": " + text};
}

std::optional<ServiceError> CheckServicePrerequisites(
    const ServicePrerequisites& prerequisites) {
  if (!prerequisites.openvpn_installed) {
    return ServiceError{kErrorNotInstalled,
                        "OpenVPN 2.7 is not installed (HKLM\\SOFTWARE\\OpenVPN "
                        "not found)."};
  }
  if (!prerequisites.service_installed) {
    return ServiceError{kErrorServiceUnavailable,
                        "The OpenVPN Interactive Service "
                        "(OpenVPNServiceInteractive) is not installed."};
  }
  if (!prerequisites.service_running) {
    return ServiceError{kErrorServiceUnavailable,
                        "The OpenVPN Interactive Service "
                        "(OpenVPNServiceInteractive) is not running."};
  }
  return std::nullopt;
}

ServiceError ErrorFromPipeOpenFailure(uint32_t win32_error) {
  const std::string code = std::to_string(win32_error);
  switch (win32_error) {
    case kWin32FileNotFound:
      return {kErrorServiceUnavailable,
              "The OpenVPN Interactive Service pipe does not exist: the "
              "service is not running."};
    case kWin32PipeBusy:
    case kWin32SemTimeout:
      return {kErrorServiceUnavailable,
              "The OpenVPN Interactive Service did not accept the connection "
              "in time (error " + code + ")."};
    default:
      return {kErrorStartFailed,
              "Cannot open the OpenVPN Interactive Service pipe (error " +
                  code + ")."};
  }
}

}  // namespace openvpn_flutter_windows
