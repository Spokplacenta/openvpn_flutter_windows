#include "management_password_file.h"

#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include <random>
#include <system_error>
#include <utility>
#include <vector>

namespace openvpn_flutter_windows {

namespace {

// 128 bits.
constexpr size_t kPasswordLength = 32;

#ifdef _WIN32
// The SID of the user the process runs as, as an SDDL string.
std::wstring CurrentUserSid() {
  HANDLE token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return L"";
  }
  DWORD size = 0;
  ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::vector<BYTE> buffer(size);
  std::wstring result;
  if (size > 0 && ::GetTokenInformation(token, TokenUser, buffer.data(), size,
                                        &size)) {
    const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
    LPWSTR text = nullptr;
    if (::ConvertSidToStringSidW(user->User.Sid, &text)) {
      result = text;
      ::LocalFree(text);
    }
  }
  ::CloseHandle(token);
  return result;
}

bool WriteRestrictedFile(const std::filesystem::path& path,
                         const std::string& content) {
  const std::wstring sid = CurrentUserSid();
  if (sid.empty()) {
    return false;
  }
  // Protected DACL (no inherited entry): full access for the user only.
  const std::wstring sddl = L"D:P(A;;FA;;;" + sid + L")";
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
          sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) {
    return false;
  }
  SECURITY_ATTRIBUTES attributes = {sizeof(attributes), descriptor, FALSE};
  const HANDLE file =
      ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
  ::LocalFree(descriptor);
  if (file == INVALID_HANDLE_VALUE) {
    return false;
  }
  DWORD written = 0;
  const bool ok = ::WriteFile(file, content.data(),
                              static_cast<DWORD>(content.size()), &written,
                              nullptr) &&
                  written == content.size();
  ::CloseHandle(file);
  return ok;
}
#else
bool WriteRestrictedFile(const std::filesystem::path& path,
                         const std::string& content) {
  const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (file < 0) {
    return false;
  }
  const bool ok = ::write(file, content.data(), content.size()) ==
                  static_cast<ssize_t>(content.size());
  ::close(file);
  return ok;
}
#endif

}  // namespace

std::string RandomHex(size_t length) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::random_device device;
  std::string text;
  text.reserve(length);
  while (text.size() < length) {
    unsigned int bits = device();
    for (int i = 0; i < 8 && text.size() < length; ++i) {
      text.push_back(kDigits[bits & 0xF]);
      bits >>= 4;
    }
  }
  return text;
}

std::optional<ManagementPasswordFile> ManagementPasswordFile::Create(
    const std::filesystem::path& directory) {
  std::filesystem::path path =
      directory / ("management-" + RandomHex(16) + ".pw");
  std::string password = RandomHex(kPasswordLength);
  // OpenVPN reads the first line of the file.
  if (!WriteRestrictedFile(path, password + "\n")) {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return std::nullopt;
  }
  return ManagementPasswordFile(std::move(path), std::move(password));
}

ManagementPasswordFile::~ManagementPasswordFile() { Remove(); }

ManagementPasswordFile::ManagementPasswordFile(
    ManagementPasswordFile&& other) noexcept
    : path_(std::exchange(other.path_, {})),
      password_(std::exchange(other.password_, {})) {}

ManagementPasswordFile& ManagementPasswordFile::operator=(
    ManagementPasswordFile&& other) noexcept {
  if (this != &other) {
    Remove();
    path_ = std::exchange(other.path_, {});
    password_ = std::exchange(other.password_, {});
  }
  return *this;
}

void ManagementPasswordFile::Remove() {
  if (!path_.empty()) {
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
    path_.clear();
  }
}

}  // namespace openvpn_flutter_windows
