#pragma once
// The configuration file, .convention-check.yaml: where the project's files are, which rules are on and with which
// options, how areas of the project (path prefixes) change them, and which sizes over the limits it allows. A rule
// the file does not turn on is off.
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

/// What a size allowance is for: a whole file, a function, or a class (or struct or union).
enum class SizeKind
{
    File,
    Function,
    Class,
};

/// An entry of `size-allowances`: a file, function or class whose size the owner allows over a limit of the sizes
/// rules. `sizes` holds the measures it allows and how far (lines and nesting for a function, functions and data
/// for a class, lines for a file); a measure it does not name keeps the limit. Code within an approved allowance is
/// not reported; any other listed code over a limit is a warning, not an error.
struct SizeAllowance
{
    std::string path{};  // relative to the root, with '/'
    SizeKind kind{};
    std::string name{};  // the function or class as convention_check names it; empty for a file
    std::vector<std::pair<std::string, int>> sizes{};
    std::string reason{};
    bool approved{};
    int line{};  // in the configuration
};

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
    /// The project's directories, relative to the root: checked when no path is given.
    const std::vector<std::string>& Paths() const { return m_Paths; }
    /// The directories whose files and types the rules know about (`read`; without it the checked `paths`).
    const std::vector<std::string>& ReadPaths() const { return m_ReadPaths.empty() ? m_Paths : m_ReadPaths; }
    /// Whether a directory is never entered: a `skip` pattern without '/' matches its name, one with '/' its path
    /// from the root (`relative`). Dot directories never are.
    bool IsSkippedDir(std::string_view name, std::string_view relative) const;
    /// Whether the file is a header: its extension is one of `extensions.headers`.
    bool IsHeader(const std::filesystem::path& path) const;
    /// Whether the file is checked at all: a header or a source (`extensions.sources`).
    bool IsChecked(const std::filesystem::path& path) const;
    /// The header extensions, in the order of the configuration (".h").
    const std::vector<std::string>& HeaderExtensions() const { return m_HeaderExtensions; }
    /// The file of the document the rules come from, for the summary line, or empty.
    const std::string& DocumentFile() const { return m_DocumentFile; }
    /// The sizes the owner allows over the limits (`size-allowances`), in the order of the file.
    const std::vector<SizeAllowance>& SizeAllowances() const { return m_SizeAllowances; }
    /// The indentation --fix writes inside new braces: spaces, or a tab.
    const std::string& Indent() const { return m_Indent; }
    /// The rules for the file at `relative` (from the root, with '/'): the rules section, then every area whose
    /// path pattern matches leading folders of it (MatchedPrefix), in the order of the file. An empty path gets the
    /// rules section alone.
    Rules For(std::string_view relative) const;

private:
    using Overrides = std::vector<std::pair<std::string, YamlNode>>;  // rule id -> on, off or options

    Config() = default;

    std::filesystem::path m_Root{};
    std::vector<std::string> m_Paths{};
    std::vector<std::string> m_ReadPaths{};
    std::vector<std::string> m_SkipDirs{};
    std::vector<std::string> m_HeaderExtensions{".h", ".hh", ".hpp", ".hxx"};
    std::vector<std::string> m_SourceExtensions{".cpp", ".cc", ".cxx"};
    std::string m_DocumentName{};
    std::string m_DocumentFile{};
    std::string m_Indent{"    "};
    Overrides m_Rules{};
    std::vector<std::pair<std::string, Overrides>> m_Areas{};  // path pattern -> its overrides
    std::vector<SizeAllowance> m_SizeAllowances{};
};

/// The configuration file in `dir` or in the nearest directory above it, or nothing.
std::optional<std::filesystem::path> TryFindConfig(std::filesystem::path dir);

}  // namespace convention_check
