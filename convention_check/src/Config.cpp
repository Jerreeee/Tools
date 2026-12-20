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
    {"braces.if",
     "an if or else body has braces when it is more than one plain statement; `style`: as-needed "
     "(and no braces otherwise, the default) or always",
     "style:text"},
    {"braces.loop",
     "a loop body has braces when it is more than one plain statement (an if or loop inside counts by "
     "its own body); `style`: as-needed (and no braces otherwise, the default) or always",
     "style:text"},
    {"braces.do", "a do loop always has braces", ""},
    {"preprocessor.no-define-ndebug", "no #define or #undef of NDEBUG: the build type sets it", ""},
    {"preprocessor.conditions", "#if and friends test only the `allowed` macros (patterns: NDEBUG, PROJ_*)",
     "allowed:list"},
    {"preprocessor.pragma-once-only", "no #pragma other than once", ""},
    {"portability.os-headers",
     "no OS headers or intrinsics headers (<windows.h>, <unistd.h>, <sys/...>, ...), and "
     "none of the patterns in `also`",
     "also:list"},
    {"portability.platform-macros",
     "no compiler, platform or architecture macros (_WIN32, __GNUC__, ...) or asm, "
     "and none of the names (patterns) in `also`",
     "also:list"},
    {"literals.digit-around-point", "a literal with a point has a digit on both sides of it (1.0f, 0.5)", ""},
    {"casts.no-c-style", "no C-style casts between arithmetic types: float(x) or a named cast", ""},
    {"enums.enum-class", "enum class, not a plain enum", ""},
    {"memory.no-naked-new", "no naked new: a value or std::make_unique", ""},
    {"memory.no-naked-delete", "no naked delete: an owner frees", ""},
    {"errors.no-throw", "no throw (a rethrow, `throw;`, is fine); `instead` says what to do", "instead:text"},
    {"const.side", "the side of const: `side` west (const T&, the default) or east (T const&)", "side:text"},
    {"const.no-top-level-pointer", "no top-level const pointers (T* const)", ""},
    {"attributes.allowed", "only the `allowed` attributes (patterns: noreturn, gnu::*), every one in [[a, b]]",
     "allowed:list"},
    {"lambdas.no-copy-capture-default", "no [=] capture", ""},
    {"names.no-void-cast", "no (void)name; to silence a warning", ""},
    {"types.not-on-one-line",
     "a type definition is not written on one line; an empty type (struct Tag {};) is an error too unless `empty` is "
     "allowed (error, the default, or allowed)",
     "empty:text"},
    {"structs.plain-data", "a struct has no private or protected members", ""},
    {"comments.no-tool-hints", "no comments that steer a tool (NOLINT, IWYU pragma, clang-format off)", ""},
    {"comments.no-brief", "no brief tag: the first sentence is the brief", ""},
    {"comments.doxygen-style", "how Doxygen commands are written: `style` at (@param, the default) or backslash",
     "style:text"},
    {"comments.no-document-references",
     "comments do not refer to documents: `paths` are texts that name one, `numbered` words that name one when a "
     "number follows",
     "paths:list numbered:list"},
    {"init.missing", "a variable or data member has an initialiser: x{}", ""},
    {"init.braces",
     "initialisation with braces: x{value}, not = or (); a zero is {}, except for names in the "
     "naming style `explicit-zero-names` (UPPER_SNAKE_CASE)",
     "explicit-zero-names:text"},
    {"init.auto-equals", "an auto variable is initialised with =", ""},
    {"members.one-per-declaration", "one data member per declaration", ""},
    {"members.naming", "the naming style of data members, by keyword: `class`, `struct` (\"m_PascalCase\")",
     "class:text struct:text"},
    {"names.pointer-suffix",
     "the name of a raw pointer (member, variable, parameter) ends with `suffix` (Ptr, the default); not for "
     "constants, arrays, function pointers or pointers to the `exempt` types (patterns: char)",
     "suffix:text exempt:list"},
    {"functions.try",
     "a function named with `prefix` (Try) returns a pointer or one of `maybe-types` (patterns, "
     "plain or template names; by default optional, unique_ptr, shared_ptr)",
     "prefix:text maybe-types:list"},
    {"functions.get", "a function named with `prefix` (Get) is named after a type of the project", "prefix:text"},
    {"functions.noexcept",
     "noexcept only on the `allowed` functions: move-constructor, move-assignment, destructor, "
     "hash (std::hash's call operator) or function names; by default the moves, swap and hash",
     "allowed:list"},
    {"classes.final",
     "a type that nothing derives from and that has no virtual functions is final, for the "
     "`keywords` (class, struct; by default class)",
     "keywords:list"},
    {"classes.member-order",
     "the order of members in a section: `first` (names that always lead), and the order for `class` and `struct` "
     "of types, constants, constructors, methods, data",
     "first:list class:list struct:list"},
    {"classes.friends-first",
     "friend declarations that grant access (not hidden friends, which have a body or are defaulted) open the type, "
     "in a private section",
     ""},
    {"classes.public-first", "the public section comes first, after the friends of classes.friends-first", ""},
    {"files.name-case",
     "the naming style of file names up to their first '.' (`case`, \"PascalCase\"), except the "
     "names that match one of `exceptions` (patterns: main.cpp)",
     "case:text exceptions:list"},
    {"files.pragma-once", "a header starts with #pragma once", ""},
    {"includes.own-header-first", "a source includes its own header first", ""},
    {"includes.modules",
     "a module M keeps its public headers in M/<include-dir>/<name of M>/ (include) and the rest in "
     "M/<source-dir>/ (src); a public header is included by its scoped path (\"net/Socket.h\"), in `own-headers` "
     "quotes (the default) or angle brackets, also next to it (`scoped-everywhere`: on, the default, or off); any "
     "other project header by its name from the file next to it; `unscoped` headers by their name; third-party "
     "headers in <> (`third-party-quotes`: error, the default, or allowed)",
     "unscoped:list include-dir:text source-dir:text own-headers:text scoped-everywhere:text third-party-quotes:text"},
    {"namespaces.by-directory",
     "the namespace of the files under a path pattern (`directories`: pattern -> namespace pattern, the pattern that "
     "matches the most folders wins) or of a file name (`files`); anonymous namespaces and std are always allowed",
     "directories:map files:map"},
    {"namespaces.no-anonymous-in-header", "no anonymous namespace in a header", ""},
    {"namespaces.no-using-std-in-header", "no using namespace std in a header", ""},
    {"sizes.function",
     "a function body has at most `lines` physical lines (the lines that hold only its braces not counted) and nests "
     "control flow at most `nesting` deep; lambdas and local classes count towards the function they are in; over a "
     "limit is an error, unless size-allowances allows the function that measure",
     "lines:text nesting:text"},
    {"sizes.class",
     "a class, struct or union has at most `functions` member functions (constructors and operators included, not "
     "deleted ones) and `data` non-static data members; its nested types count on their own; over a limit is an "
     "error, unless size-allowances allows the class that measure",
     "functions:text data:text"},
    {"sizes.file",
     "a file has at most `source-lines` (a source) or `header-lines` (a header) physical lines; over a limit is an "
     "error, unless size-allowances allows the file its lines",
     "source-lines:text header-lines:text"},
};

constexpr std::string_view MEMBER_GROUPS[]{"types", "constants", "constructors", "methods", "data"};

// The values a text option may take ("as-needed|always"), or empty: any text.
std::string_view AllowedValues(std::string_view id, std::string_view option)
{
    static constexpr std::pair<std::string_view, std::string_view> CHOICES[]{
        {"braces.if/style", "as-needed|always"},
        {"braces.loop/style", "as-needed|always"},
        {"const.side/side", "west|east"},
        {"comments.doxygen-style/style", "at|backslash"},
        {"includes.modules/own-headers", "quotes|angle"},
        {"includes.modules/scoped-everywhere", "on|off"},
        {"includes.modules/third-party-quotes", "error|allowed"},
        {"types.not-on-one-line/empty", "error|allowed"},
    };
    const std::string key{std::string{id} + "/" + std::string{option}};
    for (const auto& [name, values] : CHOICES)
        if (name == key)
            return values;
    return {};
}

const RuleInfo* TryRule(std::string_view id)
{
    const auto* rulePtr =
        std::find_if(std::begin(RULES), std::end(RULES), [&](const RuleInfo& r) { return r.id == id; });
    return rulePtr == std::end(RULES) ? nullptr : rulePtr;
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
        const std::string_view choices{AllowedValues(id, name)};
        if (!choices.empty())
        {
            bool known{};
            for (std::string_view rest{choices}; !rest.empty();)
            {
                const std::size_t bar{rest.find('|')};
                known = known || rest.substr(0, bar) == value.text;
                rest = bar == std::string_view::npos ? std::string_view{} : rest.substr(bar + 1);
            }
            if (!known)
                return At(value) + std::string{id} + "." + name + " is one of " + std::string{choices};
        }
        const bool number{
            !value.text.empty() && value.text.size() < 7 &&
            std::all_of(value.text.begin(), value.text.end(), [](char c) { return c >= '0' && c <= '9'; })};
        if (id.starts_with("sizes.") && name != "doc" &&
            (!number || value.text.find_first_not_of('0') == std::string::npos))
            return At(value) + std::string{id} + "." + name + " is a whole number above 0";
        if (id == "classes.final" && name == "keywords")
        {
            for (const std::string& keyword : Texts(value))
                if (keyword != "class" && keyword != "struct")
                    return At(value) + "classes.final.keywords lists class and struct";
        }
        const bool style{(id == "members.naming" && (name == "class" || name == "struct")) ||
                         (id == "files.name-case" && name == "case") ||
                         (id == "init.braces" && name == "explicit-zero-names")};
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
    const RuleInfo* rulePtr{TryRule(id)};
    if (rulePtr == nullptr)
        return At(value) + "unknown rule '" + id + "' (convention_check --list-rules lists them)";
    if (IsSwitch(value))
        return std::nullopt;
    if (value.kind != YamlKind::Map)
        return At(value) + id + ": write on, off or a map of options";
    for (const auto& [name, option] : value.Entries())
    {
        const std::string_view kind{OptionKind(*rulePtr, name)};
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

// The measures an allowance of each kind may name.
std::vector<std::string_view> Measures(SizeKind kind)
{
    switch (kind)
    {
        case SizeKind::File:
            return {"lines"};
        case SizeKind::Function:
            return {"lines", "nesting"};
        default:
            return {"functions", "data"};
    }
}

// The measures of an allowance: `allow: [measure, ...]`, at least one, each one its kind has.
std::expected<std::vector<std::string>, std::string> ReadMeasures(const YamlNode& value, SizeKind kind,
                                                                  const std::string& schema)
{
    if (value.kind != YamlKind::List || value.items.empty())
        return std::unexpected{At(value) + "allow is a list of at least one measure: " + schema};
    const std::vector<std::string_view> measures{Measures(kind)};
    std::vector<std::string> out{};
    for (const YamlNode& item : value.items)
    {
        if (item.kind != YamlKind::Scalar || std::find(measures.begin(), measures.end(), item.text) == measures.end())
            return std::unexpected{At(item) + "an allowance for a " +
                                   std::string{kind == SizeKind::File       ? "file"
                                               : kind == SizeKind::Function ? "function"
                                                                            : "class"} +
                                   " has no measure '" + item.text + "': " + schema};
        out.push_back(item.text);
    }
    return out;
}

// One entry of size-allowances: {path: P, function: F | class: C, allow: [measure, ...], reason: R}.
std::expected<SizeAllowance, std::string> ReadAllowance(const YamlNode& node)
{
    const std::string schema{"a size allowance is {path: P, function: F or class: C (neither: the file), allow: "
                             "[the measures it may be over: lines, nesting; functions, data; a file: lines], "
                             "reason: R}"};
    if (node.kind != YamlKind::Map)
        return std::unexpected{At(node) + schema};
    SizeAllowance allowance{};
    allowance.line = node.line;
    const YamlNode* allow{};
    for (const auto& [key, value] : node.Entries())
    {
        if (key == "lines" || key == "nesting" || key == "functions" || key == "data" || key == "approved")
            return std::unexpected{At(value) +
                                   "an allowance has no sizes or approved any more (the old form): " + schema};
        if (key == "allow")
        {
            allow = &value;
            continue;
        }
        if (value.kind != YamlKind::Scalar)
            return std::unexpected{At(value) + key + " is a text: " + schema};
        if (key == "path")
            allowance.path = value.text;
        else if (key == "function" || key == "class")
        {
            if (!allowance.name.empty())
                return std::unexpected{At(value) + "an allowance names a function or a class, not both"};
            allowance.kind = key == "function" ? SizeKind::Function : SizeKind::Class;
            allowance.name = value.text;
        }
        else if (key == "reason")
            allowance.reason = value.text;
        else
            return std::unexpected{At(value) + "unknown or malformed key '" + key + "': " + schema};
    }
    if (allowance.path.empty() || allowance.reason.empty() || allow == nullptr)
        return std::unexpected{At(node) + "an allowance has a path, the measures it allows and a reason: " + schema};
    std::expected<std::vector<std::string>, std::string> measures{ReadMeasures(*allow, allowance.kind, schema)};
    if (!measures)
        return std::unexpected{measures.error()};
    allowance.allow = std::move(*measures);
    return allowance;
}

std::expected<std::vector<SizeAllowance>, std::string> ReadAllowances(const YamlNode& node)
{
    if (node.kind != YamlKind::List)
        return std::unexpected{At(node) + "size-allowances is a list of allowances"};
    std::vector<SizeAllowance> out{};
    for (const YamlNode& item : node.items)
    {
        std::expected<SizeAllowance, std::string> allowance{ReadAllowance(item)};
        if (!allowance)
            return std::unexpected{allowance.error()};
        const bool duplicate{std::any_of(
            out.begin(), out.end(), [&](const SizeAllowance& a)
            { return a.path == allowance->path && a.kind == allowance->kind && a.name == allowance->name; })};
        if (duplicate)
            return std::unexpected{At(item) + "a second allowance for the same file, function or class"};
        out.push_back(std::move(*allowance));
    }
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
    const YamlNode* nodePtr{TryOption(id, option)};
    return nodePtr == nullptr ? std::string{fallback} : nodePtr->text;
}

std::vector<std::string> Rules::List(std::string_view id, std::string_view option) const
{
    const YamlNode* nodePtr{TryOption(id, option)};
    return nodePtr == nullptr ? std::vector<std::string>{} : Texts(*nodePtr);
}

std::vector<std::pair<std::string, std::string>> Rules::Pairs(std::string_view id, std::string_view option) const
{
    std::vector<std::pair<std::string, std::string>> out{};
    if (const YamlNode* nodePtr{TryOption(id, option)})
    {
        for (const auto& [key, value] : nodePtr->Entries())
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
        return std::unexpected{where + "the file is a map (root, paths, read, skip, extensions, document, fix, rules, "
                                       "areas, size-allowances)"};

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
        else if (key == "read" && value.kind != YamlKind::Map)
            config.m_ReadPaths = Texts(value);
        else if (key == "skip" && value.kind != YamlKind::Map)
            config.m_SkipDirs = Texts(value);
        else if (key == "extensions" && value.kind == YamlKind::Map)
        {
            for (const auto& [field, list] : value.Entries())
            {
                std::vector<std::string> extensions{Texts(list)};
                const bool dotted{std::all_of(extensions.begin(), extensions.end(),
                                              [](const std::string& e) { return e.size() > 1 && e.front() == '.'; })};
                if ((field != "headers" && field != "sources") || list.kind == YamlKind::Map || !dotted)
                    return std::unexpected{where + At(list) + "extensions has headers and sources: lists like [.h]"};
                (field == "headers" ? config.m_HeaderExtensions : config.m_SourceExtensions) = std::move(extensions);
            }
        }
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
            const YamlNode* indentPtr{value.TryFind("indent")};
            const bool number{indentPtr != nullptr && !indentPtr->text.empty() && indentPtr->text.size() < 3 &&
                              std::all_of(indentPtr->text.begin(), indentPtr->text.end(),
                                          [](char c) { return c >= '0' && c <= '9'; })};
            if (indentPtr == nullptr || value.keys.size() != 1 || (!number && indentPtr->text != "tab"))
                return std::unexpected{where + At(value) + "fix has indent: a number of spaces, or tab"};
            config.m_Indent = number ? std::string(std::size_t(std::stoi(indentPtr->text)), ' ') : std::string{"\t"};
        }
        else if (key == "rules")
        {
            std::expected<Overrides, std::string> rules{ReadOverrides(value, "rules")};
            if (!rules)
                return std::unexpected{where + rules.error()};
            config.m_Rules = std::move(*rules);
        }
        else if (key == "size-allowances")
        {
            std::expected<std::vector<SizeAllowance>, std::string> allowances{ReadAllowances(value)};
            if (!allowances)
                return std::unexpected{where + allowances.error()};
            config.m_SizeAllowances = std::move(*allowances);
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
                                   "' (root: text, paths: list, read: list, skip: list, extensions: map, document: "
                                   "map, fix: map, rules: map, areas: map, size-allowances: list)"};
    }
    return config;
}

bool Config::IsSkippedDir(std::string_view name, std::string_view relative) const
{
    if (name.starts_with(".") && name != "." && name != "..")
        return true;
    return std::any_of(m_SkipDirs.begin(), m_SkipDirs.end(),
                       [&](const std::string& pattern)
                       {
                           return pattern.find('/') == std::string::npos ? MatchesGlob(pattern, name)
                                                                         : MatchedPrefix(pattern, relative) >= 0;
                       });
}

bool Config::IsHeader(const std::filesystem::path& path) const
{
    const std::string extension{path.extension().string()};
    return std::find(m_HeaderExtensions.begin(), m_HeaderExtensions.end(), extension) != m_HeaderExtensions.end();
}

bool Config::IsChecked(const std::filesystem::path& path) const
{
    const std::string extension{path.extension().string()};
    return IsHeader(path) ||
           std::find(m_SourceExtensions.begin(), m_SourceExtensions.end(), extension) != m_SourceExtensions.end();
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
            if (MatchedPrefix(prefix, relative) < 0)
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
