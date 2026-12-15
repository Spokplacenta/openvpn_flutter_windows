// DirectLauncher against system programs standing in for openvpn.exe: the
// command line and working folder it builds, the exit message, the forced
// stop and the job object.

#include "direct_launcher.h"

#include <gtest/gtest.h>
#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>

#include "openvpn_installation.h"

namespace openvpn_flutter_windows {
namespace test {
namespace {

std::filesystem::path SystemProgram(const wchar_t* name) {
  wchar_t dir[MAX_PATH] = {};
  const UINT length = ::GetSystemDirectoryW(dir, MAX_PATH);
  return std::filesystem::path(std::wstring(dir, length)) / name;
}

StartupData Options(const std::string& options) {
  StartupData data;
  data.working_dir =
      Utf8FromWide(std::filesystem::temp_directory_path().wstring());
  data.options = options;
  return data;
}

// The exit messages a launcher reports.
class ExitMessages {
 public:
  OpenvpnLauncher::ExitCallback Callback() {
    return [this](const std::string& message) {
      std::lock_guard<std::mutex> lock(mutex_);
      message_ = message;
      changed_.notify_all();
    };
  }

  std::optional<std::string> WaitFor(int timeout_ms) {
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                      [this] { return message_.has_value(); });
    return message_;
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  std::optional<std::string> message_;
};

bool IsRunning(DWORD pid) {
  HANDLE process = ::OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (process == nullptr) {
    return false;
  }
  const bool running = ::WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
  ::CloseHandle(process);
  return running;
}

TEST(DirectLauncher, ReportsANonZeroExitLikeTheService) {
  DirectLauncher launcher(SystemProgram(L"cmd.exe"));
  ExitMessages messages;
  const LaunchResult result =
      launcher.Launch(Options("/d /c exit 3"), messages.Callback());
  ASSERT_FALSE(result.error) << result.error->message;
  ASSERT_TRUE(result.pid);
  EXPECT_EQ(messages.WaitFor(10000),
            std::optional<std::string>(
                "OpenVPN exited with error: exit code = 3"));
  launcher.Close();
}

TEST(DirectLauncher, RunsInTheWorkingFolder) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / L"ofw_direct_launcher_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  {
    std::ofstream(dir / L"marker.txt") << "here";
  }
  StartupData data;
  data.working_dir = Utf8FromWide(dir.wstring());
  // Exit code 0 only when marker.txt is in the current folder.
  data.options = "/d /c if exist marker.txt (exit 0) else (exit 7)";
  DirectLauncher launcher(SystemProgram(L"cmd.exe"));
  ExitMessages messages;
  const LaunchResult result = launcher.Launch(data, messages.Callback());
  ASSERT_FALSE(result.error) << result.error->message;
  ASSERT_TRUE(result.pid);
  for (int i = 0; i < 100 && IsRunning(*result.pid); ++i) {
    ::Sleep(100);
  }
  EXPECT_FALSE(IsRunning(*result.pid));
  // Exit code 0: no message, as with the service.
  EXPECT_EQ(messages.WaitFor(500), std::nullopt);
  launcher.Close();
  std::filesystem::remove_all(dir);
}

TEST(DirectLauncher, TerminateStopsTheProcess) {
  DirectLauncher launcher(SystemProgram(L"PING.EXE"));
  ExitMessages messages;
  const LaunchResult result =
      launcher.Launch(Options("-n 60 127.0.0.1"), messages.Callback());
  ASSERT_FALSE(result.error) << result.error->message;
  ASSERT_TRUE(result.pid);
  EXPECT_TRUE(IsRunning(*result.pid));
  EXPECT_EQ(launcher.Terminate(), std::nullopt);
  EXPECT_FALSE(IsRunning(*result.pid));
  // TerminateProcess(1): the exit message follows, as with the service.
  EXPECT_EQ(messages.WaitFor(5000),
            std::optional<std::string>(
                "OpenVPN exited with error: exit code = 1"));
  // Already stopped: nothing to do.
  EXPECT_EQ(launcher.Terminate(), std::nullopt);
  launcher.Close();
}

TEST(DirectLauncher, DestructionStopsAProcessStillRunning) {
  DWORD pid = 0;
  {
    DirectLauncher launcher(SystemProgram(L"PING.EXE"));
    const LaunchResult result =
        launcher.Launch(Options("-n 60 127.0.0.1"), nullptr);
    ASSERT_FALSE(result.error) << result.error->message;
    pid = *result.pid;
    EXPECT_TRUE(IsRunning(pid));
  }
  // The job object is closed with the launcher.
  for (int i = 0; i < 50 && IsRunning(pid); ++i) {
    ::Sleep(100);
  }
  EXPECT_FALSE(IsRunning(pid));
}

TEST(DirectLauncher, MissingExecutableIsStartFailed) {
  DirectLauncher launcher(std::filesystem::temp_directory_path() /
                          L"ofw_no_such_dir" / L"openvpn.exe");
  const LaunchResult result = launcher.Launch(Options("--version"), nullptr);
  ASSERT_TRUE(result.error);
  EXPECT_EQ(result.error->code, kErrorStartFailed);
  EXPECT_NE(result.error->message.find("Cannot start"), std::string::npos);
  EXPECT_FALSE(result.pid);
  EXPECT_EQ(launcher.Terminate(),
            std::optional<std::string>("openvpn.exe was not started"));
}

TEST(DirectLauncher, ReportsItselfInTheExitLogLine) {
  DirectLauncher launcher(SystemProgram(L"cmd.exe"));
  EXPECT_EQ(std::string(launcher.exit_reporter()), "openvpn.exe");
}

TEST(BundledRuntime, OpenvpnNextToFindsOnlyAnExistingFile) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / L"ofw_bundled_runtime_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  EXPECT_TRUE(OpenvpnNextTo(dir).empty());
  {
    std::ofstream(dir / L"openvpn.exe") << "MZ";
  }
  EXPECT_EQ(OpenvpnNextTo(dir), dir / L"openvpn.exe");
  std::filesystem::remove_all(dir);
}

// The test binary has no openvpn.exe next to it, bundled runtime or not.
TEST(BundledRuntime, NoBundledExeNextToTheTestBinary) {
  EXPECT_TRUE(BundledOpenvpnPath().empty());
}

}  // namespace
}  // namespace test
}  // namespace openvpn_flutter_windows
