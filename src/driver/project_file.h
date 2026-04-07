#ifndef SAIL_DRIVER_PROJECT_FILE_H
#define SAIL_DRIVER_PROJECT_FILE_H

#include <string>
#include <vector>

namespace sail {

// Parse a Sail .sail_project file and return the flat list of .sail file
// paths in dependency-respecting order. Paths are resolved relative to the
// project file's directory. Returns true on success.
bool parse_project_file(const std::string &path, std::vector<std::string> *out,
                        std::string *error);

}  // namespace sail

#endif
