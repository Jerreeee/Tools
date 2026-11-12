#pragma once
// A statement parser that only understands control flow: if / else chains, loops, do, switch, try, blocks, labels
// and preprocessor lines. Any other statement is Plain and runs to the next `;` outside brackets.
#include "Tokens.h"

#include <cstddef>
#include <string_view>
#include <vector>

namespace convention_check
{

enum class NodeKind
{
    Plain,  // any statement that is not control flow, up to its `;`
    Empty,  // a lone `;`
    Block,
    If,
    Loop,  // for, while
    Do,
    Switch,
    Try,
    Label,  // case X:, default:, name:
    Preprocessor,
};

struct Node
{
    NodeKind kind{};
    std::size_t firstIdx{};  // first and last code token
    std::size_t lastIdx{};
    // If: the token that starts each branch (`if` or `else`), one per child. Loop, Do: the keyword.
    std::vector<std::size_t> keywordIdxs{};
    // Block, Switch, Try: the statements and blocks inside. If: one body per branch. Loop, Do: the body.
    std::vector<Node> children{};
    bool hasElse{};  // If only
    bool hasMultiLineLambda{};  // Plain only: contains a `{ ...; }` spanning several lines
};

// Parses the control statements of one file. `code` holds the tokens without comments.
class Parser final
{
public:
    explicit Parser(const std::vector<Token>& code) : m_Code{code}, m_Visited(code.size(), false) {}

    /// Whether the token at `idx` (a control keyword or the `{` of a block) was parsed as part of an earlier
    /// statement.
    bool IsVisited(std::size_t idx) const { return m_Visited[idx]; }

    /// Parses the statement that starts at `idx` (a control keyword or a `{`).
    Node ParseAt(std::size_t idx);

private:
    bool AtEnd() const { return m_Pos >= m_Code.size(); }

    bool Is(std::string_view text, std::size_t ahead = 0) const;

    static bool IsOpener(std::string_view t) { return t == "(" || t == "[" || t == "{"; }

    static bool IsCloser(std::string_view t) { return t == ")" || t == "]" || t == "}"; }

    // At an opening bracket: skips past its matching closer.
    void SkipBalanced();

    void SkipAttributes();

    void MarkKeyword(Node& node);

    // The body of a control statement: preprocessor lines in front of it (`else` / `#endif` / `{`) are skipped.
    Node ParseBody();

    Node ParseStatement();

    // `if`, then any number of `else if` and an optional `else`.
    void ParseIf(Node& node);

    // After `if`: `constexpr`, `!` and `consteval`, then the parenthesised condition.
    void ParseCondition();

    // Up to and including the next `;` outside brackets. Stops before a closer that has no opener in the statement
    // (the end of the enclosing block), but always takes at least one token.
    void ParsePlain(Node& node);

    const std::vector<Token>& m_Code;
    std::vector<bool> m_Visited{};  // control keywords and block braces already parsed
    std::size_t m_Pos{};
};

}  // namespace convention_check
