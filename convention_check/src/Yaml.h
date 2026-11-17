#pragma once
// The subset of YAML the configuration file uses: block maps and lists by indentation, flow lists `[a, b]` and
// flow maps `{key: value}` (also spread over several lines), plain, 'single' and "double" quoted scalars, and
// `#` comments. Every scalar is text; anchors, tags, multi-document files and block scalars are not supported.
#include <expected>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

enum class YamlKind
{
    Scalar,
    List,
    Map,
};

/// One value of a YAML document, with the line it starts on (from 1).
struct YamlNode
{
    YamlKind kind{};
    std::string text{};  // Scalar
    std::vector<YamlNode> items{};  // List; Map: the values, in the order of the file
    std::vector<std::string> keys{};  // Map: the key of each value in items
    int line{};

    /// A map's keys with their values: `for (const auto& [key, value] : node.Entries())`.
    auto Entries() const { return std::views::zip(keys, items); }

    /// The value of `key` in a map, or nothing (also for a scalar or a list).
    const YamlNode* TryFind(std::string_view key) const;
};

/// Parses `text`. The error names the line: "line 12: ...".
std::expected<YamlNode, std::string> ParseYaml(std::string_view text);

}  // namespace convention_check
