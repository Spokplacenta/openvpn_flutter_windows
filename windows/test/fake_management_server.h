// Test doubles shared by the management client and session tests: a fake
// management interface (openvpn.exe's side of the dialogue, on a loopback
// TCP port, in a thread) and a recorder of the stages and log lines.
// Portable.

#ifndef OPENVPN_FLUTTER_WINDOWS_TEST_FAKE_MANAGEMENT_SERVER_H_
#define OPENVPN_FLUTTER_WINDOWS_TEST_FAKE_MANAGEMENT_SERVER_H_

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "management_client.h"
#include "tcp_socket.h"

namespace openvpn_flutter_windows {
namespace test {

inline constexpr int kFakeTimeoutMs = 10000;

// openvpn.exe's side of the management interface.
class FakeServer {
 public:
  // |port| 0: a free port.
  explicit FakeServer(uint16_t port = 0)
      : listener_(TcpSocket::ListenLoopback(port)) {}

  uint16_t port() const { return listener_.LocalPort(); }

  // Runs |script| in a thread once a client connects.
  void Play(std::function<void(FakeServer&)> script) {
    thread_ = std::thread([this, script = std::move(script)] {
      client_ = listener_.Accept(kFakeTimeoutMs);
      if (!client_.valid()) {
        Fail("no client");
        return;
      }
      script(*this);
      client_.Close();
    });
  }

  void Join() {
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  ~FakeServer() { Join(); }

  void Send(const std::string& text) { client_.SendAll(text); }

  // The next line the client sent, without its line end; empty on timeout.
  std::string ReadLine() {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(kFakeTimeoutMs);
    for (;;) {
      const size_t end = buffer_.find('\n');
      if (end != std::string::npos) {
        std::string line = buffer_.substr(0, end);
        buffer_.erase(0, end + 1);
        return line;
      }
      if (std::chrono::steady_clock::now() > deadline ||
          !client_.WaitReadable(100)) {
        if (std::chrono::steady_clock::now() > deadline) {
          return "";
        }
        continue;
      }
      char data[512];
      const long count = client_.Receive(data, sizeof(data));
      if (count <= 0) {
        return "";
      }
      buffer_.append(data, static_cast<size_t>(count));
    }
  }

  // Reads the next line and records it; a mismatch fails the test.
  void Expect(const std::string& expected) {
    const std::string line = ReadLine();
    std::lock_guard<std::mutex> lock(mutex_);
    received_.push_back(line);
    if (line != expected) {
      failures_.push_back("expected [" + expected + "], got [" + line + "]");
    }
  }

  void Fail(const std::string& failure) {
    std::lock_guard<std::mutex> lock(mutex_);
    failures_.push_back(failure);
  }

  std::vector<std::string> failures() {
    std::lock_guard<std::mutex> lock(mutex_);
    return failures_;
  }

 private:
  TcpSocket listener_;
  TcpSocket client_;
  std::string buffer_;
  std::thread thread_;
  std::mutex mutex_;
  std::vector<std::string> received_;
  std::vector<std::string> failures_;
};

// What the client reported through its callbacks.
class Recorder {
 public:
  ManagementCallbacks callbacks() {
    return {[this](const std::string& stage) {
              std::lock_guard<std::mutex> lock(mutex_);
              stages_.push_back(stage);
              changed_.notify_all();
            },
            [this](const std::string& level, const std::string& message) {
              std::lock_guard<std::mutex> lock(mutex_);
              logs_.push_back({level, message});
            }};
  }

  bool WaitForStage(const std::string& stage) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(
        lock, std::chrono::milliseconds(kFakeTimeoutMs), [this, &stage] {
          return !stages_.empty() && stages_.back() == stage;
        });
  }

  std::vector<std::string> stages() {
    std::lock_guard<std::mutex> lock(mutex_);
    return stages_;
  }

  std::vector<std::pair<std::string, std::string>> logs() {
    std::lock_guard<std::mutex> lock(mutex_);
    return logs_;
  }

  bool HasLog(const std::string& level, const std::string& message) {
    for (const auto& [l, m] : logs()) {
      if (l == level && m == message) {
        return true;
      }
    }
    return false;
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<std::string> stages_;
  std::vector<std::pair<std::string, std::string>> logs_;
};

}  // namespace test
}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_TEST_FAKE_MANAGEMENT_SERVER_H_
