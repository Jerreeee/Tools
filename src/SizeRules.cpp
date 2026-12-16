#include "SizeRules.h"

#include "Config.h"
#include "Statements.h"
#include "Structure.h"
#include "Tokens.h"
#include "Violation.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

// A limit the rules set (a whole number), or 0 when the rule is off or the option is not set.
int Limit(const Rules& rules, std::string_view id, std::string_view option)
{
    if (!rules.On(id))
        return 0;
    const std::string text{rules.Text(id, option)};
    int value{};
    for (const char c : text)
    {
        if (c < '0' || c > '9')
            return 0;
        value = value * 10 + (c - '0');
    }
    return value;
}

// Whether `word` names a macro: UPPER_SNAKE_CASE (ECS_NAME(...) in a class body is no member function).
bool IsMacroName(std::string_view word)
{
    return !word.empty() && std::all_of(word.begin(), word.end(), [](char c)
                                        { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
}

class SizeMeter final
{
public:
    SizeMeter(const std::vector<Token>& code, const Rules& rules)
        : m_Code{code},
          m_Cursor{code, code.size()},
          m_Types{FindTypeBodies(code)},
          m_Parser{code},
          m_FunctionLines{Limit(rules, "sizes.function", "lines")},
          m_Nesting{Limit(rules, "sizes.function", "nesting")},
          m_ClassFunctions{Limit(rules, "sizes.class", "functions")},
          m_ClassData{Limit(rules, "sizes.class", "data")}
    {}

    std::vector<SizeFinding> Run()
    {
        if (m_FunctionLines > 0 || m_Nesting > 0)
            ScanScope(0, m_Code.size(), {});
        if (m_ClassFunctions > 0 || m_ClassData > 0)
        {
            for (const TypeBody& type : m_Types)
                MeasureClass(type);
        }
        return m_Findings;
    }

private:
    void Add(SizeKind kind, std::string name, std::string_view measure, int value, int limit, std::size_t idx,
             std::string_view rule)
    {
        if (limit <= 0 || value <= limit)
            return;
        m_Findings.push_back({kind, std::move(name), measure, value, limit, m_Code[idx].line, rule});
    }

    // The first token of a member's declaration, past `template <...>` and attributes.
    std::size_t DeclarationStart(const Member& member) const
    {
        std::size_t i{member.first};
        while ((m_Cursor.Is(i, "template") && m_Cursor.Is(i + 1, "<")) ||
               (m_Cursor.Is(i, "[") && m_Cursor.Is(i + 1, "[")))
        {
            i = m_Cursor.Is(i, "template") ? m_Cursor.SkipAngles(i + 1).value_or(member.last)
                                           : m_Cursor.SkipBalanced(i).value_or(member.last);
        }
        return i;
    }

    // The type body whose keyword is in [first, last], or nothing.
    const TypeBody* TryTypeIn(std::size_t first, std::size_t last) const
    {
        const auto found = std::find_if(m_Types.begin(), m_Types.end(), [&](const TypeBody& type)
                                        { return type.keywordIdx >= first && type.keywordIdx <= last; });
        return found == m_Types.end() ? nullptr : &*found;
    }

    // The names of the named types whose bodies contain `idx`, outermost first: "Outer::Inner".
    std::string EnclosingTypes(std::size_t idx) const
    {
        std::vector<const TypeBody*> around{};
        for (const TypeBody& type : m_Types)
            if (type.open < idx && idx < type.close && type.nameIdx != type.open)
                around.push_back(&type);
        std::sort(around.begin(), around.end(), [](const TypeBody* a, const TypeBody* b) { return a->open < b->open; });
        std::string out{};
        for (const TypeBody* typePtr : around)
            out += (out.empty() ? "" : "::") + std::string{m_Code[typePtr->nameIdx].text};
        return out;
    }

    // The name a function declaration in [first, last] declares, with its qualification as written ("Ship::Build",
    // "operator==", "~Ship"); a lambda held by a variable is named after the variable. Empty when none is found.
    std::string FunctionName(std::size_t first, std::size_t last) const
    {
        for (std::size_t j{first}; j <= last && j < m_Code.size(); ++j)
        {
            if (m_Cursor.Is(j, "<") && j > first && m_Cursor.IsIdent(j - 1))
            {
                j = m_Cursor.SkipAngles(j).value_or(j + 1) - 1;
                continue;
            }
            if (m_Cursor.Is(j, "=") && j > first && !m_Cursor.Is(j - 1, "operator") && m_Cursor.IsName(j - 1))
                return std::string{m_Code[j - 1].text};  // auto f = [](...) { ... };
            if (!m_Cursor.Is(j, "("))
                continue;
            for (std::size_t back{1}; back <= 4 && back <= j - first; ++back)
            {
                if (!m_Cursor.Is(j - back, "operator"))
                    continue;
                std::string name{};
                const std::size_t end{back == 1 ? j + 2 : j};  // operator() takes its own pair of parentheses
                for (std::size_t k{j - back}; k < end; ++k)
                    name += (k > j - back && m_Cursor.IsIdent(k) && m_Cursor.IsIdent(k - 1) ? " " : "") +
                            std::string{m_Code[k].text};
                return Qualified(j - back, name);
            }
            if (m_Cursor.IsName(j - 1))
            {
                const bool destructor{j >= 2 && m_Cursor.Is(j - 2, "~")};
                return Qualified(destructor ? j - 2 : j - 1, (destructor ? "~" : "") + std::string{m_Code[j - 1].text});
            }
            j = m_Cursor.SkipBalanced(j).value_or(j + 1) - 1;  // decltype(...), alignas(...), a macro's arguments
        }
        return {};
    }

    // `name` (at `idx`) with the qualification before it: Ship::Build, Query<Ts...>::Each as Query::Each.
    std::string Qualified(std::size_t idx, std::string name) const
    {
        std::size_t start{QualifiedStart(m_Code, idx)};
        std::string prefix{};
        for (std::size_t k{start}; k < idx; ++k)
        {
            if (m_Cursor.Is(k, "<"))
                k = m_Cursor.SkipAngles(k).value_or(idx) - 1;
            else
                prefix += m_Code[k].text;
        }
        return prefix + name;
    }

    // The members of [first, end): nested types and namespaces are entered, function bodies measured. A function's
    // body is not entered: lambdas and local classes in it are part of it.
    void ScanScope(std::size_t first, std::size_t end, const std::string& typeName)
    {
        for (const Member& member : SplitMembers(m_Code, first, end))
        {
            const std::size_t start{DeclarationStart(member)};
            const bool isType{m_Cursor.Is(start, "class") || m_Cursor.Is(start, "struct") ||
                              m_Cursor.Is(start, "union")};
            if (isType)
            {
                if (const TypeBody* typePtr{TryTypeIn(start, member.last)})
                {
                    const std::string inner{typePtr->nameIdx == typePtr->open
                                                ? typeName
                                                : (typeName.empty() ? "" : typeName + "::") +
                                                      std::string{m_Code[typePtr->nameIdx].text}};
                    ScanScope(typePtr->open + 1, typePtr->close, inner);
                }
                continue;
            }
            if (!member.hasBody || !m_Cursor.Is(member.last, "{") || m_Cursor.Is(start, "enum"))
                continue;
            const std::size_t close{m_Cursor.SkipBalanced(member.last).value_or(end) - 1};
            const bool scope{m_Cursor.Is(start, "namespace") ||
                             (m_Cursor.Is(start, "inline") && m_Cursor.Is(start + 1, "namespace")) ||
                             (m_Cursor.Is(start, "extern") && m_Code[start + 1].kind == TokenKind::Literal)};
            if (scope)
            {
                ScanScope(member.last + 1, close, typeName);
                continue;
            }
            std::string name{FunctionName(start, member.last)};
            if (name.empty())
                continue;
            if (!typeName.empty() && name.find("::") == std::string::npos)
                name = typeName + "::" + name;
            MeasureFunction(name, start, member.last, close);
        }
    }

    // The physical lines of a body, from its `{` to its `}`, without the lines that hold only one of them.
    int BodyLines(std::size_t open, std::size_t close) const
    {
        int lines{m_Code[close].line - m_Code[open].line + 1};
        if (m_Code[open].startsLine && open + 1 < m_Code.size() && m_Code[open + 1].line > m_Code[open].line)
            --lines;
        if (m_Code[close].startsLine && close > open && m_Code[close - 1].line < m_Code[close].line)
            --lines;
        return std::max(lines, 1);
    }

    // The deepest control-flow nesting under `node`, which is at `level`: an if (with its else ifs), a loop, a
    // switch or a try is one level; a block is none; a lambda's body continues the level it is written at.
    int Nesting(const Node& node, int level)
    {
        int deepest{level};
        const bool control{node.kind == NodeKind::If || node.kind == NodeKind::Loop || node.kind == NodeKind::Do ||
                           node.kind == NodeKind::Switch || node.kind == NodeKind::Try};
        const int inner{control ? level + 1 : level};
        deepest = std::max(deepest, inner);
        for (const Node& child : node.children)
            deepest = std::max(deepest, Nesting(child, inner));
        if (node.kind == NodeKind::Plain)
        {
            for (std::size_t j{node.firstIdx}; j <= node.lastIdx && j < m_Code.size(); ++j)
            {
                if (!m_Cursor.Is(j, "{") || m_Cursor.Is(j - 1, "}") || !IsCodeBody(m_Code, j))
                    continue;
                const Node body{m_Parser.ParseAt(j)};
                deepest = std::max(deepest, Nesting(body, level));
                j = std::max(j, body.lastIdx);
            }
        }
        return deepest;
    }

    void MeasureFunction(const std::string& name, std::size_t start, std::size_t open, std::size_t close)
    {
        std::size_t nameIdx{start};
        while (nameIdx < open && !m_Cursor.Is(nameIdx, "("))
            ++nameIdx;
        Add(SizeKind::Function, name, "lines", BodyLines(open, close), m_FunctionLines, nameIdx, "sizes.function");
        if (m_Nesting > 0)
            Add(SizeKind::Function, name, "nesting", Nesting(m_Parser.ParseAt(open), 0), m_Nesting, nameIdx,
                "sizes.function");
    }

    // Whether a member declares a function: a `(` at the top level before any initialiser (angle brackets hide the
    // `(` of std::function<void(int)>; `void (*f)(int)` is a pointer).
    bool IsFunction(const Member& member, std::size_t start) const
    {
        int angles{};
        for (std::size_t j{start}; j <= member.last; ++j)
        {
            if (m_Cursor.Is(j, "operator"))
                return true;
            if (m_Cursor.Is(j, "<"))
                ++angles;
            else if (m_Cursor.Is(j, ">"))
                --angles;
            else if (angles == 0 && (m_Cursor.Is(j, "{") || m_Cursor.Is(j, "=") || m_Cursor.Is(j, ";")))
                return false;
            else if (angles == 0 && m_Cursor.Is(j, "("))
                return !m_Cursor.Is(j + 1, "*") && !m_Cursor.Is(j + 1, "&");
        }
        return false;
    }

    // The member functions (constructors and operators included; not deleted ones, friends or macros) and the
    // non-static data members of one class, struct or union, without those of its nested types.
    void MeasureClass(const TypeBody& type)
    {
        if (type.nameIdx == type.open)
            return;
        int functions{};
        int data{};
        for (const Member& member : SplitMembers(m_Code, type.open + 1, type.close))
        {
            std::size_t start{DeclarationStart(member)};
            const bool skipped{
                IsWordIn(m_Code[start].text, {"friend", "static_assert", "using", "typedef", "class", "struct", "union",
                                              "enum", "template"}) ||
                (m_Cursor.IsIdent(start) && IsMacroName(m_Code[start].text) && m_Cursor.Is(start + 1, "("))};
            if (skipped)
                continue;
            if (IsFunction(member, start))
            {
                const bool deleted{member.last >= 2 && m_Cursor.Is(member.last - 2, "=") &&
                                   m_Cursor.Is(member.last - 1, "delete")};
                functions += deleted ? 0 : 1;
                continue;
            }
            bool isStatic{};
            for (; m_Cursor.IsIdent(start) && IsSpecifierWord(m_Code[start].text); ++start)
                isStatic = isStatic || m_Cursor.Is(start, "static");
            if (isStatic)
                continue;
            int declared{1};  // int a, b; declares two
            for (std::size_t j{start}; j < member.last; ++j)
            {
                if (m_Cursor.Is(j, "(") || m_Cursor.Is(j, "[") || m_Cursor.Is(j, "{"))
                    j = m_Cursor.SkipBalanced(j).value_or(member.last) - 1;
                else if (m_Cursor.Is(j, "<"))
                    j = m_Cursor.SkipAngles(j).value_or(j + 1) - 1;
                else if (m_Cursor.Is(j, ","))
                    ++declared;
            }
            data += declared;
        }
        const std::string name{EnclosingTypes(type.open) + (EnclosingTypes(type.open).empty() ? "" : "::") +
                               std::string{m_Code[type.nameIdx].text}};
        Add(SizeKind::Class, name, "functions", functions, m_ClassFunctions, type.keywordIdx, "sizes.class");
        Add(SizeKind::Class, name, "data", data, m_ClassData, type.keywordIdx, "sizes.class");
    }

    const std::vector<Token>& m_Code;
    Cursor m_Cursor;
    std::vector<TypeBody> m_Types{};
    Parser m_Parser;
    int m_FunctionLines{};
    int m_Nesting{};
    int m_ClassFunctions{};
    int m_ClassData{};
    std::vector<SizeFinding> m_Findings{};
};

// The physical lines of a file: its line ends, and a last line without one.
int FileLines(std::string_view src)
{
    const int ends{int(std::count(src.begin(), src.end(), '\n'))};
    return ends + (!src.empty() && src.back() != '\n' ? 1 : 0);
}

std::string_view Describe(SizeKind kind)
{
    switch (kind)
    {
        case SizeKind::File:
            return "file";
        case SizeKind::Function:
            return "function";
        default:
            return "class";
    }
}

// "130 lines", "nesting 6 deep", "52 member functions", "17 data members".
std::string Amount(std::string_view measure, int value)
{
    const std::string number{std::to_string(value)};
    if (measure == "nesting")
        return "nesting " + number + " deep";
    if (measure == "functions")
        return number + " member functions";
    if (measure == "data")
        return number + " data members";
    return number + " lines";
}

constexpr std::string_view ASK_OWNER{
    "Tell the owner and ask whether to investigate it, or whether this size is right (then it becomes an allowance "
    "in .convention-check.yaml)."};

}  // namespace

std::vector<SizeFinding> MeasureSizes(std::string_view src, const std::vector<Token>& code, bool header,
                                      const Rules& rules)
{
    std::vector<SizeFinding> findings{SizeMeter{code, rules}.Run()};
    const int limit{Limit(rules, "sizes.file", header ? "header-lines" : "source-lines")};
    const int lines{FileLines(src)};
    if (limit > 0 && lines > limit)
        findings.insert(findings.begin(), {SizeKind::File, {}, "lines", lines, limit, 1, "sizes.file"});
    return findings;
}

std::vector<Violation> CheckSizes(const std::vector<SizeFinding>& findings, std::string_view path,
                                  std::span<const SizeAllowance> allowances)
{
    std::vector<Violation> out{};
    for (const SizeFinding& finding : findings)
    {
        const auto allowance =
            std::find_if(allowances.begin(), allowances.end(), [&](const SizeAllowance& a)
                         { return a.path == path && a.kind == finding.kind && a.name == finding.name; });
        std::optional<int> allowed{};
        if (allowance != allowances.end())
        {
            for (const auto& [measure, size] : allowance->sizes)
                if (measure == finding.measure)
                    allowed = size;
        }
        const std::string what{std::string{Describe(finding.kind)} + (finding.name.empty() ? "" : " " + finding.name) +
                               " has " + Amount(finding.measure, finding.value) + "; the limit is " +
                               std::to_string(finding.limit)};
        Violation v{};
        v.line = finding.line;
        v.rule = finding.rule;
        if (!allowed)
        {
            v.message = what +
                        ", and .convention-check.yaml has no allowance for it. SIZE ERROR: do not refactor, "
                        "split or restructure because of this on your own. " +
                        std::string{ASK_OWNER} +
                        " Until the owner agrees to an allowance or the code is designed smaller, the edit stays "
                        "refused.";
            out.push_back(std::move(v));
            continue;
        }
        if (allowance->approved && finding.value <= *allowed)
            continue;
        v.warning = true;
        const std::string standing{finding.value > *allowed
                                       ? ", and it has grown past its allowance of " + std::to_string(*allowed)
                                       : ", allowed at " + std::to_string(*allowed) + " (" + allowance->reason + ")"};
        v.message = what + standing + ". SIZE WARNING ONLY: do not refactor, split or restructure because of this. " +
                    std::string{ASK_OWNER};
        out.push_back(std::move(v));
    }
    return out;
}

std::vector<std::string> AllowanceEntries(const std::vector<SizeFinding>& findings, std::string_view path)
{
    struct Entry
    {
        SizeKind kind{};
        std::string name{};
        std::vector<std::pair<std::string_view, int>> sizes{};
    };
    std::vector<Entry> entries{};
    for (const SizeFinding& finding : findings)
    {
        auto entry = std::find_if(entries.begin(), entries.end(),
                                  [&](const Entry& e) { return e.kind == finding.kind && e.name == finding.name; });
        if (entry == entries.end())
        {
            entries.push_back({finding.kind, finding.name, {}});
            entry = entries.end() - 1;
        }
        auto size = std::find_if(entry->sizes.begin(), entry->sizes.end(),
                                 [&](const auto& s) { return s.first == finding.measure; });
        if (size == entry->sizes.end())
            entry->sizes.emplace_back(finding.measure, finding.value);
        else
            size->second = std::max(size->second, finding.value);
    }
    std::vector<std::string> out{};
    for (Entry& entry : entries)
    {
        // lines before nesting, functions before data
        const auto rank = [](std::string_view measure) { return measure == "lines" || measure == "functions" ? 0 : 1; };
        std::stable_sort(entry.sizes.begin(), entry.sizes.end(),
                         [&](const auto& a, const auto& b) { return rank(a.first) < rank(b.first); });
        std::string line{"  - {path: " + std::string{path}};
        if (entry.kind != SizeKind::File)
            line +=
                std::string{entry.kind == SizeKind::Function ? ", function: " : ", class: "} + "\"" + entry.name + "\"";
        for (const auto& [measure, value] : entry.sizes)
            line += ", " + std::string{measure} + ": " + std::to_string(value);
        out.push_back(line + ", reason: \"existing; not yet reviewed\"}");
    }
    return out;
}

}  // namespace convention_check
