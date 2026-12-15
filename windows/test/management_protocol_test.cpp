// Tests of management_protocol.{h,cpp}. Portable: built by MSVC with the
// example on Windows and by clang in the cpp-portable CI job.

#include "management_protocol.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace openvpn_flutter_windows {
namespace test {

namespace {

// Case 4 of tool/risk1/RESULTATS.md (Windows 11 ARM64, OpenVPN 2.7.8, a
// standard user, configuration in a writable subfolder of config_dir, a
// management password file and -ReleaseHold), as the management interface
// sends it. RESULTATS.md records the sequence, not the full bytes: the
// timestamps and the exact INFO and SUCCESS texts are those of OpenVPN 2.7's
// manage.c.
const char kCase4[] =
    "ENTER PASSWORD:"
    "SUCCESS: password is correct\r\n"
    ">INFO:OpenVPN Management Interface Version 5 -- type 'help' for more "
    "info\r\n"
    ">HOLD:Waiting for hold release:0\r\n"
    "SUCCESS: real-time state notification set to ON\r\n"
    "SUCCESS: bytecount interval changed\r\n"
    ">LOG:1761487200,I,OpenVPN 2.7.8 [git:v2.7.8/ARM64] Windows [SSL "
    "(OpenSSL)] [LZO] [LZ4] [PKCS11] [AEAD] [DCO]\r\n"
    "END\r\n"
    "SUCCESS: real-time log notification set to ON\r\n"
    "SUCCESS: hold release succeeded\r\n"
    ">PASSWORD:Need 'Auth' username/password\r\n"
    "SUCCESS: 'Auth' username entered, but not yet verified\r\n"
    "SUCCESS: 'Auth' password entered, but not yet verified\r\n"
    ">STATE:1761487201,WAIT,,,,,,\r\n"
    ">LOG:1761487211,I,Closing ovpn-dco interface\r\n";

std::vector<ManagementLine> ParseStream(const std::string& stream,
                                        size_t chunk) {
  ManagementLineSplitter splitter;
  std::vector<ManagementLine> lines;
  for (size_t i = 0; i < stream.size(); i += chunk) {
    for (const std::string& line : splitter.Feed(stream.substr(i, chunk))) {
      lines.push_back(ParseManagementLine(line));
    }
  }
  return lines;
}

}  // namespace

TEST(ManagementProtocol, ReadsTheCase4Transcript) {
  // Whole, and one byte at a time: the prompt has no line end.
  for (const size_t chunk : {sizeof(kCase4), size_t{1}}) {
    const std::vector<ManagementLine> lines = ParseStream(kCase4, chunk);
    ASSERT_EQ(lines.size(), 15u) << chunk;
    EXPECT_EQ(lines[0].type, ManagementLineType::kPasswordPrompt);
    EXPECT_EQ(lines[1].type, ManagementLineType::kSuccess);
    EXPECT_EQ(lines[1].text, "password is correct");
    EXPECT_EQ(lines[2].type, ManagementLineType::kInfo);
    EXPECT_EQ(lines[2].text.rfind("OpenVPN Management Interface Version 5", 0),
              0u);
    EXPECT_EQ(lines[3].type, ManagementLineType::kHold);
    EXPECT_EQ(lines[3].text, "Waiting for hold release:0");
    EXPECT_EQ(lines[6].type, ManagementLineType::kLog);
    EXPECT_EQ(lines[6].time, 1761487200);
    EXPECT_EQ(lines[6].log_flags, "I");
    EXPECT_EQ(lines[7].type, ManagementLineType::kEnd);
    EXPECT_EQ(lines[10].type, ManagementLineType::kPassword);
    EXPECT_EQ(lines[10].password_event, PasswordEvent::kNeed);
    EXPECT_EQ(lines[10].password_realm, "Auth");
    EXPECT_TRUE(lines[10].needs_username);
    EXPECT_EQ(lines[13].type, ManagementLineType::kState);
    EXPECT_EQ(lines[13].time, 1761487201);
    EXPECT_EQ(lines[13].state, "WAIT");
    EXPECT_EQ(lines[13].message, "");
    EXPECT_EQ(lines[14].type, ManagementLineType::kLog);
    EXPECT_EQ(lines[14].message, "Closing ovpn-dco interface");
    EXPECT_EQ(LogLevelFromFlags(lines[14].log_flags), "info");
  }
}

TEST(ManagementProtocol, State) {
  const ManagementLine line = ParseManagementLine(
      ">STATE:1761487205,CONNECTED,SUCCESS,10.8.0.2,192.0.2.1,1194,,,\r");
  EXPECT_EQ(line.type, ManagementLineType::kState);
  EXPECT_EQ(line.time, 1761487205);
  EXPECT_EQ(line.state, "CONNECTED");
  EXPECT_EQ(line.message, "SUCCESS");
  EXPECT_EQ(line.local_ip, "10.8.0.2");
  EXPECT_EQ(line.remote_ip, "192.0.2.1");

  // As seen on the VM after `signal SIGTERM` (RESULTATS.md).
  const ManagementLine exiting =
      ParseManagementLine(">STATE:1761487300,EXITING,SIGTERM,,,,,,");
  EXPECT_EQ(exiting.state, "EXITING");
  EXPECT_EQ(exiting.message, "SIGTERM");
}

TEST(ManagementProtocol, LogKeepsCommasInTheMessage) {
  const ManagementLine line =
      ParseManagementLine(">LOG:1761487205,W,WARNING: a, b, c");
  EXPECT_EQ(line.type, ManagementLineType::kLog);
  EXPECT_EQ(line.log_flags, "W");
  EXPECT_EQ(line.message, "WARNING: a, b, c");
  // A history line of `log on all`, without the prefix.
  const ManagementLine history =
      ParseManagementLine("1761487200,D,MANAGEMENT: Client connected");
  EXPECT_EQ(history.type, ManagementLineType::kLog);
  EXPECT_EQ(history.message, "MANAGEMENT: Client connected");
}

TEST(ManagementProtocol, LogLevels) {
  EXPECT_EQ(LogLevelFromFlags("I"), "info");
  EXPECT_EQ(LogLevelFromFlags("N"), "error");
  EXPECT_EQ(LogLevelFromFlags("F"), "error");
  EXPECT_EQ(LogLevelFromFlags("W"), "warning");
  EXPECT_EQ(LogLevelFromFlags("D"), "debug");
  EXPECT_EQ(LogLevelFromFlags(""), "info");
  EXPECT_EQ(LogLevelFromFlags("WN"), "error");
}

TEST(ManagementProtocol, ByteCount) {
  const ManagementLine line =
      ParseManagementLine(">BYTECOUNT:5368709120,2048");
  EXPECT_EQ(line.type, ManagementLineType::kByteCount);
  EXPECT_EQ(line.bytes_in, 5368709120u);
  EXPECT_EQ(line.bytes_out, 2048u);
}

TEST(ManagementProtocol, PasswordRequests) {
  const ManagementLine key =
      ParseManagementLine(">PASSWORD:Need 'Private Key' password");
  EXPECT_EQ(key.password_event, PasswordEvent::kNeed);
  EXPECT_EQ(key.password_realm, "Private Key");
  EXPECT_FALSE(key.needs_username);

  const ManagementLine failed =
      ParseManagementLine(">PASSWORD:Verification Failed: 'Auth'");
  EXPECT_EQ(failed.password_event, PasswordEvent::kVerificationFailed);
  EXPECT_EQ(failed.password_realm, "Auth");

  const ManagementLine token =
      ParseManagementLine(">PASSWORD:Auth-Token:c2VjcmV0");
  EXPECT_EQ(token.password_event, PasswordEvent::kAuthToken);

  const ManagementLine challenge = ParseManagementLine(
      ">PASSWORD:Need 'Auth' username/password SC:1,Enter the code");
  EXPECT_EQ(challenge.password_event, PasswordEvent::kNeed);
  EXPECT_TRUE(challenge.needs_username);
}

TEST(ManagementProtocol, OtherLines) {
  EXPECT_EQ(ParseManagementLine("ERROR: unknown command").type,
            ManagementLineType::kError);
  EXPECT_EQ(ParseManagementLine("ERROR: unknown command").text,
            "unknown command");
  EXPECT_EQ(ParseManagementLine(">FATAL:Cannot open TUN").type,
            ManagementLineType::kFatal);
  EXPECT_EQ(ParseManagementLine(">NEED-OK:Need 'x' confirmation").type,
            ManagementLineType::kOther);
  EXPECT_EQ(ParseManagementLine("").type, ManagementLineType::kOther);
}

TEST(ManagementProtocol, SplitterHandlesCrLfAndPartialLines) {
  ManagementLineSplitter splitter;
  EXPECT_TRUE(splitter.Feed(">STATE:1,WA").empty());
  EXPECT_EQ(splitter.Feed("IT,,\r\n>LOG:1,I,x\n>BYTE"),
            (std::vector<std::string>{">STATE:1,WAIT,,", ">LOG:1,I,x"}));
  EXPECT_EQ(splitter.Feed("COUNT:1,2\r\n"),
            (std::vector<std::string>{">BYTECOUNT:1,2"}));
  // A partial prompt is not a prompt yet.
  EXPECT_TRUE(splitter.Feed("ENTER PASS").empty());
  EXPECT_EQ(splitter.Feed("WORD:"),
            (std::vector<std::string>{"ENTER PASSWORD:"}));
}

TEST(ManagementCommands, QuoteCredentials) {
  EXPECT_EQ(UsernameCommand("Auth", "risk1"), "username \"Auth\" \"risk1\"");
  EXPECT_EQ(PasswordCommand("Auth", "p\"a\\ss word"),
            "password \"Auth\" \"p\\\"a\\\\ss word\"");
  EXPECT_EQ(PasswordCommand("Private Key", "k"),
            "password \"Private Key\" \"k\"");
}

TEST(ManagementCommands, RedactCommandHidesTheValue) {
  EXPECT_EQ(RedactCommand(PasswordCommand("Auth", "p\"a\\ss word")),
            "password \"Auth\" ***");
  EXPECT_EQ(RedactCommand(UsernameCommand("Auth", "risk1")),
            "username \"Auth\" ***");
  EXPECT_EQ(RedactCommand(PasswordCommand("Private Key", "k")),
            "password \"Private Key\" ***");
  EXPECT_EQ(RedactCommand("hold release"), "hold release");
  EXPECT_EQ(RedactCommand("signal SIGTERM"), "signal SIGTERM");
}

TEST(ManagementCommands, RedactSecretsEverywhere) {
  const std::vector<std::string> secrets = {"hunter2", "", "p\"q"};
  EXPECT_EQ(RedactSecrets("a hunter2 b hunter2", secrets), "a *** b ***");
  EXPECT_EQ(RedactSecrets("quoted p\\\"q and raw p\"q", secrets),
            "quoted *** and raw ***");
  EXPECT_EQ(RedactSecrets("PASSWORD: Auth-Token:c2VjcmV0", secrets),
            "PASSWORD: Auth-Token:***");
  EXPECT_EQ(RedactSecrets("nothing to hide", secrets), "nothing to hide");
}

}  // namespace test
}  // namespace openvpn_flutter_windows
