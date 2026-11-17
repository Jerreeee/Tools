#pragma once
// The configuration file, .convention-check.yaml: where the project's files are, which rules are on and with which
// options, and how areas of the project (path prefixes) change them. A rule the file does not turn on is off.
#include "Yaml.h"

#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{

/// The name of the configuration file.
inline constexpr std::string_view CONFIG_FILE_NAME{".convention-check.yaml"};

/// A rule the tool knows: its id, what it checks, and its options ("name:kind ...", kind text, list or map).
struct RuleInfo
{
    std::string_view id{};
    std::string_view summary{};
    std::string_view options{};
};

/// Every rule, in the order --list-rules prints them.
std::span<const RuleInfo> AllRules();

/// One rule's settings: whether it is on, and its options as written in the configuration.
struct RuleSettings
{
    bool on{};
    std::map<std::string, YamlNode, std::less<>> options{};
};

/// The rules for one file: which are on, and their options. The default is every rule off.
class Rules final
{
public:
    Rules() = default;
    Rules(std::map<std::string, RuleSettings, std::less<>> settings, std::string documentName);

    bool On(std::string_view id) const;
    /// A text option, or `fallback` when it is not set.
    std::string Text(std::string_view id, std::string_view option, std::string_view fallback = {}) const;
    /// A list option (a single text counts as a list of one), empty when it is not set.
    std::vector<std::string> List(std::string_view id, std::string_view option) const;
    /// A map option of texts, in the order of the file, empty when it is not set.
    std::vector<std::pair<std::string, std::string>> Pairs(std::string_view id, std::string_view option) const;
    /// What follows the message of rule `id`: " (CONVENTIONS 2.6) [enums.enum-class]" (the part in parentheses
    /// when the rule has a `doc` section and the configuration names the document).
    std::string Suffix(std::string_view id) const;

private:
    const YamlNode* TryOption(std::string_view id, std::string_view option) const;

    std::map<std::string, RuleSettings, std::less<>> m_Settings{};
    std::string m_DocumentName{};
};

/// A loaded configuration.
class Config final
{
public:
    /// Reads and checks `file`: unknown keys, rules, options and values are errors.
    static std::expected<Config, std::string> Load(const std::filesystem::path& file);

    /// The project root: the configuration's directory, or the `root` it names.
    const std::filesystem::path& Root() const { return m_Root; }
    /// The project's directories, relative to the root: checked when no path is given, and read for the
    /// project's types and files.
    const std::vector<std::string>& Paths() const { return m_Paths; }
    /// Whether a directory of this name is never entered (dot directories never are).
    bool IsSkippedDir(std::string_view name) const;
    /// The file of the document the rules come from, for the summary line, or empty.
    const std::string& DocumentFile() const { return m_DocumentFile; }
    /// The indentation --fix writes inside new braces.
    int IndentWidth() const { return m_IndentWidth; }
    /// The rules for the file at `relative` (from the root, with '/'): the rules section, then every area whose
    /// path is a prefix of it, in the order of the file. An empty path gets the rules section alone.
    Rules For(std::string_view relative) const;

private:
    using Overrides = std::vector<std::pair<std::string, YamlNode>>;  // rule id -> on, off or options

    Config() = default;

    std::filesystem::path m_Root{};
    std::vector<std::string> m_Paths{};
    std::vector<std::string> m_SkipDirs{};
    std::string m_DocumentName{};
    std::string m_DocumentFile{};
    int m_IndentWidth{4};
    Overrides m_Rules{};
    std::vector<std::pair<std::string, Overrides>> m_Areas{};  // path prefix -> its overrides
};

/// The configuration file in `dir` or in the nearest directory above it, or nothing.
std::optional<std::filesystem::path> TryFindConfig(std::filesystem::path dir);

}  // namespace convention_check
