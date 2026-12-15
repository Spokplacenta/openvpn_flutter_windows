#include "management_password_file.h"

#include <random>
#include <system_error>
#include <utility>

#include "private_files.h"

namespace openvpn_flutter_windows {

namespace {

// 128 bits.
constexpr size_t kPasswordLength = 32;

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
  if (!WritePrivateFile(path, password + "\n")) {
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
