#pragma once
// The rules about a file as a whole: its name, `#pragma once`, which header comes first, how headers are included
// (CONVENTIONS 2.10, 3.6) and which namespace its code is in (2.7, 7).
#include "Tokens.h"
#include "Violation.h"

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

/// The project's source files, as paths relative to the repository root with '/' ("game/src/Units.cpp").
struct ProjectFiles
{
    std::set<std::string, std::less<>> paths{};
    std::set<std::string, std::less<>> headerNames{};  // file names of all the project's headers ("Units.h")
    std::set<std::string, std::less<>> scopes{};  // the x of every x/include/x/ ("ecs", "game")
};

/// The file rules for the file at `path` (relative to the repository root, with '/').
std::vector<Violation> CheckFileRules(std::string_view path, const std::vector<Token>& code, const ProjectFiles& files);

}  // namespace convention_check
