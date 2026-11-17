#pragma once
// The rules about a file as a whole: its name, `#pragma once`, which header comes first, how headers are included
// and which namespace its code is in (files.*, includes.*, namespaces.*).
#include "Config.h"
#include "Tokens.h"
#include "Violation.h"

#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

/// The project's source files, as paths relative to the project root with '/' ("lib/src/Widget.cpp").
struct ProjectFiles
{
    std::set<std::string, std::less<>> paths{};
    std::set<std::string, std::less<>> headerNames{};  // file names of all the project's headers ("Widget.h")
    std::set<std::string, std::less<>> scopes{};  // the x of every x/include/x/ ("lib")
};

/// The file rules that `rules` turns on for the file at `path` (relative to the project root, with '/').
std::vector<Violation> CheckFileRules(std::string_view path, const std::vector<Token>& code, const ProjectFiles& files,
                                      const Rules& rules);

}  // namespace convention_check
