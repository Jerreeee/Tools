#pragma once
// The rules about a file as a whole: its name, `#pragma once`, which header comes first, how headers are included
// and which namespace its code is in (files.*, includes.*, namespaces.*).
#include "Config.h"
#include "Tokens.h"
#include "Violation.h"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

/// What the file rules know about the project's files, with paths relative to the project root and '/'.
struct ProjectFiles
{
    std::set<std::string, std::less<>> paths{};  // every file ("lib/src/Widget.cpp")
    std::set<std::string, std::less<>> headerNames{};  // the file names of all the headers ("Widget.h")
    std::map<std::string, std::string, std::less<>> modules{};  // scope -> module directory ("net" -> "libs/net")
    std::string includeDir{"include"};  // a module's public headers are in <module>/<includeDir>/<scope>/
    std::string sourceDir{"src"};  // and the rest in <module>/<sourceDir>/
    std::vector<std::string> headerExtensions{".h"};
};

/// The file rules that `rules` turns on for the file at `path` (relative to the project root, with '/').
std::vector<Violation> CheckFileRules(std::string_view path, const std::vector<Token>& code, const ProjectFiles& files,
                                      const Rules& rules);

}  // namespace convention_check
