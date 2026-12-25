// NT path names and the host file system.
//
// Drive C: is the Windows root directory; drive Z: is the host's "/". NT paths such as
// \??\C:\Windows, \SystemRoot\System32 and \Device\HarddiskVolume1\... all resolve here.
// Lookups are case-insensitive, like NTFS, even though the host file system is not.
#pragma once
#include <string>

#include "nt.hpp"

namespace pn {

void fs_init(const std::string& root);
const std::string& fs_root();

enum class PathKind { File, Device, Unknown };

struct ResolvedPath {
    std::string host;       // host path; final component may not exist yet
    bool exists = false;
    bool parent_exists = false;
    std::u16string device;  // set for devices such as \Device\Null, CONOUT$
};

// Resolves an NT path. Returns OBJECT_PATH_SYNTAX_BAD / OBJECT_PATH_NOT_FOUND on failure.
NTSTATUS resolve_nt_path(const std::u16string& nt, ResolvedPath& out);
// "C:\\Windows\\System32\\x.dll" form of a host path, empty if outside any drive.
std::u16string host_to_dos(const std::string& host);
// \??\C:\... form of a DOS path.
inline std::u16string dos_to_nt(const std::u16string& dos) { return u"\\??\\" + dos; }

}  // namespace pn
