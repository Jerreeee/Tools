#include "Structure.h"

#include "Tokens.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

namespace convention_check
{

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

// Reads `code` with bounds: tokens at or after `end` match nothing.

bool Cursor::Is(std::size_t idx, std::string_view text) const
{
    return idx < m_End && m_Code[idx].kind != TokenKind::Literal && m_Code[idx].kind != TokenKind::Preprocessor &&
           m_Code[idx].text == text;
}

std::optional<std::size_t> Cursor::SkipBalanced(std::size_t idx) const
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

std::optional<std::size_t> Cursor::SkipAngles(std::size_t idx) const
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
            const bool initItem{initList && (c.IsIdent(i - 1) || c.Is(i - 1, ">"))};  // m_X{x}, Base<T>{x}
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

namespace
{

// At a `>`: the index of the `<` it closes, or 0 when there is none.
std::size_t OpeningAngle(const Cursor& c, std::size_t idx)
{
    int depth{};
    for (std::size_t open{idx}; open > 0; --open)
    {
        if (c.Is(open, ">"))
            ++depth;
        else if (c.Is(open, "<") && --depth == 0)
            return open;
    }
    return 0;
}

}  // namespace

std::size_t QualifiedStart(const std::vector<Token>& code, std::size_t idx)
{
    const Cursor c{code, code.size()};
    std::size_t start{idx};
    while (start >= 2 && c.Is(start - 1, "::"))
    {
        std::size_t before{start - 2};
        if (c.Is(before, ">"))
        {
            before = OpeningAngle(c, before);
            if (before == 0)
                break;
            --before;
        }
        if (!c.IsName(before))
            break;
        start = before;
    }
    return start;
}

bool IsFunctionDeclaration(const std::vector<Token>& code, std::size_t idx)
{
    const Cursor c{code, code.size()};
    const std::size_t start{QualifiedStart(code, idx)};
    std::size_t j{start};
    bool typeSeen{};
    while (j > 0)
    {
        const std::size_t prev{j - 1};
        if (c.Is(prev, ">"))
        {
            j = OpeningAngle(c, prev);
            typeSeen = true;
            continue;
        }
        const bool word{c.IsIdent(prev) &&
                        !IsWordIn(code[prev].text, {"return", "co_return", "co_yield", "throw", "else", "case", "new",
                                                    "delete", "sizeof", "alignof", "and", "or", "not"})};
        if (word || c.Is(prev, "::") || c.Is(prev, "*") || c.Is(prev, "&"))
        {
            typeSeen = typeSeen || word;
            j = prev;
            continue;
        }
        break;
    }
    const bool statementStart{j == 0 || c.Is(j - 1, ";") || c.Is(j - 1, "{") || c.Is(j - 1, "}") || c.Is(j - 1, ":") ||
                              code[j - 1].kind == TokenKind::Preprocessor};
    return typeSeen && statementStart && j < start;
}

}  // namespace convention_check
