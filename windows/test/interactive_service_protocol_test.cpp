// Tests of interactive_service_protocol.{h,cpp}. The frames are those recorded
// on Windows 11 ARM64 with OpenVPN 2.7.8 (tool/risk1/RESULTATS.md); the paths
// that RESULTATS.md shortens with "…" are written out. Portable: built by MSVC
// with the example on Windows and by clang in the cpp-portable CI job.

#include "interactive_service_protocol.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace openvpn_flutter_windows {
namespace test {

namespace {

// A message as the service writes it: UTF-16LE, no terminating NUL.
std::vector<uint8_t> Frame(const std::u16string& text) {
  std::vector<uint8_t> bytes;
  for (const char16_t c : text) {
    bytes.push_back(static_cast<uint8_t>(c & 0xFF));
    bytes.push_back(static_cast<uint8_t>(c >> 8));
  }
  return bytes;
}

std::optional<ServiceMessage> Parse(const std::u16string& text) {
  const std::vector<uint8_t> bytes = Frame(text);
  return ParseServiceMessage(bytes.data(), bytes.size());
}

// Cases 1 and 2 of RESULTATS.md: a configuration outside config_dir.
const char16_t kRefusedLocation[] =
    u"0x20000001\n"
    u"You have specified a config file location "
    u"(C:\\Users\\risk1\\AppData\\Local\\OpenVpnFlutterWindowsRisk1\\"
    u"risk1-test.ovpn relative to "
    u"C:\\Users\\risk1\\AppData\\Local\\OpenVpnFlutterWindowsRisk1) that "
    u"requires admin approval. This error may be avoided by adding your "
    u"account to the \"OpenVPN Administrators\" group\n"
    u"(null)";

// Case 6: an option outside the whitelist.
const char16_t kRefusedOption[] =
    u"0x20000001\n"
    u"You have specified an option (--dev) that may be used only with admin "
    u"approval. This error may be avoided by adding your account to the "
    u"\"OpenVPN Administrators\" group\n"
    u"(null)";

}  // namespace

TEST(ServicePipe, DefaultAndInstanceNames) {
  EXPECT_EQ(ServicePipeName(), u"\\\\.\\pipe\\openvpn\\service");
  EXPECT_EQ(ServicePipeName(u"test"), u"\\\\.\\pipe\\openvpntest\\service");
}

TEST(StartupData, EncodesThreeNulTerminatedUtf16Strings) {
  const auto bytes = EncodeStartupData({"C:\\d", "--config x", ""});
  ASSERT_TRUE(bytes.has_value());
  const std::u16string expected = std::u16string(u"C:\\d") + u'\0' +
                                  u"--config x" + u'\0' + u'\0';
  EXPECT_EQ(*bytes, Frame(expected));
}

TEST(StartupData, EncodesNonAsciiPathsAsUtf16) {
  // "é" (U+00E9) and "😀" (U+1F600, a surrogate pair).
  const auto bytes =
      EncodeStartupData({"C:\\Users\\Ren\xC3\xA9\\\xF0\x9F\x98\x80", "", ""});
  ASSERT_TRUE(bytes.has_value());
  const std::u16string expected =
      std::u16string(u"C:\\Users\\Ren\u00E9\\\U0001F600") + u'\0' + u'\0' +
      u'\0';
  EXPECT_EQ(*bytes, Frame(expected));
}

TEST(StartupData, AcceptsExactly4096CharsAndRejectsMore) {
  // 4096 code units in total: 4093 characters and three NULs.
  StartupData data{std::string(4093, 'a'), "", ""};
  const auto at_limit = EncodeStartupData(data);
  ASSERT_TRUE(at_limit.has_value());
  EXPECT_EQ(at_limit->size(), kMaxStartupDataChars * 2);

  data.working_dir.push_back('a');
  EXPECT_EQ(EncodeStartupData(data), std::nullopt);
}

TEST(StartupData, RejectsInvalidUtf8AndEmbeddedNul) {
  EXPECT_EQ(EncodeStartupData({"\xC3", "", ""}), std::nullopt);
  EXPECT_EQ(EncodeStartupData({"", std::string("a\0b", 3), ""}), std::nullopt);
}

TEST(OpenvpnOptions, UsesOnlyWhitelistedOptions) {
  const std::string options = BuildOpenvpnOptions(
      {"C:\\Users\\risk1\\AppData\\Local\\app\\openvpn_flutter\\config.ovpn",
       51234,
       "C:\\Users\\risk1\\AppData\\Local\\app\\openvpn_flutter\\"
       "management.pw"});
  EXPECT_EQ(options,
            "--config "
            "C:\\Users\\risk1\\AppData\\Local\\app\\openvpn_flutter\\"
            "config.ovpn --management 127.0.0.1 51234 "
            "C:\\Users\\risk1\\AppData\\Local\\app\\openvpn_flutter\\"
            "management.pw --management-hold --management-query-passwords");
  // validate.c's whitelist (ANALYSE.md, § 2).
  for (const char* option :
       {"--config", "--management", "--management-hold",
        "--management-query-passwords"}) {
    EXPECT_NE(options.find(option), std::string::npos) << option;
  }
}

TEST(OpenvpnOptions, QuotesLikeTheCRuntime) {
  EXPECT_EQ(QuoteWindowsArgument("C:\\a\\b"), "C:\\a\\b");
  EXPECT_EQ(QuoteWindowsArgument(""), "\"\"");
  EXPECT_EQ(QuoteWindowsArgument("C:\\Users\\Jane Doe\\c.ovpn"),
            "\"C:\\Users\\Jane Doe\\c.ovpn\"");
  // Trailing backslashes are doubled before the closing quote.
  EXPECT_EQ(QuoteWindowsArgument("C:\\My Dir\\"), "\"C:\\My Dir\\\\\"");
  // A quote is escaped, and so are the backslashes in front of it.
  EXPECT_EQ(QuoteWindowsArgument("a\\\"b"), "\"a\\\\\\\"b\"");
}

TEST(ServiceAnswer, SuccessGivesTheProcessId) {
  // Cases 3, 4, 7 and 8 of RESULTATS.md.
  const auto message = Parse(u"0x00000000\n0x00001a2c\nProcess ID");
  ASSERT_TRUE(message.has_value());
  EXPECT_EQ(message->code, 0u);
  EXPECT_EQ(message->line3, "Process ID");
  EXPECT_EQ(ProcessIdOf(*message), std::optional<uint32_t>(0x1a2c));
}

TEST(ServiceAnswer, ToleratesNulAndCrLf) {
  const auto message =
      Parse(std::u16string(u"0x00000000\r\n0x000004d2\r\nProcess ID") + u'\0');
  ASSERT_TRUE(message.has_value());
  EXPECT_EQ(ProcessIdOf(*message), std::optional<uint32_t>(1234));
  EXPECT_EQ(message->line3, "Process ID");
}

TEST(ServiceAnswer, RefusedLocationIsNotAuthorizedWithLine2) {
  const auto message = Parse(kRefusedLocation);
  ASSERT_TRUE(message.has_value());
  EXPECT_EQ(message->code, kServiceErrorStartupData);
  EXPECT_EQ(message->line3, "(null)");
  EXPECT_EQ(ProcessIdOf(*message), std::nullopt);

  const ServiceError error = ErrorFromServiceMessage(*message);
  EXPECT_EQ(error.code, "openvpn_not_authorized");
  EXPECT_EQ(error.message.rfind("You have specified a config file location", 0),
            0u);
  EXPECT_NE(error.message.find("\"OpenVPN Administrators\" group"),
            std::string::npos);
  EXPECT_EQ(error.message.find("(null)"), std::string::npos);
}

TEST(ServiceAnswer, RefusedOptionIsNotAuthorized) {
  const auto message = Parse(kRefusedOption);
  ASSERT_TRUE(message.has_value());
  const ServiceError error = ErrorFromServiceMessage(*message);
  EXPECT_EQ(error.code, "openvpn_not_authorized");
  EXPECT_EQ(error.message.rfind("You have specified an option (--dev)", 0), 0u);
}

TEST(ServiceAnswer, ExitMessageAfterThePid) {
  // The second message on the pipe when openvpn.exe exits with an error.
  const auto message =
      Parse(u"0x20000000\nOpenVPN exited with error: exit code = 1\n(null)");
  ASSERT_TRUE(message.has_value());
  EXPECT_EQ(message->code, kServiceErrorOpenvpnStartup);
  const ServiceError error = ErrorFromServiceMessage(*message);
  EXPECT_EQ(error.code, "start_failed");
  EXPECT_EQ(error.message,
            "OpenVPN Interactive Service error 0x20000000: OpenVPN exited "
            "with error: exit code = 1");
}

TEST(ServiceAnswer, OtherErrorKeepsTheSystemTextWhenLine2IsEmpty) {
  const auto message = Parse(u"0x00000005\n\nAccess is denied.\r\n");
  ASSERT_TRUE(message.has_value());
  const ServiceError error = ErrorFromServiceMessage(*message);
  EXPECT_EQ(error.code, "start_failed");
  EXPECT_EQ(error.message,
            "OpenVPN Interactive Service error 0x00000005: Access is denied.");
}

TEST(ServiceAnswer, RejectsGarbage) {
  EXPECT_EQ(Parse(u""), std::nullopt);
  EXPECT_EQ(Parse(u"hello\nworld\n"), std::nullopt);
  EXPECT_EQ(Parse(u"0x123456789\n\n"), std::nullopt);
  // A success without a usable PID.
  const auto no_pid = Parse(u"0x00000000\n\nProcess ID");
  ASSERT_TRUE(no_pid.has_value());
  EXPECT_EQ(ProcessIdOf(*no_pid), std::nullopt);
}

TEST(ServicePrerequisites, MissingInstallationComesFirst) {
  EXPECT_EQ(CheckServicePrerequisites({false, false, false})->code,
            "openvpn_not_installed");
  EXPECT_EQ(CheckServicePrerequisites({true, false, false})->code,
            "openvpn_service_unavailable");
  EXPECT_EQ(CheckServicePrerequisites({true, true, false})->code,
            "openvpn_service_unavailable");
  EXPECT_EQ(CheckServicePrerequisites({true, true, true}), std::nullopt);
}

TEST(ServicePrerequisites, PipeOpenFailures) {
  EXPECT_EQ(ErrorFromPipeOpenFailure(kWin32FileNotFound).code,
            "openvpn_service_unavailable");
  EXPECT_EQ(ErrorFromPipeOpenFailure(kWin32PipeBusy).code,
            "openvpn_service_unavailable");
  EXPECT_EQ(ErrorFromPipeOpenFailure(kWin32SemTimeout).code,
            "openvpn_service_unavailable");
  EXPECT_EQ(ErrorFromPipeOpenFailure(kWin32AccessDenied).code, "start_failed");
}

TEST(Utf, RoundTripsAndRejectsInvalidInput) {
  const std::string text = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";
  const auto wide = Utf16FromUtf8(text);
  ASSERT_TRUE(wide.has_value());
  EXPECT_EQ(*wide, u"a\u00E9\u20AC\U0001F600");
  EXPECT_EQ(Utf8FromUtf16(*wide), std::optional<std::string>(text));
  // Overlong "/", an encoded surrogate, a lone surrogate.
  EXPECT_EQ(Utf16FromUtf8("\xC0\xAF"), std::nullopt);
  EXPECT_EQ(Utf16FromUtf8("\xED\xA0\x80"), std::nullopt);
  EXPECT_EQ(Utf8FromUtf16(std::u16string(1, static_cast<char16_t>(0xD800))),
            std::nullopt);
}

}  // namespace test
}  // namespace openvpn_flutter_windows
