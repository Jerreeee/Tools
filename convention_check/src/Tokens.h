#pragma once
// The tokenizer: C++ source as identifiers, numbers, literals, punctuation, comments and whole preprocessor lines.
#include <cstddef>
#include <string_view>
#include <vector>

namespace convention_check
{

enum class TokenKind
{
    Identifier,
    Number,
    Literal,  // string or character literal, raw strings included
    Punct,
    Comment,
    Preprocessor,  // a whole preprocessor line, continuation lines included
};

struct Token
{
    TokenKind kind{};
    std::string_view text{};
    std::size_t offset{};
    int line{};
    bool startsLine{};  // only whitespace before it on its line
};

bool IsIdentStart(char c);
bool IsIdentChar(char c);
bool IsDigit(char c);
bool IsSpace(char c);  // whitespace other than a newline

/// The tokens of `src`. Comments, string literals (raw strings included) and preprocessor lines are single tokens,
/// so nothing inside them is mistaken for code. `::` and `->` are one token; every other punctuator is one
/// character (`>>` is two `>`).
std::vector<Token> Tokenize(std::string_view src);

/// The tokens without comments (what the parsers see), and the comments.
struct SplitTokens
{
    std::vector<Token> code{};
    std::vector<Token> comments{};
};
SplitTokens Split(const std::vector<Token>& tokens);

}  // namespace convention_check
