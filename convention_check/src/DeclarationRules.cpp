#include "DeclarationRules.h"

#include "Config.h"
#include "Edits.h"
#include "Patterns.h"
#include "Statements.h"
#include "Structure.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

// ---- declarations ---------------------------------------------------------------------------------------------

enum class Context
{
    Member,  // in a class, struct or union body
    Namespace,  // at file or namespace scope
    Local,  // a statement in a function or lambda body
    ForInit,  // the first part of a for header, or the declaration of a range-based for
    Parameter,  // a parameter of a function or lambda, up to its `,` or `)`
    Condition,  // the declaration in the condition of an if, while or switch
};

enum class InitKind
{
    None,
    Brace,  // x{...}
    Paren,  // x(...)
    Equals,  // x = ...
};

struct Declarator
{
    std::size_t firstIdx{};  // the first `*` / `&` or the name
    std::size_t nameIdx{};
    std::size_t lastIdx{};  // the name or the last `]`
    bool reference{};
    bool pointer{};
    InitKind init{};
    std::size_t initFirstIdx{};  // Brace, Paren: the opening bracket; Equals: the `=`
    std::size_t initLastIdx{};  // Brace, Paren: the closing bracket; Equals: the value's last token
};

struct Declaration
{
    std::size_t firstIdx{};
    std::size_t endIdx{};  // the `;`
    std::string_view baseName{};  // the type's last name without template arguments: Query for ns::Query<A>
    bool isAuto{};
    bool scalar{};  // an arithmetic type: {} and {0} mean the same
    bool isStatic{};
    bool isExtern{};
    bool isInline{};
    bool isConstexpr{};
    std::vector<Declarator> declarators{};
};

// Parses [first, end) as `specifiers type declarator, declarator ...` where `end` is the `;`. Anything else
// (expressions, calls, functions, using, return, ...) gives nothing.
std::optional<Declaration> ParseDeclaration(const std::vector<Token>& code, std::size_t first, std::size_t end,
                                            Context context)
{
    const Cursor c{code, end};
    Declaration decl{};
    decl.firstIdx = first;
    decl.endIdx = end;
    std::size_t i{first};
    while (c.Is(i, "[") && c.Is(i + 1, "["))
    {
        const std::optional<std::size_t> after{c.SkipBalanced(i)};
        if (!after)
            return std::nullopt;
        i = *after;
    }
    if (!c.IsIdent(i) && !c.Is(i, "::"))
        return std::nullopt;
    if (c.IsIdent(i) && IsStopWord(c.Text(i)))
        return std::nullopt;
    for (; c.IsIdent(i) && IsSpecifierWord(c.Text(i)); ++i)
    {
        decl.isStatic = decl.isStatic || c.Is(i, "static");
        decl.isExtern = decl.isExtern || c.Is(i, "extern");
        decl.isInline = decl.isInline || c.Is(i, "inline");
        decl.isConstexpr = decl.isConstexpr || c.Is(i, "constexpr") || c.Is(i, "constinit");
    }

    // The type.
    if (c.Is(i, "typename"))
        ++i;
    if (c.IsIdent(i) && IsBuiltinWord(c.Text(i)))
    {
        bool arithmetic{true};
        for (; c.IsIdent(i) && (IsBuiltinWord(c.Text(i)) || c.Is(i, "const") || c.Is(i, "volatile")); ++i)
        {
            if (c.Is(i, "auto"))
                decl.isAuto = true;
            if (c.Is(i, "auto") || c.Is(i, "void"))
                arithmetic = false;
            if (IsBuiltinWord(c.Text(i)))
                decl.baseName = c.Text(i);
        }
        decl.scalar = arithmetic;
    }
    else if (c.Is(i, "decltype"))
    {
        decl.isAuto = c.Is(i + 2, "auto");
        const std::optional<std::size_t> after{c.Is(i + 1, "(") ? c.SkipBalanced(i + 1) : std::nullopt};
        if (!after)
            return std::nullopt;
        i = *after;
    }
    else
    {
        const bool global{c.Is(i, "::")};
        if (global)
            ++i;
        if (!c.IsName(i))
            return std::nullopt;
        const bool std{c.Is(i, "std") && c.Is(i + 1, "::")};
        int names{};
        while (c.IsName(i))
        {
            decl.baseName = c.Text(i);
            ++names;
            ++i;
            if (c.Is(i, "<"))
            {
                const std::optional<std::size_t> after{c.SkipAngles(i)};
                if (!after)
                    return std::nullopt;
                i = *after;
            }
            if (!c.Is(i, "::"))
                break;
            ++i;
        }
        decl.scalar = IsStdScalar(decl.baseName) && ((std && names == 2) || (!global && names == 1));
    }
    while (c.Is(i, "const") || c.Is(i, "volatile"))
        ++i;

    // The declarators.
    while (true)
    {
        Declarator d{};
        d.firstIdx = i;
        for (; c.Is(i, "*") || c.Is(i, "&") || c.Is(i, "const") || c.Is(i, "volatile"); ++i)
        {
            d.pointer = d.pointer || c.Is(i, "*");
            d.reference = d.reference || c.Is(i, "&");
        }
        if (!c.IsName(i))
            return std::nullopt;
        d.nameIdx = i;
        ++i;
        while (c.Is(i, "::") && c.IsName(i + 1))  // a static member defined outside its class
        {
            d.nameIdx = i + 1;
            i += 2;
        }
        if (c.Is(i, "<") || c.Is(i, ":"))  // a variable template, a bit-field
            return std::nullopt;
        while (c.Is(i, "["))
        {
            const std::optional<std::size_t> after{c.SkipBalanced(i)};
            if (!after)
                return std::nullopt;
            i = *after;
        }
        d.lastIdx = i - 1;

        if (c.Is(i, "{") || c.Is(i, "("))
        {
            const bool paren{c.Is(i, "(")};
            if (paren)
            {
                // In a class body this is a member function; elsewhere `T f()` and `T f(int)` declare functions.
                const bool function{(context != Context::Local && context != Context::ForInit) || c.Is(i + 1, ")") ||
                                    (c.IsIdent(i + 1) && (IsKeyword(c.Text(i + 1)) || c.IsName(i + 2)))};
                if (function)
                    return std::nullopt;
            }
            const std::optional<std::size_t> after{c.SkipBalanced(i)};
            if (!after)
                return std::nullopt;
            d.init = paren ? InitKind::Paren : InitKind::Brace;
            d.initFirstIdx = i;
            d.initLastIdx = *after - 1;
            i = *after;
        }
        else if (c.Is(i, "="))
        {
            if (c.Is(i + 1, "default") || c.Is(i + 1, "delete"))
                return std::nullopt;
            std::size_t j{i + 1};
            while (j < end && !c.Is(j, ","))
            {
                if (c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{"))
                {
                    const std::optional<std::size_t> after{c.SkipBalanced(j)};
                    if (!after)
                        return std::nullopt;
                    j = *after;
                }
                else
                    ++j;
            }
            if (j == i + 1)
                return std::nullopt;
            d.init = InitKind::Equals;
            d.initFirstIdx = i;
            d.initLastIdx = j - 1;
            i = j;
        }
        decl.declarators.push_back(d);
        if (i == end)
            return decl;
        if (!c.Is(i, ","))
            return std::nullopt;
        ++i;
    }
}

// ---- where declarations are -----------------------------------------------------------------------------------

// ---- the rules ------------------------------------------------------------------------------------------------

class DeclarationChecker final
{
public:
    DeclarationChecker(std::string_view src, const std::vector<Token>& code, const std::vector<Token>& comments,
                       const TypeFacts& facts, const Rules& rules)
        : m_Src{src}, m_Code{code}, m_Comments{comments}, m_Facts{facts}, m_Rules{rules}
    {}

    std::vector<Violation> Run()
    {
        const std::vector<TypeBody> types{FindTypeBodies(m_Code)};
        std::vector<bool> typeOpen(m_Code.size(), false);
        for (const TypeBody& type : types)
        {
            typeOpen[type.open] = true;
            for (const Member& member : SplitMembers(m_Code, type.open + 1, type.close))
            {
                if (member.hasBody)
                    continue;
                if (const std::optional<Declaration> decl{
                        ParseDeclaration(m_Code, member.first, member.last, Context::Member)})
                {
                    m_InUnion = m_Code[type.keywordIdx].text == "union";
                    Check(*decl, Context::Member);
                    m_InUnion = false;
                    CheckMemberNames(*decl, m_Code[type.keywordIdx].text);
                }
            }
        }

        std::vector<TypeBody> scopes{FindNamespaceBodies(m_Code)};
        for (TypeBody& scope : scopes)
            scope.open += 1;  // the first member
        scopes.push_back({0, 0, m_Code.size()});  // the file
        for (const TypeBody& scope : scopes)
        {
            for (const Member& member : SplitMembers(m_Code, scope.open, scope.close))
            {
                if (member.hasBody)
                    continue;
                if (const std::optional<Declaration> decl{
                        ParseDeclaration(m_Code, member.first, member.last, Context::Namespace)})
                    Check(*decl, Context::Namespace);
            }
        }

        Parser parser{m_Code};
        for (std::size_t i{}; i < m_Code.size(); ++i)
            if (m_Code[i].kind == TokenKind::Punct && m_Code[i].text == "{" && !typeOpen[i] && !parser.IsVisited(i) &&
                IsCodeBody(m_Code, i))
                Walk(parser.ParseAt(i));
        CheckParameters();
        std::stable_sort(m_Violations.begin(), m_Violations.end(),
                         [](const Violation& a, const Violation& b) { return a.line < b.line; });
        return m_Violations;
    }

private:
    void Walk(const Node& node)
    {
        if (node.kind == NodeKind::Plain && m_Code[node.lastIdx].text == ";")
        {
            if (const std::optional<Declaration> decl{
                    ParseDeclaration(m_Code, node.firstIdx, node.lastIdx, Context::Local)})
                Check(*decl, Context::Local);
        }
        if (node.kind == NodeKind::Loop && m_Code[node.keywordIdxs.front()].text == "for")
            CheckForInit(node.keywordIdxs.front());
        if (node.kind == NodeKind::Loop && m_Code[node.keywordIdxs.front()].text == "while")
            CheckCondition(node.keywordIdxs.front());
        if (node.kind == NodeKind::Switch)
            CheckCondition(node.firstIdx);
        if (node.kind == NodeKind::If)
        {
            for (const std::size_t keywordIdx : node.keywordIdxs)
            {
                if (m_Code[keywordIdx].text == "if")
                    CheckCondition(keywordIdx);
                else if (keywordIdx + 1 < m_Code.size() && m_Code[keywordIdx + 1].text == "if")
                    CheckCondition(keywordIdx + 1);
            }
        }
        for (const Node& child : node.children)
            Walk(child);
    }

    // `for (init; ...)`: the init part, up to the first `;` inside the parentheses. `for (T* x : range)`: the
    // declaration up to the `:`, for its name only.
    void CheckForInit(std::size_t keywordIdx)
    {
        const Cursor c{m_Code, m_Code.size()};
        const std::size_t open{keywordIdx + 1};
        if (!c.Is(open, "("))
            return;
        for (std::size_t j{open + 1}; j < m_Code.size() && !c.Is(j, ")");)
        {
            if (c.Is(j, ";"))
            {
                if (const std::optional<Declaration> decl{ParseDeclaration(m_Code, open + 1, j, Context::ForInit)})
                    Check(*decl, Context::ForInit);
                return;
            }
            if (c.Is(j, ":"))
            {
                if (const std::optional<Declaration> decl{ParseDeclaration(m_Code, open + 1, j, Context::ForInit)})
                    CheckPointerNames(*decl);
                return;
            }
            j = c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{") ? c.SkipBalanced(j).value_or(m_Code.size()) : j + 1;
        }
    }

    // `if (T* x = ...)`, `while (...)`, `switch (...)` and their init statements (`if (init; condition)`): the
    // declarations there, for their names only. A condition declares something only with an initialiser, which
    // tells `T* x = ...` from the product `a * b`.
    void CheckCondition(std::size_t keywordIdx)
    {
        const Cursor c{m_Code, m_Code.size()};
        std::size_t open{keywordIdx + 1};
        while (c.Is(open, "constexpr") || c.Is(open, "consteval") || c.Is(open, "!"))
            ++open;
        if (!c.Is(open, "("))
            return;
        const std::size_t close{c.SkipBalanced(open).value_or(m_Code.size() + 1) - 1};
        std::size_t first{open + 1};
        for (std::size_t j{first}; j < close;)
        {
            if (c.Is(j, ";"))
            {
                if (const std::optional<Declaration> decl{ParseDeclaration(m_Code, first, j, Context::Local)})
                    CheckPointerNames(*decl);
                first = j + 1;
                break;
            }
            j = c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{") ? c.SkipBalanced(j).value_or(close) : j + 1;
        }
        const std::optional<Declaration> decl{ParseDeclaration(m_Code, first, close, Context::Condition)};
        if (decl && decl->declarators.size() == 1 && decl->declarators.front().init != InitKind::None)
            CheckPointerNames(*decl);
    }

    // The parameters of the functions declared outside function bodies (with a return type, or a constructor: a
    // name at the start of a declaration whose parameter list is followed by a body, an initialiser list, `;`, `=`
    // or a specifier) and of every lambda, for their names only.
    void CheckParameters()
    {
        if (!m_Rules.On("names.pointer-suffix"))
            return;
        const Cursor c{m_Code, m_Code.size()};
        std::vector<bool> typeOpen(m_Code.size(), false);
        for (const TypeBody& type : FindTypeBodies(m_Code))
            typeOpen[type.open] = true;
        std::vector<bool> inBody(m_Code.size(), false);
        for (std::size_t i{}; i < m_Code.size(); ++i)
        {
            if (c.Is(i, "{") && !typeOpen[i] && !inBody[i] && IsCodeBody(m_Code, i))
            {
                const std::size_t close{c.SkipBalanced(i).value_or(m_Code.size())};
                std::fill(inBody.begin() + std::ptrdiff_t(i) + 1, inBody.begin() + std::ptrdiff_t(close), true);
            }
        }
        for (std::size_t i{1}; i < m_Code.size(); ++i)
            if (c.Is(i, "(") && IsParameterList(i, inBody[i]))
                CheckParameterList(i);
    }

    // Whether the `(` at `open` starts the parameters of a lambda or (outside function bodies) of a function.
    bool IsParameterList(std::size_t open, bool inBody) const
    {
        const Cursor c{m_Code, m_Code.size()};
        std::size_t prev{open - 1};
        if (c.Is(prev, ">"))  // []<class T>(...)
        {
            int depth{};
            for (; prev > 0; --prev)
            {
                if (c.Is(prev, ">"))
                    ++depth;
                else if (c.Is(prev, "<") && --depth == 0)
                    break;
            }
            return prev > 0 && c.Is(prev - 1, "]");
        }
        if (c.Is(prev, "]"))
            return true;
        if (inBody)
            return false;
        // operator()(...), operator==(...), operator<=>(...): the operator's tokens follow its keyword.
        for (std::size_t back{2}; back <= 4 && back <= open; ++back)
        {
            if (c.Is(open - back, "operator"))
                return IsFunctionDeclaration(m_Code, open - back);
            if (m_Code[open - back + 1].kind != TokenKind::Punct)
                break;
        }
        if (!c.IsName(prev))
            return false;
        if (IsFunctionDeclaration(m_Code, prev))
            return true;
        const std::size_t start{QualifiedStart(m_Code, prev)};
        const bool declarationStart{start == 0 || c.Is(start - 1, ";") || c.Is(start - 1, "{") ||
                                    c.Is(start - 1, "}") || c.Is(start - 1, ":") || c.Is(start - 1, "explicit") ||
                                    c.Is(start - 1, "constexpr") || c.Is(start - 1, "inline") ||
                                    m_Code[start - 1].kind == TokenKind::Preprocessor};
        const std::size_t after{c.SkipBalanced(open).value_or(m_Code.size())};
        return declarationStart && (c.Is(after, "{") || c.Is(after, ":") || c.Is(after, ";") || c.Is(after, "=") ||
                                    c.Is(after, "noexcept") || c.Is(after, "const") || c.Is(after, "override") ||
                                    c.Is(after, "final") || c.Is(after, "->"));
    }

    // Each parameter of the list that starts at `open`: up to a `,` outside brackets and template arguments.
    void CheckParameterList(std::size_t open)
    {
        const Cursor c{m_Code, m_Code.size()};
        const std::size_t close{c.SkipBalanced(open).value_or(m_Code.size() + 1) - 1};
        std::size_t first{open + 1};
        for (std::size_t j{first}; j <= close;)
        {
            if (j == close || c.Is(j, ","))
            {
                if (const std::optional<Declaration> decl{ParseDeclaration(m_Code, first, j, Context::Parameter)})
                    CheckPointerNames(*decl);
                first = j + 1;
                ++j;
            }
            else if (c.Is(j, "<"))
                j = c.SkipAngles(j).value_or(j + 1);
            else if (c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{"))
                j = c.SkipBalanced(j).value_or(close);
            else
                ++j;
        }
    }

    // names.pointer-suffix: a raw pointer's name ends with the `suffix` (Ptr). Not for constants, arrays (a
    // collection of pointers is named as a collection), references to pointers, or pointers to the `exempt` types
    // (patterns: char, for C strings). Function pointers are not declarations of this form, so they never are.
    void CheckPointerNames(const Declaration& decl)
    {
        if (!m_Rules.On("names.pointer-suffix") || decl.isConstexpr)
            return;
        const std::vector<std::string> exempt{m_Rules.List("names.pointer-suffix", "exempt")};
        if (std::any_of(exempt.begin(), exempt.end(),
                        [&](const std::string& pattern) { return MatchesGlob(pattern, decl.baseName); }))
            return;
        const std::string suffix{m_Rules.Text("names.pointer-suffix", "suffix", "Ptr")};
        for (const Declarator& d : decl.declarators)
        {
            const std::string name{m_Code[d.nameIdx].text};
            if (!d.pointer || d.reference || d.lastIdx != d.nameIdx ||
                (name.size() > suffix.size() && name.ends_with(suffix)))
                continue;
            Report("names.pointer-suffix", d.nameIdx,
                   "'" + name + "' is a pointer: name what it points to, followed by " + suffix + " (" + name + suffix +
                       ")",
                   {});
        }
    }

    std::size_t End(std::size_t idx) const { return m_Code[idx].offset + m_Code[idx].text.size(); }

    std::string Slice(std::size_t firstIdx, std::size_t lastIdx) const
    {
        return std::string{m_Src.substr(m_Code[firstIdx].offset, End(lastIdx) - m_Code[firstIdx].offset)};
    }

    void Report(std::string_view rule, std::size_t idx, std::string message, std::vector<Edit> edits)
    {
        if (!m_Rules.On(rule))
            return;
        Violation v{};
        v.line = m_Code[idx].line;
        v.rule = rule;
        v.message = std::move(message);
        v.edits = std::move(edits);
        m_Violations.push_back(std::move(v));
    }

    // The keyword decides the style of a data member (members.naming: `class`, `struct`). Static members and
    // constants are left to other tools.
    void CheckMemberNames(const Declaration& decl, std::string_view keyword)
    {
        if (decl.isStatic || decl.isConstexpr || keyword == "union" || !m_Rules.On("members.naming"))
            return;
        const std::string style{m_Rules.Text("members.naming", keyword)};
        if (style.empty())
            return;
        for (const Declarator& d : decl.declarators)
        {
            const std::string_view name{m_Code[d.nameIdx].text};
            if (!MatchesNameStyle(name, style))
                Report("members.naming", d.nameIdx,
                       "'" + std::string{name} + "' is a data member of a " + std::string{keyword} + ": write " + style,
                       {});
        }
    }

    void Check(const Declaration& decl, Context context)
    {
        for (const Declarator& d : decl.declarators)
            CheckDeclarator(decl, d, context);
        CheckPointerNames(decl);
        if (context == Context::Member && decl.declarators.size() > 1)
            ReportSeveralMembers(decl);
    }

    void CheckDeclarator(const Declaration& decl, const Declarator& d, Context context)
    {
        const std::string name{m_Code[d.nameIdx].text};
        const bool zeroIsBraces{(decl.scalar || d.pointer) && !d.reference};
        switch (d.init)
        {
            case InitKind::None:
            {
                // A union may initialise one member at most, so its members are left alone.
                const bool exempt{
                    m_InUnion || d.reference || decl.isExtern ||
                    (context == Context::Member && decl.isStatic && !decl.isInline && !decl.isConstexpr) ||
                    (!d.pointer && m_Facts.HasNoDefaultConstructor(decl.baseName))};
                if (!exempt)
                    Report("init.missing", d.nameIdx, "'" + name + "' has no initialiser: write " + name + "{}",
                           {{End(d.lastIdx), 0, "{}", 0}});
                break;
            }
            case InitKind::Equals:
            {
                if (decl.isAuto)
                    break;
                const std::size_t valueFirst{d.initFirstIdx + 1};
                const std::size_t valueLast{d.initLastIdx};
                std::string value{Slice(valueFirst, valueLast)};
                if (valueFirst == valueLast && zeroIsBraces && IsZeroLiteral(m_Code[valueFirst].text) &&
                    !MayWriteZero(name))
                    value = "{}";
                else if (!(m_Code[valueFirst].text == "{" && valueLast + 1 == FindClose(valueFirst)))
                    value = "{" + value + "}";
                Report("init.braces", d.nameIdx, "'" + name + "' is initialised with =: write " + name + "{value}",
                       {{End(d.lastIdx), End(valueLast) - End(d.lastIdx), value, 0}});
                break;
            }
            case InitKind::Paren:
            {
                if (!zeroIsBraces)
                    break;  // a class type may need ()
                const std::string inner{InnerText(d)};
                const bool zero{IsZeroLiteral(inner) && !MayWriteZero(name)};
                Report("init.braces", d.nameIdx, "'" + name + "' is initialised with (): write " + name + "{value}",
                       {{m_Code[d.initFirstIdx].offset, End(d.initLastIdx) - m_Code[d.initFirstIdx].offset,
                         zero ? "{}" : "{" + inner + "}", 0}});
                break;
            }
            case InitKind::Brace:
            {
                const std::string inner{InnerText(d)};
                if (decl.isAuto)
                {
                    std::vector<Edit> edits{};
                    if (!inner.empty() && !HasTopLevelComma(d))
                        edits.push_back({End(d.lastIdx), End(d.initLastIdx) - End(d.lastIdx), " = " + inner, 0});
                    Report("init.auto-equals", d.nameIdx,
                           "'" + name + "' is auto: initialise it with =", std::move(edits));
                }
                else if (zeroIsBraces && IsZeroLiteral(inner) && !MayWriteZero(name))
                    Report(
                        "init.braces", d.nameIdx, "'" + name + "' writes its zero: write " + name + "{}",
                        {{m_Code[d.initFirstIdx].offset, End(d.initLastIdx) - m_Code[d.initFirstIdx].offset, "{}", 0}});
                break;
            }
        }
    }

    // `float x{}, y{};` as a member becomes one declaration per line. A comment after the declaration was
    // about all of its members, so it moves to its own line above them.
    void ReportSeveralMembers(const Declaration& decl)
    {
        const std::size_t typeBegin{m_Code[decl.firstIdx].offset};
        const std::string type{m_Src.substr(typeBegin, m_Code[decl.declarators.front().firstIdx].offset - typeBegin)};
        const std::string indent{IndentOf(m_Src, typeBegin)};
        std::vector<Edit> edits{};
        for (std::size_t k{1}; k < decl.declarators.size(); ++k)
        {
            const Token& comma{m_Code[decl.declarators[k].firstIdx - 1]};
            const std::size_t next{m_Code[decl.declarators[k].firstIdx].offset};
            edits.push_back({comma.offset, next - comma.offset, ";\n" + indent + type, 1});
        }
        const Token& semicolon{m_Code[decl.endIdx]};
        const std::size_t semicolonEnd{End(decl.endIdx)};
        const auto comment = std::find_if(m_Comments.begin(), m_Comments.end(), [&](const Token& c)
                                          { return c.offset > semicolon.offset && c.line == semicolon.line; });
        const bool codeBefore{comment != m_Comments.end() &&
                              !IsBlank(m_Src.substr(semicolonEnd, comment->offset - semicolonEnd))};
        if (comment != m_Comments.end() && !codeBefore && comment->text.starts_with("//"))
        {
            edits.push_back({LineStart(m_Src, typeBegin), 0, indent + std::string{comment->text} + "\n", 0});
            edits.push_back({semicolonEnd, comment->offset + comment->text.size() - semicolonEnd, "", 2});
        }
        Report("members.one-per-declaration", decl.declarators.front().nameIdx,
               "several members in one declaration: one member per line", std::move(edits));
    }

    // Whether `name` may write its zero (`LIMIT{0}`): it follows init.braces' `explicit-zero-names` style
    // ("UPPER_SNAKE_CASE" for constants). Without that option no name may.
    bool MayWriteZero(std::string_view name) const
    {
        const std::string style{m_Rules.Text("init.braces", "explicit-zero-names")};
        return !style.empty() && MatchesNameStyle(name, style);
    }

    // The text between the brackets of a Brace or Paren initialiser, trimmed.
    std::string InnerText(const Declarator& d) const
    {
        if (d.initLastIdx == d.initFirstIdx + 1)
            return {};
        std::string text{Slice(d.initFirstIdx + 1, d.initLastIdx - 1)};
        return text;
    }

    bool HasTopLevelComma(const Declarator& d) const
    {
        const Cursor c{m_Code, d.initLastIdx};
        for (std::size_t j{d.initFirstIdx + 1}; j < d.initLastIdx;)
        {
            if (c.Is(j, ","))
                return true;
            j = c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{") ? c.SkipBalanced(j).value_or(d.initLastIdx) : j + 1;
        }
        return false;
    }

    // The index after the bracket that closes the one at `idx`.
    std::size_t FindClose(std::size_t idx) const
    {
        return Cursor{m_Code, m_Code.size()}.SkipBalanced(idx).value_or(m_Code.size());
    }

    std::string_view m_Src{};
    const std::vector<Token>& m_Code;
    const std::vector<Token>& m_Comments;
    const TypeFacts& m_Facts;
    const Rules& m_Rules;
    bool m_InUnion{};  // while checking the members of a union
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckDeclarations(std::string_view src, const std::vector<Token>& code,
                                         const std::vector<Token>& comments, const TypeFacts& facts, const Rules& rules)
{
    return DeclarationChecker{src, code, comments, facts, rules}.Run();
}

}  // namespace convention_check
