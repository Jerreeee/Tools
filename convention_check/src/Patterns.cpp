#include "Patterns.h"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace convention_check
{
namespace
{

constexpr std::string_view CASES[]{"PascalCase", "camelCase", "snake_case", "UPPER_SNAKE_CASE"};

bool IsUpper(char c) { return c >= 'A' && c <= 'Z'; }
bool IsLower(char c) { return c >= 'a' && c <= 'z'; }
bool IsDigitChar(char c) { return c >= '0' && c <= '9'; }

// The case part of a style ("PascalCase" of "m_PascalCase"), or empty.
std::string_view CaseOf(std::string_view style)
{
    for (const std::string_view name : CASES)
        if (style.ends_with(name))
            return name;
    return {};
}

bool MatchesCase(std::string_view name, std::string_view nameCase)
{
    if (name.empty())
        return false;
    const auto all = [&](auto allowed) { return std::all_of(name.begin() + 1, name.end(), allowed); };
    const auto alnum = [](char c) { return IsUpper(c) || IsLower(c) || IsDigitChar(c); };
    if (nameCase == "PascalCase")
        return IsUpper(name.front()) && all(alnum);
    if (nameCase == "camelCase")
        return IsLower(name.front()) && all(alnum);
    if (nameCase == "snake_case")
        return IsLower(name.front()) && all([](char c) { return IsLower(c) || IsDigitChar(c) || c == '_'; });
    if (nameCase == "UPPER_SNAKE_CASE")
        return IsUpper(name.front()) && all([](char c) { return IsUpper(c) || IsDigitChar(c) || c == '_'; });
    return false;
}

}  // namespace

bool MatchesGlob(std::string_view pattern, std::string_view text)
{
    const std::size_t star{pattern.find('*')};
    if (star == std::string_view::npos)
        return pattern == text;
    const std::string_view head{pattern.substr(0, star)};
    if (!text.starts_with(head))
        return false;
    const std::string_view rest{pattern.substr(star + 1)};
    for (std::size_t from{head.size()}; from <= text.size(); ++from)
        if (MatchesGlob(rest, text.substr(from)))
            return true;
    return false;
}

bool IsNameStyle(std::string_view style) { return !CaseOf(style).empty(); }

bool MatchesNameStyle(std::string_view name, std::string_view style)
{
    const std::string_view nameCase{CaseOf(style)};
    const std::string_view prefix{style.substr(0, style.size() - nameCase.size())};
    return name.starts_with(prefix) && MatchesCase(name.substr(prefix.size()), nameCase);
}

}  // namespace convention_check
