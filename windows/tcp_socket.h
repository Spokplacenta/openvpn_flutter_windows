// A minimal blocking TCP socket on the loopback interface, for the OpenVPN
// management interface (and the fake server of the tests). Winsock on
// Windows, BSD sockets elsewhere; no Windows header leaks from this file.

#ifndef OPENVPN_FLUTTER_WINDOWS_TCP_SOCKET_H_
#define OPENVPN_FLUTTER_WINDOWS_TCP_SOCKET_H_

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace openvpn_flutter_windows {

class TcpSocket {
 public:
  TcpSocket() = default;
  ~TcpSocket();

  TcpSocket(TcpSocket&& other) noexcept;
  TcpSocket& operator=(TcpSocket&& other) noexcept;
  TcpSocket(const TcpSocket&) = delete;
  TcpSocket& operator=(const TcpSocket&) = delete;

  // Connects to 127.0.0.1:|port|; an invalid socket on failure.
  static TcpSocket ConnectLoopback(uint16_t port);

  // Listens on 127.0.0.1:|port| (0: a free port, see LocalPort()).
  static TcpSocket ListenLoopback(uint16_t port = 0);

  bool valid() const;

  // The port the socket is bound to, 0 when unknown.
  uint16_t LocalPort() const;

  // Waits at most |timeout_ms| for a connection; invalid on timeout.
  TcpSocket Accept(int timeout_ms);

  // Whether data (or the end of the stream) can be read within |timeout_ms|.
  bool WaitReadable(int timeout_ms);

  // Reads at most |size| bytes: the count, 0 at the end of the stream, -1 on
  // error.
  long Receive(char* buffer, size_t size);

  bool SendAll(std::string_view data);

  void Close();

 private:
  explicit TcpSocket(uintptr_t handle) : handle_(handle) {}

  static constexpr uintptr_t kInvalid = ~uintptr_t{0};
  uintptr_t handle_ = kInvalid;
};

// A loopback port that was free a moment ago, for openvpn's `--management`
// (0 when none could be found). Another program may take it in between; the
// management client then fails to authenticate or to connect, and reports
// it.
uint16_t PickFreeLoopbackPort();

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_TCP_SOCKET_H_
