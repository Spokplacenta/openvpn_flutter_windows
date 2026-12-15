#include "tcp_socket.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#endif

#include <cstring>
#include <utility>

namespace openvpn_flutter_windows {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kNativeInvalid = INVALID_SOCKET;

// Winsock stays initialised for the life of the process.
bool EnsureNetwork() {
  static const bool started = [] {
    WSADATA data;
    return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }();
  return started;
}

void CloseNative(NativeSocket socket) { ::closesocket(socket); }
#else
using NativeSocket = int;
constexpr NativeSocket kNativeInvalid = -1;

bool EnsureNetwork() { return true; }

void CloseNative(NativeSocket socket) { ::close(socket); }
#endif

NativeSocket Native(uintptr_t handle) {
  return static_cast<NativeSocket>(handle);
}

uintptr_t Handle(NativeSocket socket) {
  return socket == kNativeInvalid ? ~uintptr_t{0}
                                  : static_cast<uintptr_t>(socket);
}

sockaddr_in LoopbackAddress(uint16_t port) {
  sockaddr_in address;
  std::memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return address;
}

// Waits until |socket| is readable (data, a connection, or the end of the
// stream).
bool WaitForRead(NativeSocket socket, int timeout_ms) {
#ifdef _WIN32
  WSAPOLLFD entry = {};
  entry.fd = socket;
  entry.events = POLLRDNORM;
  return ::WSAPoll(&entry, 1, timeout_ms) > 0;
#else
  pollfd entry = {};
  entry.fd = socket;
  entry.events = POLLIN;
  int result;
  do {
    result = ::poll(&entry, 1, timeout_ms);
  } while (result < 0 && errno == EINTR);
  return result > 0;
#endif
}

// No SIGPIPE when the peer has gone: send() fails instead.
void DisableSigpipe(NativeSocket socket) {
#if defined(SO_NOSIGPIPE)
  int on = 1;
  ::setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
  (void)socket;
#endif
}

}  // namespace

TcpSocket::~TcpSocket() { Close(); }

TcpSocket::TcpSocket(TcpSocket&& other) noexcept
    : handle_(std::exchange(other.handle_, kInvalid)) {}

TcpSocket& TcpSocket::operator=(TcpSocket&& other) noexcept {
  if (this != &other) {
    Close();
    handle_ = std::exchange(other.handle_, kInvalid);
  }
  return *this;
}

TcpSocket TcpSocket::ConnectLoopback(uint16_t port) {
  if (!EnsureNetwork()) {
    return TcpSocket();
  }
  const NativeSocket socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (socket == kNativeInvalid) {
    return TcpSocket();
  }
  DisableSigpipe(socket);
  const sockaddr_in address = LoopbackAddress(port);
  if (::connect(socket, reinterpret_cast<const sockaddr*>(&address),
                sizeof(address)) != 0) {
    CloseNative(socket);
    return TcpSocket();
  }
  return TcpSocket(Handle(socket));
}

TcpSocket TcpSocket::ListenLoopback(uint16_t port) {
  if (!EnsureNetwork()) {
    return TcpSocket();
  }
  const NativeSocket socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (socket == kNativeInvalid) {
    return TcpSocket();
  }
  const sockaddr_in address = LoopbackAddress(port);
  if (::bind(socket, reinterpret_cast<const sockaddr*>(&address),
             sizeof(address)) != 0 ||
      ::listen(socket, 1) != 0) {
    CloseNative(socket);
    return TcpSocket();
  }
  return TcpSocket(Handle(socket));
}

bool TcpSocket::valid() const { return handle_ != kInvalid; }

uint16_t TcpSocket::LocalPort() const {
  if (!valid()) {
    return 0;
  }
  sockaddr_in address;
  socklen_t size = sizeof(address);
  if (::getsockname(Native(handle_), reinterpret_cast<sockaddr*>(&address),
                    &size) != 0) {
    return 0;
  }
  return ntohs(address.sin_port);
}

TcpSocket TcpSocket::Accept(int timeout_ms) {
  if (!valid() || !WaitForRead(Native(handle_), timeout_ms)) {
    return TcpSocket();
  }
  const NativeSocket client = ::accept(Native(handle_), nullptr, nullptr);
  if (client == kNativeInvalid) {
    return TcpSocket();
  }
  DisableSigpipe(client);
  return TcpSocket(Handle(client));
}

bool TcpSocket::WaitReadable(int timeout_ms) {
  return valid() && WaitForRead(Native(handle_), timeout_ms);
}

long TcpSocket::Receive(char* buffer, size_t size) {
  if (!valid()) {
    return -1;
  }
#ifdef _WIN32
  const int count = ::recv(Native(handle_), buffer,
                           static_cast<int>(size > 65536 ? 65536 : size), 0);
  return count == SOCKET_ERROR ? -1 : static_cast<long>(count);
#else
  ssize_t count;
  do {
    count = ::recv(Native(handle_), buffer, size, 0);
  } while (count < 0 && errno == EINTR);
  return count < 0 ? -1 : static_cast<long>(count);
#endif
}

bool TcpSocket::SendAll(std::string_view data) {
  if (!valid()) {
    return false;
  }
  while (!data.empty()) {
#ifdef _WIN32
    const int sent = ::send(
        Native(handle_), data.data(),
        static_cast<int>(data.size() > 65536 ? 65536 : data.size()), 0);
    if (sent == SOCKET_ERROR || sent <= 0) {
      return false;
    }
#else
#ifdef MSG_NOSIGNAL
    constexpr int kFlags = MSG_NOSIGNAL;
#else
    constexpr int kFlags = 0;
#endif
    const ssize_t sent = ::send(Native(handle_), data.data(), data.size(),
                                kFlags);
    if (sent < 0 && errno == EINTR) {
      continue;
    }
    if (sent <= 0) {
      return false;
    }
#endif
    data.remove_prefix(static_cast<size_t>(sent));
  }
  return true;
}

void TcpSocket::Close() {
  if (valid()) {
    CloseNative(Native(handle_));
    handle_ = kInvalid;
  }
}

uint16_t PickFreeLoopbackPort() {
  TcpSocket listener = TcpSocket::ListenLoopback(0);
  return listener.LocalPort();
}

}  // namespace openvpn_flutter_windows
