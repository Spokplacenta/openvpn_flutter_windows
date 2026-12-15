#include "private_files.h"

#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <system_error>
#include <vector>

namespace openvpn_flutter_windows {

namespace {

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

// A security descriptor from |sddl|, freed with LocalFree; null on failure.
PSECURITY_DESCRIPTOR Descriptor(const std::wstring& sddl) {
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
          sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) {
    return nullptr;
  }
  return descriptor;
}
#endif

bool WriteNewFile(const std::filesystem::path& path,
                  const std::string& content) {
#ifdef _WIN32
  const std::wstring sid = CurrentUserSid();
  if (sid.empty()) {
    return false;
  }
  // Protected DACL (no inherited entry): full access for the user only.
  PSECURITY_DESCRIPTOR descriptor = Descriptor(L"D:P(A;;FA;;;" + sid + L")");
  if (descriptor == nullptr) {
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
  if (!ok) {
    ::DeleteFileW(path.c_str());
  }
  return ok;
#else
  const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (file < 0) {
    return false;
  }
  const bool ok = ::write(file, content.data(), content.size()) ==
                  static_cast<ssize_t>(content.size());
  ::close(file);
  if (!ok) {
    ::unlink(path.c_str());
  }
  return ok;
#endif
}

}  // namespace

bool WritePrivateFile(const std::filesystem::path& path,
                      const std::string& content) {
  // CREATE_NEW and O_EXCL never open an existing file; a file this call
  // created but could not fill is deleted.
  return WriteNewFile(path, content);
}

bool CreatePrivateDirectory(const std::filesystem::path& path) {
  std::error_code error;
  if (std::filesystem::is_directory(path, error)) {
    return true;
  }
  if (path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path(), error);
  }
#ifdef _WIN32
  const std::wstring sid = CurrentUserSid();
  if (sid.empty()) {
    return false;
  }
  // OI and CI: files and folders created inside inherit both entries.
  PSECURITY_DESCRIPTOR descriptor =
      Descriptor(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;" + sid + L")");
  if (descriptor == nullptr) {
    return false;
  }
  SECURITY_ATTRIBUTES attributes = {sizeof(attributes), descriptor, FALSE};
  ::CreateDirectoryW(path.c_str(), &attributes);
  ::LocalFree(descriptor);
#else
  ::mkdir(path.c_str(), 0700);
#endif
  return std::filesystem::is_directory(path, error);
}

}  // namespace openvpn_flutter_windows
