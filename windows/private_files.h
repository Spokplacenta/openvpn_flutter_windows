// Files and folders that only the current user can read: the data folder of
// the plugin, the configuration given to `connect` and the management
// password file. Portable C++17: a protected DACL on Windows, mode 0600/0700
// elsewhere.

#ifndef OPENVPN_FLUTTER_WINDOWS_PRIVATE_FILES_H_
#define OPENVPN_FLUTTER_WINDOWS_PRIVATE_FILES_H_

#include <filesystem>
#include <string>

namespace openvpn_flutter_windows {

// Creates |path| (a new file, never an existing one) with |content|.
// On Windows its DACL is protected (no inheritance) and has one entry: full
// access for the current user. Elsewhere its mode is 0600. On failure,
// nothing is left behind.
bool WritePrivateFile(const std::filesystem::path& path,
                      const std::string& content);

// Creates |path| and its missing parents. The last folder, when this call
// creates it, gets a protected DACL with full access for the current user
// and for SYSTEM (the Interactive Service), inherited by its content; mode
// 0700 elsewhere. A folder that already exists keeps its permissions.
// Returns whether the folder exists afterwards.
bool CreatePrivateDirectory(const std::filesystem::path& path);

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_PRIVATE_FILES_H_
