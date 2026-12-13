#include "Tokens.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

bool IsIdentStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

bool IsIdentChar(char c) { return IsIdentStart(c) || (c >= '0' && c <= '9'); }

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v'; }

namespace
{

// Skips the literal whose opening quote is at `pos`; returns the position after it. A raw string runs to
// `)delimiter"`; an unterminated ordinary literal stops at the end of its line.
std::size_t SkipLiteral(std::string_view src, std::size_t pos, bool raw)
{
    if (raw)
    {
        const std::size_t open{src.find('(', pos)};
        if (open == std::string_view::npos)
            return src.size();
        const std::string closing{")" + std::string{src.substr(pos + 1, open - pos - 1)} + "\""};
        const std::size_t close{src.find(closing, open)};
        return close == std::string_view::npos ? src.size() : close + closing.size();
    }
    const char quote{src[pos]};
    ++pos;
    while (pos < src.size() && src[pos] != quote && src[pos] != '\n')
        pos += src[pos] == '\\' ? 2 : 1;
    return std::min(pos + 1, src.size());
}

}  // namespace

std::vector<Token> Tokenize(std::string_view src)
{
    std::vector<Token> tokens{};
    std::size_t pos{};
    int line{1};
    bool lineStart{true};
    while (pos < src.size())
    {
        const char c{src[pos]};
        if (c == '\n')
        {
            ++line;
            lineStart = true;
            ++pos;
            continue;
        }
        if (IsSpace(c))
        {
            ++pos;
            continue;
        }

        const std::size_t begin{pos};
        const char next{pos + 1 < src.size() ? src[pos + 1] : '\0'};
        TokenKind kind{TokenKind::Punct};
        if (c == '#' && lineStart)
        {
            kind = TokenKind::Preprocessor;
            while (pos < src.size() && !(src[pos] == '\n' && src[pos - 1] != '\\'))
                ++pos;
        }
        else if (c == '/' && next == '/')
        {
            kind = TokenKind::Comment;
            while (pos < src.size() && src[pos] != '\n')
                ++pos;
        }
        else if (c == '/' && next == '*')
        {
            kind = TokenKind::Comment;
            const std::size_t end{src.find("*/", pos + 2)};
            pos = end == std::string_view::npos ? src.size() : end + 2;
        }
        else if (IsIdentStart(c))
        {
            kind = TokenKind::Identifier;
            while (pos < src.size() && IsIdentChar(src[pos]))
                ++pos;
            const std::string_view ident{src.substr(begin, pos - begin)};
            const char quote{pos < src.size() ? src[pos] : '\0'};
            const bool prefix{ident == "L" || ident == "u" || ident == "U" || ident == "u8"};
            const bool rawPrefix{ident == "R" || ident == "LR" || ident == "uR" || ident == "UR" || ident == "u8R"};
            if ((prefix && (quote == '"' || quote == '\'')) || (rawPrefix && quote == '"'))
            {
                kind = TokenKind::Literal;
                pos = SkipLiteral(src, pos, rawPrefix);
            }
        }
        else if (IsDigit(c) || (c == '.' && IsDigit(next)))
        {
            kind = TokenKind::Number;
            ++pos;
            while (pos < src.size())
            {
                const char d{src[pos]};
                const char prev{src[pos - 1]};
                const bool exponentSign{(d == '+' || d == '-') &&
                                        (prev == 'e' || prev == 'E' || prev == 'p' || prev == 'P')};
                if (!IsIdentChar(d) && d != '.' && d != '\'' && !exponentSign)
                    break;
                ++pos;
            }
        }
        else if (c == '"' || c == '\'')
        {
            kind = TokenKind::Literal;
            pos = SkipLiteral(src, pos, false);
        }
        else if ((c == ':' && next == ':') || (c == '-' && next == '>'))
            pos += 2;
        else
            ++pos;

        tokens.push_back({kind, src.substr(begin, pos - begin), begin, line, lineStart});
        line += int(std::count(src.begin() + std::ptrdiff_t(begin), src.begin() + std::ptrdiff_t(pos), '\n'));
        lineStart = false;
    }
    return tokens;
}

SplitTokens Split(const std::vector<Token>& tokens)
{
    SplitTokens result{};
    for (const Token& t : tokens)
        (t.kind == TokenKind::Comment ? result.comments : result.code).push_back(t);
    return result;
}

}  // namespace convention_check
