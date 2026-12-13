#pragma once
// Name patterns of the configuration: wildcards ("ECS_*", "build*") and naming styles ("m_PascalCase").
#include <string_view>

namespace convention_check
{

/// Whether `text` matches `pattern`, in which `*` stands for any run of characters (also none).
bool MatchesGlob(std::string_view pattern, std::string_view text);

/// How many leading folders of `path` (relative, with '/') the path pattern matches, or -1 when it matches none.
/// A pattern is folder names separated by '/', in which `*` stands for any run of characters within one name and a
/// whole `**` for any number of folders: "tests" matches tests/x.cpp (1), "*/tests" matches game/tests/x.cpp (2),
/// "**/tests" any tests folder at any depth.
int MatchedPrefix(std::string_view pattern, std::string_view path);

/// Whether `style` is a naming style: an optional prefix followed by PascalCase, camelCase, snake_case or
/// UPPER_SNAKE_CASE ("m_PascalCase", "s_camelCase").
bool IsNameStyle(std::string_view style);

/// Whether `name` follows the naming style `style` (IsNameStyle). PascalCase and camelCase have no underscores.
bool MatchesNameStyle(std::string_view name, std::string_view style);

}  // namespace convention_check
