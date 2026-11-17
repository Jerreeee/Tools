#include "Config.h"

#include "Patterns.h"
#include "Yaml.h"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

constexpr RuleInfo RULES[]{
    {"braces.if", "an if or else body has braces exactly when it is more than one plain statement", ""},
    {"braces.loop",
     "a loop body has braces exactly when it is more than one plain statement (an if or loop inside "
     "counts by its own body)",
     ""},
    {"braces.do", "a do loop always has braces", ""},
    {"preprocessor.no-define-ndebug", "no #define or #undef of NDEBUG: the build type sets it", ""},
    {"preprocessor.conditions", "#if and friends test only the allowed macros", "allowed:list"},
    {"preprocessor.pragma-once-only", "no #pragma other than once", ""},
    {"portability.os-headers", "no OS headers or intrinsics headers (<windows.h>, <unistd.h>, <sys/...>, ...)", ""},
    {"portability.platform-macros", "no compiler, platform or architecture macros (_WIN32, __GNUC__, ...) or asm", ""},
    {"literals.digit-around-point", "a literal with a point has a digit on both sides of it (1.0f, 0.5)", ""},
    {"casts.no-c-style", "no C-style casts between arithmetic types: float(x) or a named cast", ""},
    {"enums.enum-class", "enum class, not a plain enum", ""},
    {"memory.no-naked-new", "no naked new: a value or std::make_unique", ""},
    {"memory.no-naked-delete", "no naked delete: an owner frees", ""},
    {"errors.no-throw", "no throw (a rethrow, `throw;`, is fine); `instead` says what to do", "instead:text"},
    {"const.west", "const before the type: const T&, not T const&", ""},
    {"const.no-top-level-pointer", "no top-level const pointers (T* const)", ""},
    {"attributes.allowed", "only the allowed attributes", "allowed:list"},
    {"lambdas.no-copy-capture-default", "no [=] capture", ""},
    {"names.no-void-cast", "no (void)name; to silence a warning", ""},
    {"types.not-on-one-line", "a type definition is not written on one line", ""},
    {"structs.plain-data", "a struct has no private or protected members", ""},
    {"comments.no-tool-hints", "no comments that steer a tool (NOLINT, IWYU pragma, clang-format off)", ""},
    {"comments.no-brief", "no @brief: the first sentence is the brief", ""},
    {"comments.doxygen-at", "Doxygen commands use @, not a backslash", ""},
    {"comments.no-document-references",
     "comments do not refer to documents: `paths` are texts that name one, "
     "`numbered` words that name one when a number follows",
     "paths:list numbered:list"},
    {"init.missing", "a variable or data member has an initialiser: x{}", ""},
    {"init.braces", "initialisation with braces: x{value}, not = or (); a zero is {}", ""},
    {"init.auto-equals", "an auto variable is initialised with =", ""},
    {"members.one-per-declaration", "one data member per declaration", ""},
    {"members.naming", "the naming style of data members, by keyword: `class`, `struct` (\"m_PascalCase\")",
     "class:text struct:text"},
    {"functions.try",
     "a function named with `prefix` (Try) returns a pointer, std::optional, a smart pointer or "
     "a type named with one of `maybe-type-prefixes`",
     "prefix:text maybe-type-prefixes:list"},
    {"functions.get", "a function named with `prefix` (Get) is named after a type of the project", "prefix:text"},
    {"functions.noexcept", "noexcept only on move constructors, move assignment, swap and std::hash", ""},
    {"classes.final", "a class that nothing derives from and that has no virtual functions is final", ""},
    {"classes.member-order",
     "the order of members in a section: `first` (names that always lead), and the order "
     "for `class` and `struct` of types, constants, constructors, methods, data",
     "first:list class:list struct:list"},
    {"classes.public-first", "the public section comes first", ""},
    {"files.name-case", "the naming style of file names (`case`, \"PascalCase\")", "case:text"},
    {"files.pragma-once", "a header starts with #pragma once", ""},
    {"includes.own-header-first", "a source includes its own header first", ""},
    {"includes.modules",
     "module x keeps public headers in x/include/x/: those are included as \"x/Name.h\", "
     "every other project header by its name from the file next to it, nothing of the project "
     "in <>; `unscoped` headers come from an include path by their name",
     "unscoped:list"},
    {"namespaces.by-directory",
     "the namespace of each top directory (`directories`: dir -> pattern) or file name "
     "(`files`); anonymous namespaces and std are always allowed",
     "directories:map files:map"},
    {"namespaces.no-anonymous-in-header", "no anonymous namespace in a header", ""},
    {"namespaces.no-using-std-in-header", "no using namespace std in a header", ""},
};

constexpr std::string_view MEMBER_GROUPS[]{"types", "constants", "constructors", "methods", "data"};

const RuleInfo* TryRule(std::string_view id)
{
    const auto found = std::find_if(std::begin(RULES), std::end(RULES), [&](const RuleInfo& r) { return r.id == id; });
    return found == std::end(RULES) ? nullptr : &*found;
}

// The kind of option `name` of `rule` ("text", "list", "map"), or empty when the rule has no such option.
std::string_view OptionKind(const RuleInfo& rule, std::string_view name)
{
    if (name == "doc")
        return "text";
    std::string_view rest{rule.options};
    while (!rest.empty())
    {
        const std::size_t space{rest.find(' ')};
        const std::string_view option{rest.substr(0, space)};
        rest = space == std::string_view::npos ? std::string_view{} : rest.substr(space + 1);
        const std::size_t colon{option.find(':')};
        if (option.substr(0, colon) == name)
            return option.substr(colon + 1);
    }
    return {};
}

std::string At(const YamlNode& node) { return "line " + std::to_string(node.line) + ": "; }

bool IsSwitch(const YamlNode& node)
{
    return node.kind == YamlKind::Scalar &&
           (node.text == "on" || node.text == "off" || node.text == "true" || node.text == "false");
}

std::vector<std::string> Texts(const YamlNode& node)
{
    if (node.kind == YamlKind::Scalar)
        return {node.text};
    std::vector<std::string> out{};
    for (const YamlNode& item : node.items)
        out.push_back(item.text);
    return out;
}

// What is wrong with the values of a rule's options beyond their kind, or nothing.
std::optional<std::string> CheckValues(std::string_view id, const YamlNode& options)
{
    for (const auto& [name, value] : options.Entries())
    {
        const bool style{(id == "members.naming" && (name == "class" || name == "struct")) ||
                         (id == "files.name-case" && name == "case")};
        if (style && !IsNameStyle(value.text))
            return At(value) + "'" + value.text +
                   "' is not a naming style (a prefix and PascalCase, camelCase, snake_case or UPPER_SNAKE_CASE)";
        if (id == "classes.member-order" && (name == "class" || name == "struct"))
        {
            std::vector<std::string> order{Texts(value)};
            std::vector<std::string> groups{std::begin(MEMBER_GROUPS), std::end(MEMBER_GROUPS)};
            std::sort(order.begin(), order.end());
            std::sort(groups.begin(), groups.end());
            if (order != groups)
                return At(value) + "the order lists each of types, constants, constructors, methods, data once";
        }
    }
    return std::nullopt;
}

// Checks one rule entry: `id: on`, `id: off` or `id: {option: value, ...}`.
std::optional<std::string> CheckOverride(const std::string& id, const YamlNode& value)
{
    const RuleInfo* rule{TryRule(id)};
    if (rule == nullptr)
        return At(value) + "unknown rule '" + id + "' (convention_check --list-rules lists them)";
    if (IsSwitch(value))
        return std::nullopt;
    if (value.kind != YamlKind::Map)
        return At(value) + id + ": write on, off or a map of options";
    for (const auto& [name, option] : value.Entries())
    {
        const std::string_view kind{OptionKind(*rule, name)};
        if (kind.empty())
            return At(option) + id + " has no option '" + name + "'";
        // a list's items or a map's values
        const bool scalars{std::all_of(option.items.begin(), option.items.end(),
                                       [](const YamlNode& n) { return n.kind == YamlKind::Scalar; })};
        const bool ok{(kind == "text" && option.kind == YamlKind::Scalar) ||
                      (kind == "list" && option.kind != YamlKind::Map && scalars) ||
                      (kind == "map" && option.kind == YamlKind::Map && scalars)};
        if (!ok)
            return At(option) + id + "." + name + " is a " + std::string{kind} + (kind == "text" ? "" : " of texts");
    }
    return CheckValues(id, value);
}

std::expected<std::vector<std::pair<std::string, YamlNode>>, std::string> ReadOverrides(const YamlNode& node,
                                                                                        std::string_view what)
{
    if (node.kind != YamlKind::Map)
        return std::unexpected{At(node) + std::string{what} + " is a map of rule ids"};
    for (const auto& [id, value] : node.Entries())
        if (std::optional<std::string> error{CheckOverride(id, value)})
            return std::unexpected{*error};
    std::vector<std::pair<std::string, YamlNode>> out{};
    for (const auto& [id, value] : node.Entries())
        out.emplace_back(id, value);
    return out;
}

void Apply(std::map<std::string, RuleSettings, std::less<>>& settings, const std::string& id, const YamlNode& value)
{
    RuleSettings& rule{settings[id]};
    if (IsSwitch(value))
    {
        rule.on = value.text == "on" || value.text == "true";
        return;
    }
    rule.on = true;
    for (const auto& [name, option] : value.Entries())
        rule.options.insert_or_assign(name, option);
}

}  // namespace

std::span<const RuleInfo> AllRules() { return RULES; }

Rules::Rules(std::map<std::string, RuleSettings, std::less<>> settings, std::string documentName)
    : m_Settings{std::move(settings)}, m_DocumentName{std::move(documentName)}
{}

bool Rules::On(std::string_view id) const
{
    const auto found = m_Settings.find(id);
    return found != m_Settings.end() && found->second.on;
}

const YamlNode* Rules::TryOption(std::string_view id, std::string_view option) const
{
    const auto rule = m_Settings.find(id);
    if (rule == m_Settings.end())
        return nullptr;
    const auto found = rule->second.options.find(option);
    return found == rule->second.options.end() ? nullptr : &found->second;
}

std::string Rules::Text(std::string_view id, std::string_view option, std::string_view fallback) const
{
    const YamlNode* node{TryOption(id, option)};
    return node == nullptr ? std::string{fallback} : node->text;
}

std::vector<std::string> Rules::List(std::string_view id, std::string_view option) const
{
    const YamlNode* node{TryOption(id, option)};
    return node == nullptr ? std::vector<std::string>{} : Texts(*node);
}

std::vector<std::pair<std::string, std::string>> Rules::Pairs(std::string_view id, std::string_view option) const
{
    std::vector<std::pair<std::string, std::string>> out{};
    if (const YamlNode* node{TryOption(id, option)})
    {
        for (const auto& [key, value] : node->Entries())
            out.emplace_back(key, value.text);
    }
    return out;
}

std::string Rules::Suffix(std::string_view id) const
{
    const std::string doc{Text(id, "doc")};
    std::string out{};
    if (!doc.empty() && !m_DocumentName.empty())
        out = " (" + m_DocumentName + " " + doc + ")";
    return out + " [" + std::string{id} + "]";
}

std::expected<Config, std::string> Config::Load(const std::filesystem::path& file)
{
    const std::string where{file.generic_string() + ": "};
    const std::ifstream in{file, std::ios::binary};
    if (!in)
        return std::unexpected{where + "cannot read the file"};
    std::ostringstream text{};
    text << in.rdbuf();
    const std::expected<YamlNode, std::string> yaml{ParseYaml(text.str())};
    if (!yaml)
        return std::unexpected{where + yaml.error()};
    if (yaml->kind != YamlKind::Map)
        return std::unexpected{where + "the file is a map (root, paths, skip, document, fix, rules, areas)"};

    Config config{};
    std::error_code ec{};
    const std::filesystem::path dir{std::filesystem::absolute(file, ec).parent_path()};
    config.m_Root = dir;
    for (const auto& [key, value] : yaml->Entries())
    {
        const bool scalar{value.kind == YamlKind::Scalar};
        if (key == "root" && scalar)
            config.m_Root = std::filesystem::weakly_canonical(dir / value.text, ec);
        else if (key == "paths" && value.kind != YamlKind::Map)
            config.m_Paths = Texts(value);
        else if (key == "skip" && value.kind != YamlKind::Map)
            config.m_SkipDirs = Texts(value);
        else if (key == "document" && value.kind == YamlKind::Map)
        {
            for (const auto& [field, text] : value.Entries())
            {
                if (field == "name")
                    config.m_DocumentName = text.text;
                else if (field == "file")
                    config.m_DocumentFile = text.text;
                else
                    return std::unexpected{where + At(text) + "document has name and file"};
            }
        }
        else if (key == "fix" && value.kind == YamlKind::Map)
        {
            const YamlNode* indent{value.TryFind("indent")};
            if (indent == nullptr || value.keys.size() != 1 || indent->text.empty() ||
                !std::all_of(indent->text.begin(), indent->text.end(), [](char c) { return c >= '0' && c <= '9'; }))
                return std::unexpected{where + At(value) + "fix has indent: a number of spaces"};
            config.m_IndentWidth = std::stoi(indent->text);
        }
        else if (key == "rules")
        {
            std::expected<Overrides, std::string> rules{ReadOverrides(value, "rules")};
            if (!rules)
                return std::unexpected{where + rules.error()};
            config.m_Rules = std::move(*rules);
        }
        else if (key == "areas" && value.kind == YamlKind::Map)
        {
            for (const auto& [prefix, overrides] : value.Entries())
            {
                std::expected<Overrides, std::string> area{ReadOverrides(overrides, "an area")};
                if (!area)
                    return std::unexpected{where + area.error()};
                config.m_Areas.emplace_back(prefix, std::move(*area));
            }
        }
        else
            return std::unexpected{where + At(value) + "unknown or malformed key '" + key +
                                   "' (root: text, paths: list, skip: list, document: map, fix: map, rules: map, "
                                   "areas: map)"};
    }
    return config;
}

bool Config::IsSkippedDir(std::string_view name) const
{
    if (name.starts_with(".") && name != "." && name != "..")
        return true;
    return std::any_of(m_SkipDirs.begin(), m_SkipDirs.end(),
                       [&](const std::string& pattern) { return MatchesGlob(pattern, name); });
}

Rules Config::For(std::string_view relative) const
{
    std::map<std::string, RuleSettings, std::less<>> settings{};
    for (const auto& [id, value] : m_Rules)
        Apply(settings, id, value);
    if (!relative.empty())
    {
        for (const auto& [prefix, overrides] : m_Areas)
        {
            const bool inside{relative == prefix || (relative.starts_with(prefix) && relative.size() > prefix.size() &&
                                                     relative[prefix.size()] == '/')};
            if (!inside)
                continue;
            for (const auto& [id, value] : overrides)
                Apply(settings, id, value);
        }
    }
    return Rules{std::move(settings), m_DocumentName};
}

std::optional<std::filesystem::path> TryFindConfig(std::filesystem::path dir)
{
    std::error_code ec{};
    dir = std::filesystem::absolute(dir, ec);
    while (true)
    {
        const std::filesystem::path candidate{dir / CONFIG_FILE_NAME};
        if (std::filesystem::is_regular_file(candidate, ec))
            return candidate;
        if (!dir.has_parent_path() || dir.parent_path() == dir)
            return std::nullopt;
        dir = dir.parent_path();
    }
}

}  // namespace convention_check
