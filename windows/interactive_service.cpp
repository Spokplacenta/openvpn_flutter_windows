#include "interactive_service.h"

#include <chrono>
#include <vector>

#include "openvpn_installation.h"

namespace openvpn_flutter_windows {

namespace {

// Large enough for any answer of the service; longer messages are read in
// several parts (ERROR_MORE_DATA).
constexpr DWORD kReadChunk = 4096;

std::optional<ServiceError> Fail(const char* code, std::string message) {
  return ServiceError{code, std::move(message)};
}

}  // namespace

std::optional<ServiceError> CheckInstalledService() {
  const OpenvpnInstallation installation = DetectOpenvpnInstallation();
  const InteractiveServiceInfo service = QueryInteractiveService();
  ServicePrerequisites prerequisites;
  prerequisites.openvpn_installed =
      installation.installed && !installation.exe_path.empty() &&
      ::GetFileAttributesW(installation.exe_path.c_str()) !=
          INVALID_FILE_ATTRIBUTES;
  prerequisites.service_installed = service.installed;
  prerequisites.service_running = service.state == SERVICE_RUNNING;
  return CheckServicePrerequisites(prerequisites);
}

InteractiveServiceClient::InteractiveServiceClient(std::wstring pipe_name)
    : pipe_name_(std::move(pipe_name)),
      io_event_(::CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      cancel_event_(::CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

InteractiveServiceClient::~InteractiveServiceClient() {
  if (pipe_ != INVALID_HANDLE_VALUE) {
    ::CloseHandle(pipe_);
  }
  if (io_event_ != nullptr) {
    ::CloseHandle(io_event_);
  }
  if (cancel_event_ != nullptr) {
    ::CloseHandle(cancel_event_);
  }
}

ServiceStartResult InteractiveServiceClient::Start(const StartupData& data,
                                                   DWORD timeout_ms) {
  ServiceStartResult result;
  if (io_event_ == nullptr || cancel_event_ == nullptr ||
      pipe_ != INVALID_HANDLE_VALUE) {
    result.error = Fail(kErrorStartFailed, "Invalid service client state.");
    return result;
  }
  const std::optional<std::vector<uint8_t>> message = EncodeStartupData(data);
  if (!message) {
    result.error =
        Fail(kErrorStartFailed,
             "The OpenVPN start request is too long (the service accepts " +
                 std::to_string(kMaxStartupDataChars) +
                 " characters) or not valid text.");
    return result;
  }

  // The service serves one client at a time per pipe instance: wait for a
  // free instance when all are busy.
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  for (;;) {
    pipe_ = ::CreateFileW(pipe_name_.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                          nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED,
                          nullptr);
    if (pipe_ != INVALID_HANDLE_VALUE) {
      break;
    }
    DWORD error = ::GetLastError();
    if (error == ERROR_PIPE_BUSY) {
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
          deadline - std::chrono::steady_clock::now());
      if (left.count() > 0 &&
          ::WaitNamedPipeW(pipe_name_.c_str(),
                           static_cast<DWORD>(left.count()))) {
        continue;
      }
      error = ::GetLastError() == ERROR_FILE_NOT_FOUND ? ERROR_FILE_NOT_FOUND
                                                       : ERROR_PIPE_BUSY;
    }
    result.error = ErrorFromPipeOpenFailure(error);
    return result;
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  ::SetNamedPipeHandleState(pipe_, &mode, nullptr, nullptr);

  if (!WriteMessage(*message, timeout_ms)) {
    result.error = Fail(kErrorStartFailed,
                        "Cannot send the start request to the OpenVPN "
                        "Interactive Service (error " +
                            std::to_string(::GetLastError()) + ").");
    return result;
  }
  const std::optional<std::vector<uint8_t>> answer = ReadMessage(timeout_ms);
  if (!answer) {
    result.error = Fail(kErrorStartFailed,
                        "The OpenVPN Interactive Service did not answer.");
    return result;
  }
  const std::optional<ServiceMessage> parsed =
      ParseServiceMessage(answer->data(), answer->size());
  if (!parsed) {
    result.error = Fail(kErrorStartFailed,
                        "Unexpected answer from the OpenVPN Interactive "
                        "Service.");
    return result;
  }
  if (parsed->code != 0) {
    result.error = ErrorFromServiceMessage(*parsed);
    return result;
  }
  result.pid = ProcessIdOf(*parsed);
  if (!result.pid) {
    result.error = Fail(kErrorStartFailed,
                        "The OpenVPN Interactive Service gave no process ID.");
  }
  return result;
}

std::optional<ServiceMessage> InteractiveServiceClient::WaitForMessage(
    DWORD timeout_ms) {
  if (pipe_ == INVALID_HANDLE_VALUE) {
    return std::nullopt;
  }
  const std::optional<std::vector<uint8_t>> bytes = ReadMessage(timeout_ms);
  if (!bytes) {
    return std::nullopt;
  }
  return ParseServiceMessage(bytes->data(), bytes->size());
}

void InteractiveServiceClient::Cancel() {
  if (cancel_event_ != nullptr) {
    ::SetEvent(cancel_event_);
  }
}

std::optional<std::vector<uint8_t>> InteractiveServiceClient::ReadMessage(
    DWORD timeout_ms) {
  std::vector<uint8_t> message;
  for (;;) {
    const size_t offset = message.size();
    message.resize(offset + kReadChunk);
    OVERLAPPED overlapped = {};
    overlapped.hEvent = io_event_;
    ::ResetEvent(io_event_);
    DWORD read = 0;
    bool more = false;
    if (!::ReadFile(pipe_, message.data() + offset, kReadChunk, nullptr,
                    &overlapped)) {
      const DWORD error = ::GetLastError();
      if (error == ERROR_MORE_DATA) {
        more = true;
      } else if (error != ERROR_IO_PENDING) {
        return std::nullopt;
      }
    }
    if (!Complete(overlapped, timeout_ms, &read)) {
      if (::GetLastError() != ERROR_MORE_DATA) {
        return std::nullopt;
      }
      more = true;
    }
    message.resize(offset + read);
    if (!more) {
      if (message.empty()) {
        return std::nullopt;
      }
      return message;
    }
  }
}

bool InteractiveServiceClient::WriteMessage(const std::vector<uint8_t>& bytes,
                                            DWORD timeout_ms) {
  OVERLAPPED overlapped = {};
  overlapped.hEvent = io_event_;
  ::ResetEvent(io_event_);
  if (!::WriteFile(pipe_, bytes.data(), static_cast<DWORD>(bytes.size()),
                   nullptr, &overlapped) &&
      ::GetLastError() != ERROR_IO_PENDING) {
    return false;
  }
  DWORD written = 0;
  return Complete(overlapped, timeout_ms, &written) && written == bytes.size();
}

bool InteractiveServiceClient::Complete(OVERLAPPED& overlapped,
                                        DWORD timeout_ms, DWORD* transferred) {
  const HANDLE events[] = {io_event_, cancel_event_};
  const DWORD wait = ::WaitForMultipleObjects(2, events, FALSE, timeout_ms);
  if (wait != WAIT_OBJECT_0) {
    ::CancelIoEx(pipe_, &overlapped);
    ::GetOverlappedResult(pipe_, &overlapped, transferred, TRUE);
    ::SetLastError(ERROR_OPERATION_ABORTED);
    return false;
  }
  return ::GetOverlappedResult(pipe_, &overlapped, transferred, FALSE) != 0;
}

}  // namespace openvpn_flutter_windows
