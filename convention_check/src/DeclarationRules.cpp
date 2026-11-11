#include "DeclarationRules.h"

#include "Edits.h"
#include "Statements.h"
#include "Tokens.h"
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

// ---- token helpers --------------------------------------------------------------------------------------------

bool IsWordIn(std::string_view word, std::initializer_list<std::string_view> words)
{
    return std::find(words.begin(), words.end(), word) != words.end();
}

// Words that start a statement which is never a variable declaration.
bool IsStopWord(std::string_view word)
{
    return IsWordIn(word,
                    {"return",    "co_return", "co_yield", "co_await", "throw",         "delete",  "goto",    "using",
                     "typedef",   "namespace", "friend",   "template", "static_assert", "class",   "struct",  "union",
                     "enum",      "explicit",  "virtual",  "operator", "case",          "default", "public",  "private",
                     "protected", "break",     "continue", "new",      "sizeof",        "alignof", "alignas", "concept",
                     "requires",  "asm",       "export",   "module",   "import",        "if",      "else",    "for",
                     "while",     "do",        "switch",   "try",      "catch",         "this",    "true",    "false",
                     "nullptr",   "consteval"});
}

bool IsSpecifierWord(std::string_view word)
{
    return IsWordIn(word, {"static", "constexpr", "inline", "const", "volatile", "mutable", "thread_local", "constinit",
                           "extern", "register"});
}

bool IsBuiltinWord(std::string_view word)
{
    return IsWordIn(word, {"void", "bool", "char", "char8_t", "char16_t", "char32_t", "wchar_t", "short", "int", "long",
                           "signed", "unsigned", "float", "double", "auto"});
}

// Standard aliases of arithmetic types: {} and {0} mean the same for them.
bool IsStdScalar(std::string_view word)
{
    return IsWordIn(word, {"size_t", "ptrdiff_t", "intptr_t", "uintptr_t", "int8_t", "int16_t", "int32_t", "int64_t",
                           "uint8_t", "uint16_t", "uint32_t", "uint64_t"});
}

bool IsKeyword(std::string_view word)
{
    return IsStopWord(word) || IsSpecifierWord(word) || IsBuiltinWord(word) || word == "typename" ||
           word == "decltype" || word == "noexcept" || word == "override" || word == "final";
}

bool IsZeroLiteral(std::string_view text)
{
    return IsWordIn(text, {"0", "0u", "0U", "0l", "0L", "0ul", "0UL", "0ull", "0ULL", "0ll", "0LL", "0.0", "0.0f",
                           "0.0F", "false", "nullptr", "'\\0'"});
}

bool IsUpperSnake(std::string_view name)
{
    const bool letters{std::any_of(name.begin(), name.end(), [](char c) { return c >= 'A' && c <= 'Z'; })};
    return letters && std::all_of(name.begin(), name.end(),
                                  [](char c) { return (c >= 'A' && c <= 'Z') || IsDigit(c) || c == '_'; });
}

// Reads `code` with bounds: tokens at or after `end` match nothing.
class Cursor
{
public:
    Cursor(const std::vector<Token>& code, std::size_t end) : m_Code{code}, m_End{std::min(end, code.size())} {}

    bool Is(std::size_t idx, std::string_view text) const
    {
        return idx < m_End && m_Code[idx].kind != TokenKind::Literal && m_Code[idx].kind != TokenKind::Preprocessor &&
               m_Code[idx].text == text;
    }

    bool IsIdent(std::size_t idx) const { return idx < m_End && m_Code[idx].kind == TokenKind::Identifier; }

    bool IsName(std::size_t idx) const { return IsIdent(idx) && !IsKeyword(m_Code[idx].text); }

    std::string_view Text(std::size_t idx) const { return idx < m_End ? m_Code[idx].text : std::string_view{}; }

    // At an opening bracket: the index after its matching closer, or nothing when it is not closed before the end.
    std::optional<std::size_t> SkipBalanced(std::size_t idx) const
    {
        int depth{};
        for (std::size_t i{idx}; i < m_End; ++i)
        {
            if (Is(i, "(") || Is(i, "[") || Is(i, "{"))
                ++depth;
            else if ((Is(i, ")") || Is(i, "]") || Is(i, "}")) && --depth == 0)
                return i + 1;
        }
        return std::nullopt;
    }

    // At a `<`: the index after its matching `>`, or nothing when there is none before a `;` or the end.
    std::optional<std::size_t> SkipAngles(std::size_t idx) const
    {
        int depth{};
        for (std::size_t i{idx}; i < m_End; ++i)
        {
            if (Is(i, ";"))
                return std::nullopt;
            if (Is(i, "(") || Is(i, "[") || Is(i, "{"))
            {
                const std::optional<std::size_t> after{SkipBalanced(i)};
                if (!after)
                    return std::nullopt;
                i = *after - 1;
            }
            else if (Is(i, "<"))
                ++depth;
            else if (Is(i, ">") && --depth == 0)
                return i + 1;
        }
        return std::nullopt;
    }

private:
    const std::vector<Token>& m_Code;
    std::size_t m_End{};
};

// ---- declarations ---------------------------------------------------------------------------------------------

enum class Context
{
    Member,  // in a class, struct or union body
    Namespace,  // at file or namespace scope
    Local,  // a statement in a function or lambda body
    ForInit,  // the first part of a for header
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
    std::string_view baseName{};  // the type's last name without template arguments: Query for ecs::Query<A>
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

struct TypeBody
{
    std::size_t nameIdx{};  // == open when the type has no name
    std::size_t open{};
    std::size_t close{};
    std::size_t keywordIdx{};  // class, struct or union (namespaces: unused)
};

// The class, struct and union definitions of a file (enums have no members to check).
std::vector<TypeBody> FindTypeBodies(const std::vector<Token>& code)
{
    const Cursor c{code, code.size()};
    std::vector<TypeBody> bodies{};
    for (std::size_t i{}; i < code.size(); ++i)
    {
        if (!(c.Is(i, "class") || c.Is(i, "struct") || c.Is(i, "union")) || (i > 0 && c.Is(i - 1, "enum")))
            continue;
        std::size_t j{i + 1};
        while (c.Is(j, "[") && c.Is(j + 1, "["))
            j = c.SkipBalanced(j).value_or(code.size());
        if (c.Is(j, "alignas") && c.Is(j + 1, "("))
            j = c.SkipBalanced(j + 1).value_or(code.size());
        TypeBody body{};
        body.keywordIdx = i;
        if (c.IsName(j))
        {
            body.nameIdx = j;
            ++j;
            while (c.Is(j, "::") && c.IsName(j + 1))
            {
                body.nameIdx = j + 1;
                j += 2;
            }
            if (c.Is(j, "<"))
                j = c.SkipAngles(j).value_or(code.size());
            if (c.Is(j, "final"))
                ++j;
            if (!c.Is(j, "{") && !c.Is(j, ":"))
                continue;
            while (j < code.size() && !c.Is(j, "{") && !c.Is(j, ";"))
                ++j;
        }
        if (!c.Is(j, "{"))
            continue;
        body.open = j;
        if (body.nameIdx == 0)
            body.nameIdx = j;
        const std::optional<std::size_t> after{c.SkipBalanced(j)};
        if (!after)
            continue;
        body.close = *after - 1;
        bodies.push_back(body);
    }
    return bodies;
}

// The bodies of `namespace name {`, `namespace a::b {`, `inline namespace` and anonymous namespaces.
std::vector<TypeBody> FindNamespaceBodies(const std::vector<Token>& code)
{
    const Cursor c{code, code.size()};
    std::vector<TypeBody> bodies{};
    for (std::size_t i{}; i < code.size(); ++i)
    {
        if (!c.Is(i, "namespace"))
            continue;
        std::size_t j{i + 1};
        while (c.IsName(j) || c.Is(j, "::"))
            ++j;
        if (!c.Is(j, "{"))
            continue;
        const std::optional<std::size_t> after{c.SkipBalanced(j)};
        if (after)
            bodies.push_back({j, j, *after - 1});
    }
    return bodies;
}

// One member of a type body: a declaration up to its `;`, or a function, constructor or nested type with a body.
struct Member
{
    std::size_t first{};
    std::size_t last{};  // the `;`, or the `{` of the body
    bool hasBody{};
};

// The members of the tokens [first, end): a type body, a namespace body or the file.
std::vector<Member> SplitMembers(const std::vector<Token>& code, std::size_t first, std::size_t end)
{
    const Cursor c{code, end};
    std::vector<Member> members{};
    std::size_t i{first};
    std::size_t start{i};
    bool sawParen{};
    bool initList{};
    const auto restart = [&](std::size_t next)
    {
        i = next;
        start = next;
        sawParen = false;
        initList = false;
    };
    while (i < end)
    {
        if (i == start && code[i].kind == TokenKind::Preprocessor)
        {
            restart(i + 1);
            continue;
        }
        if (i == start && (c.Is(i, "public") || c.Is(i, "private") || c.Is(i, "protected")) && c.Is(i + 1, ":"))
        {
            restart(i + 2);
            continue;
        }
        if (c.Is(i, "(") || c.Is(i, "["))
        {
            sawParen = sawParen || c.Is(i, "(");
            i = c.SkipBalanced(i).value_or(end);
            continue;
        }
        if (c.Is(i, ":") && sawParen)
        {
            initList = true;
            ++i;
            continue;
        }
        if (c.Is(i, "{"))
        {
            const bool initItem{initList && c.IsIdent(i - 1)};
            const bool nestedType{c.Is(start, "class") || c.Is(start, "struct") || c.Is(start, "union") ||
                                  c.Is(start, "enum") || c.Is(start, "namespace") ||
                                  (c.Is(start, "inline") && c.Is(start + 1, "namespace")) ||
                                  (c.Is(start, "extern") && code[start + 1].kind == TokenKind::Literal)};
            const std::size_t after{c.SkipBalanced(i).value_or(end)};
            if (!initItem && (sawParen || nestedType))
            {
                members.push_back({start, i, true});
                restart(c.Is(after, ";") ? after + 1 : after);
                continue;
            }
            i = after;  // a brace initialiser
            continue;
        }
        if (c.Is(i, ";"))
        {
            members.push_back({start, i, false});
            restart(i + 1);
            continue;
        }
        ++i;
    }
    return members;
}

// Whether the `{` at `idx` opens the body of a function or lambda (or a block of one): after `)`, after a lambda's
// `]`, after a constructor's initialiser list, after a trailing specifier or a trailing return type.
bool IsCodeBody(const std::vector<Token>& code, std::size_t idx)
{
    if (idx == 0)
        return false;
    const Cursor c{code, code.size()};
    const std::size_t prev{idx - 1};
    if (c.Is(prev, ")") || c.Is(prev, "}"))
        return true;
    if (c.IsIdent(prev) && IsWordIn(code[prev].text, {"const", "noexcept", "override", "final", "mutable", "try"}))
        return true;
    if (c.Is(prev, "]"))
    {
        // A lambda's capture list, not a subscript or an array bound: nothing name-like before its `[`.
        int depth{};
        for (std::size_t j{prev + 1}; j-- > 0;)
        {
            if (c.Is(j, "]"))
                ++depth;
            else if (c.Is(j, "[") && --depth == 0)
            {
                if (j == 0)
                    return true;
                const bool nameBefore{(c.IsIdent(j - 1) && !c.Is(j - 1, "return")) || c.Is(j - 1, ")") ||
                                      c.Is(j - 1, "]") || c.Is(j - 1, ">")};
                return !nameBefore;
            }
        }
        return false;
    }
    // A trailing return type: walk back over the type to the `->`.
    std::size_t j{prev};
    while (j > 0)
    {
        if (c.Is(j, ">"))
        {
            int depth{};
            for (; j > 0; --j)
            {
                if (c.Is(j, ">"))
                    ++depth;
                else if (c.Is(j, "<") && --depth == 0)
                    break;
            }
            --j;
        }
        else if (c.IsIdent(j) || c.Is(j, "::") || c.Is(j, "*") || c.Is(j, "&"))
            --j;
        else
            break;
    }
    return c.Is(j, "->");
}

// ---- the rules ------------------------------------------------------------------------------------------------

class DeclarationChecker
{
public:
    DeclarationChecker(std::string_view src, const std::vector<Token>& code, const std::vector<Token>& comments,
                       const TypeFacts& facts)
        : m_Src{src}, m_Code{code}, m_Comments{comments}, m_Facts{facts}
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
        for (const Node& child : node.children)
            Walk(child);
    }

    // `for (init; ...)`: the init part, up to the first `;` inside the parentheses.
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
            j = c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{") ? c.SkipBalanced(j).value_or(m_Code.size()) : j + 1;
        }
    }

    std::size_t End(std::size_t idx) const { return m_Code[idx].offset + m_Code[idx].text.size(); }

    std::string Slice(std::size_t firstIdx, std::size_t lastIdx) const
    {
        return std::string{m_Src.substr(m_Code[firstIdx].offset, End(lastIdx) - m_Code[firstIdx].offset)};
    }

    void Report(std::size_t idx, std::string message, std::vector<Edit> edits)
    {
        Violation v{};
        v.line = m_Code[idx].line;
        v.message = std::move(message);
        v.edits = std::move(edits);
        m_Violations.push_back(std::move(v));
    }

    // 2.3: the keyword decides. A class's data members are m_PascalCase (public ones too), a struct's camelCase
    // without a prefix. Static members and constants are named by clang-tidy (s_, UPPER_SNAKE_CASE).
    void CheckMemberNames(const Declaration& decl, std::string_view keyword)
    {
        if (decl.isStatic || decl.isConstexpr || keyword == "union")
            return;
        const bool isClass{keyword == "class"};
        for (const Declarator& d : decl.declarators)
        {
            const std::string_view name{m_Code[d.nameIdx].text};
            const bool prefixed{name.size() > 2 && name.starts_with("m_") && name[2] >= 'A' && name[2] <= 'Z'};
            const bool camel{!name.empty() && name.front() >= 'a' && name.front() <= 'z' &&
                             name.find('_') == std::string_view::npos};
            if (isClass && !prefixed)
                Report(d.nameIdx,
                       "'" + std::string{name} + "' is a data member of a class: write m_PascalCase (CONVENTIONS 2.3)",
                       {});
            else if (!isClass && !camel)
                Report(d.nameIdx,
                       "'" + std::string{name} + "' is a data member of a struct: write camelCase (CONVENTIONS 2.3)",
                       {});
        }
    }

    void Check(const Declaration& decl, Context context)
    {
        for (const Declarator& d : decl.declarators)
            CheckDeclarator(decl, d, context);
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
                    Report(d.nameIdx, "'" + name + "' has no initialiser: write " + name + "{} (CONVENTIONS 4.1.1)",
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
                    !IsUpperSnake(name))
                    value = "{}";
                else if (!(m_Code[valueFirst].text == "{" && valueLast + 1 == FindClose(valueFirst)))
                    value = "{" + value + "}";
                Report(d.nameIdx, "'" + name + "' is initialised with =: write " + name + "{value} (CONVENTIONS 4.1)",
                       {{End(d.lastIdx), End(valueLast) - End(d.lastIdx), value, 0}});
                break;
            }
            case InitKind::Paren:
            {
                if (!zeroIsBraces)
                    break;  // a class type may need () (4.1.3)
                const std::string inner{InnerText(d)};
                const bool zero{IsZeroLiteral(inner) && !IsUpperSnake(name)};
                Report(d.nameIdx, "'" + name + "' is initialised with (): write " + name + "{value} (CONVENTIONS 4.1)",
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
                    Report(d.nameIdx, "'" + name + "' is auto: initialise it with = (CONVENTIONS 4.1.3)",
                           std::move(edits));
                }
                else if (zeroIsBraces && IsZeroLiteral(inner) && !IsUpperSnake(name))
                    Report(
                        d.nameIdx, "'" + name + "' writes its zero: write " + name + "{} (CONVENTIONS 4.1)",
                        {{m_Code[d.initFirstIdx].offset, End(d.initLastIdx) - m_Code[d.initFirstIdx].offset, "{}", 0}});
                break;
            }
        }
    }

    // 3.4: `float x{}, y{};` as a member becomes one declaration per line. A comment after the declaration was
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
        Report(decl.declarators.front().nameIdx,
               "several members in one declaration: one member per line (CONVENTIONS 3.4)", std::move(edits));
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
    bool m_InUnion{};  // while checking the members of a union
    std::vector<Violation> m_Violations{};
};

}  // namespace

// ---- type facts -----------------------------------------------------------------------------------------------

void TypeFacts::Collect(const std::vector<Token>& code)
{
    const Cursor c{code, code.size()};
    for (const TypeBody& type : FindTypeBodies(code))
    {
        if (type.nameIdx == type.open)
            continue;
        const std::string_view name{code[type.nameIdx].text};
        bool hasConstructor{};
        bool hasDefault{};
        for (const Member& member : SplitMembers(code, type.open + 1, type.close))
        {
            std::size_t i{member.first};
            while (c.Is(i, "explicit") || c.Is(i, "constexpr") || c.Is(i, "inline") || c.Is(i, "consteval"))
                ++i;
            if (!c.Is(i, name) || !c.Is(i + 1, "("))
                continue;
            hasConstructor = true;
            const std::size_t close{c.SkipBalanced(i + 1).value_or(code.size()) - 1};
            const bool deleted{c.Is(close + 1, "=") && c.Is(close + 2, "delete")};
            // Default-constructible when every parameter has a default (or there are none).
            bool everyDefaulted{true};
            bool segmentHasDefault{};
            for (std::size_t j{i + 2}; j <= close; ++j)
            {
                if (c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{"))
                {
                    j = c.SkipBalanced(j).value_or(close) - 1;
                    continue;
                }
                if (c.Is(j, "="))
                    segmentHasDefault = true;
                if (c.Is(j, ",") || j == close)
                {
                    if (!segmentHasDefault && !(j == close && j == i + 2))
                        everyDefaulted = false;
                    segmentHasDefault = false;
                }
            }
            if (everyDefaulted && !deleted)
                hasDefault = true;
        }
        if (hasConstructor && !hasDefault)
            m_NoDefault.emplace(name);
    }

    // using Alias = ns::Type<...>;
    for (std::size_t i{}; i + 3 < code.size(); ++i)
    {
        if (!c.Is(i, "using") || !c.IsName(i + 1) || !c.Is(i + 2, "="))
            continue;
        std::string_view target{};
        for (std::size_t j{i + 3}; j < code.size() && !c.Is(j, ";") && !c.Is(j, "<"); ++j)
            if (c.IsName(j))
                target = code[j].text;
        if (!target.empty())
            m_Aliases.emplace(std::string{code[i + 1].text}, std::string{target});
    }
}

bool TypeFacts::HasNoDefaultConstructor(std::string_view name) const
{
    std::string_view current{name};
    for (int hop{}; hop < 8 && !current.empty(); ++hop)
    {
        if (m_NoDefault.contains(current) ||
            IsWordIn(current, {"reference_wrapper", "lock_guard", "scoped_lock", "atomic_ref"}))
            return true;
        const auto alias = m_Aliases.find(current);
        if (alias == m_Aliases.end())
            return false;
        current = alias->second;
    }
    return false;
}

std::vector<Violation> CheckDeclarations(std::string_view src, const std::vector<Token>& code,
                                         const std::vector<Token>& comments, const TypeFacts& facts)
{
    return DeclarationChecker{src, code, comments, facts}.Run();
}

}  // namespace convention_check
