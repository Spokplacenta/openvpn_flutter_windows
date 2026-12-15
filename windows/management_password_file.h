// The password file of openvpn's `--management 127.0.0.1 <port> <file>`: a
// random password, in a file of the data folder that only the current user
// can read, deleted when the object goes away (when the connection stops).

#ifndef OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_PASSWORD_FILE_H_
#define OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_PASSWORD_FILE_H_

#include <filesystem>
#include <optional>
#include <string>

namespace openvpn_flutter_windows {

class ManagementPasswordFile {
 public:
  // Creates a new file with a random name in |directory|, which must exist.
  // On Windows its DACL is protected (no inheritance) and grants access to
  // the current user only; elsewhere its mode is 0600. nullopt on failure.
  static std::optional<ManagementPasswordFile> Create(
      const std::filesystem::path& directory);

  ~ManagementPasswordFile();
  ManagementPasswordFile(ManagementPasswordFile&& other) noexcept;
  ManagementPasswordFile& operator=(ManagementPasswordFile&& other) noexcept;
  ManagementPasswordFile(const ManagementPasswordFile&) = delete;
  ManagementPasswordFile& operator=(const ManagementPasswordFile&) = delete;

  const std::filesystem::path& path() const { return path_; }
  // Never log it.
  const std::string& password() const { return password_; }

  // Deletes the file now.
  void Remove();

 private:
  ManagementPasswordFile(std::filesystem::path path, std::string password)
      : path_(std::move(path)), password_(std::move(password)) {}

  std::filesystem::path path_;
  std::string password_;
};

// A random lower-case hexadecimal string of |length| characters.
std::string RandomHex(size_t length);

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_MANAGEMENT_PASSWORD_FILE_H_
