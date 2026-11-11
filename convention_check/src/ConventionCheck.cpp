// Checks the coding conventions that clang-format cannot: the brace rules (single-statement bodies, if / else
// chains, nested loops and conditions; CONVENTIONS 3.1) and a set of rules that can be decided exactly from the
// tokens (attributes, enum class, literals, casts, preprocessor use, comments, ownership and more; the list is in
// RuleChecker). The brace rules can also be fixed.
//
//   convention_check [--fix] [--exclude PATH]... PATH...
//   convention_check --test-expect [--area DIR] FILE...   lines marked expect-error must be exactly the reported ones
//   convention_check --test-fix INPUT EXPECTED            --fix on INPUT must give EXPECTED
//
// A PATH is a file or a directory, searched recursively for .h / .cpp files (third_party, build* and dot
// directories are skipped). The first directory of a path, relative to the current directory, decides which rules
// apply: include/ and src/ are the engine, tests/ may use platform code and its own macros (CONVENTIONS 6, 2.8).
// --area gives a fixture file the rules of that directory. Exit code: 0 clean, 1 violations found or a test failed,
// 2 usage or I/O error.
//
// --fix fixes only the brace rules and rewrites the files in place. It keeps the indentation right for code that
// clang-format already formatted; run clang-format on the fixed files afterwards anyway.
//
// How it works: a tokenizer (comments, string and raw string literals and preprocessor lines are recognised, so
// nothing inside them counts), a small statement parser that only understands control flow, and token patterns.
// For the braces, every `if`, `for`, `while`, `do`, `switch` and `try` is parsed with its bodies; any other
// statement runs to the next `;` outside brackets. Declarations, classes and function bodies are never parsed
// themselves: the control statements inside them are found by scanning the token stream.
//
// The brace cases beyond the examples (multi-line lambdas, switch, comments, preprocessor lines, empty bodies, do)
// are listed at the end of CONVENTIONS 3.1.2. The fixtures in tests/convention_check have an example of every rule.
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{

namespace fs = std::filesystem;

// ---- tokenizer ------------------------------------------------------------------------------------------------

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

bool IsIdentStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

bool IsIdentChar(char c) { return IsIdentStart(c) || (c >= '0' && c <= '9'); }

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v'; }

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

// ---- parser ---------------------------------------------------------------------------------------------------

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
class Parser
{
public:
    explicit Parser(const std::vector<Token>& code) : m_Code{code}, m_Visited(code.size(), false) {}

    bool IsVisited(std::size_t idx) const { return m_Visited[idx]; }

    Node ParseAt(std::size_t idx)
    {
        m_Pos = idx;
        return ParseStatement();
    }

private:
    bool AtEnd() const { return m_Pos >= m_Code.size(); }

    bool Is(std::string_view text, std::size_t ahead = 0) const
    {
        const std::size_t idx{m_Pos + ahead};
        return idx < m_Code.size() && m_Code[idx].kind != TokenKind::Literal && m_Code[idx].text == text;
    }

    static bool IsOpener(std::string_view t) { return t == "(" || t == "[" || t == "{"; }

    static bool IsCloser(std::string_view t) { return t == ")" || t == "]" || t == "}"; }

    // At an opening bracket: skips past its matching closer.
    void SkipBalanced()
    {
        int depth{};
        while (!AtEnd())
        {
            const Token& t{m_Code[m_Pos++]};
            if (t.kind != TokenKind::Punct)
                continue;
            if (IsOpener(t.text))
                ++depth;
            else if (IsCloser(t.text) && --depth == 0)
                return;
        }
    }

    void SkipAttributes()
    {
        while (Is("[") && Is("[", 1))
            SkipBalanced();
    }

    void MarkKeyword(Node& node)
    {
        m_Visited[m_Pos] = true;
        node.keywordIdxs.push_back(m_Pos);
        ++m_Pos;
    }

    // The body of a control statement: preprocessor lines in front of it (`else` / `#endif` / `{`) are skipped.
    Node ParseBody()
    {
        while (!AtEnd() && m_Code[m_Pos].kind == TokenKind::Preprocessor)
            ++m_Pos;
        return ParseStatement();
    }

    Node ParseStatement()
    {
        SkipAttributes();
        Node node{};
        node.firstIdx = m_Pos;
        if (AtEnd())
        {
            node.kind = NodeKind::Empty;
            node.lastIdx = m_Pos;
            return node;
        }
        const Token& t{m_Code[m_Pos]};
        if (t.kind == TokenKind::Preprocessor)
        {
            node.kind = NodeKind::Preprocessor;
            ++m_Pos;
        }
        else if (Is("{"))
        {
            node.kind = NodeKind::Block;
            ++m_Pos;
            while (!AtEnd() && !Is("}"))
                node.children.push_back(ParseStatement());
            ++m_Pos;
        }
        else if (Is(";"))
        {
            node.kind = NodeKind::Empty;
            ++m_Pos;
        }
        else if (Is("if"))
            ParseIf(node);
        else if (Is("for") || Is("while"))
        {
            node.kind = NodeKind::Loop;
            MarkKeyword(node);
            if (Is("("))
                SkipBalanced();
            node.children.push_back(ParseBody());
        }
        else if (Is("do"))
        {
            node.kind = NodeKind::Do;
            MarkKeyword(node);
            node.children.push_back(ParseBody());
            if (Is("while"))
            {
                m_Visited[m_Pos] = true;
                ++m_Pos;
            }
            if (Is("("))
                SkipBalanced();
            if (Is(";"))
                ++m_Pos;
        }
        else if (Is("switch"))
        {
            node.kind = NodeKind::Switch;
            MarkKeyword(node);
            if (Is("("))
                SkipBalanced();
            node.children.push_back(ParseBody());
        }
        else if (Is("try"))
        {
            node.kind = NodeKind::Try;
            ++m_Pos;
            node.children.push_back(ParseStatement());
            while (Is("catch"))
            {
                ++m_Pos;
                if (Is("("))
                    SkipBalanced();
                node.children.push_back(ParseStatement());
            }
        }
        else if (Is("case") || (t.kind == TokenKind::Identifier && Is(":", 1)))
        {
            node.kind = NodeKind::Label;
            while (!AtEnd() && !Is(":"))
                ++m_Pos;
            ++m_Pos;
        }
        else
            ParsePlain(node);
        node.lastIdx = std::min(m_Pos, m_Code.size()) - 1;
        return node;
    }

    // `if`, then any number of `else if` and an optional `else`.
    void ParseIf(Node& node)
    {
        node.kind = NodeKind::If;
        MarkKeyword(node);
        ParseCondition();
        node.children.push_back(ParseBody());
        while (Is("else"))
        {
            node.keywordIdxs.push_back(m_Pos);
            ++m_Pos;
            if (!Is("if"))
            {
                node.hasElse = true;
                node.children.push_back(ParseBody());
                return;
            }
            m_Visited[m_Pos] = true;
            ++m_Pos;
            ParseCondition();
            node.children.push_back(ParseBody());
        }
    }

    // After `if`: `constexpr`, `!` and `consteval`, then the parenthesised condition.
    void ParseCondition()
    {
        while (Is("constexpr") || Is("!") || Is("consteval"))
            ++m_Pos;
        if (Is("("))
            SkipBalanced();
    }

    // Up to and including the next `;` outside brackets. Stops before a closer that has no opener in the statement
    // (the end of the enclosing block), but always takes at least one token.
    void ParsePlain(Node& node)
    {
        node.kind = NodeKind::Plain;
        const std::size_t start{m_Pos};
        struct Open
        {
            bool brace{};
            int line{};
            bool semicolon{};  // a `;` directly inside: a lambda body (or a local class), not a brace initialiser
        };
        std::vector<Open> open{};
        while (!AtEnd())
        {
            const Token& t{m_Code[m_Pos]};
            if (t.kind == TokenKind::Punct)
            {
                if (IsOpener(t.text))
                    open.push_back({t.text == "{", t.line, false});
                else if (IsCloser(t.text))
                {
                    if (open.empty())
                        break;
                    const Open o{open.back()};
                    open.pop_back();
                    if (o.brace && o.semicolon && o.line != t.line)
                        node.hasMultiLineLambda = true;
                }
                else if (t.text == ";")
                {
                    if (open.empty())
                    {
                        ++m_Pos;
                        return;
                    }
                    open.back().semicolon = true;
                }
            }
            ++m_Pos;
        }
        if (m_Pos == start)
            ++m_Pos;
    }

    const std::vector<Token>& m_Code;
    std::vector<bool> m_Visited;  // control keywords already parsed as part of an enclosing statement
    std::size_t m_Pos{};
};

// ---- rules ----------------------------------------------------------------------------------------------------

struct Violation
{
    int line{};
    std::string message{};
    // The fields below are only used by the brace rules, which --fix can repair.
    bool addBraces{};  // else: remove them
    std::size_t keywordIdx{};
    std::size_t bodyFirstIdx{};
    std::size_t bodyLastIdx{};
    int depth{};  // control-flow nesting, orders the closing braces --fix inserts at the same place
};

class Checker
{
public:
    Checker(const std::vector<Token>& code, const std::vector<Token>& comments) : m_Code{code}, m_Comments{comments} {}

    std::vector<Violation> Run()
    {
        Parser parser{m_Code};
        for (std::size_t i{}; i < m_Code.size(); ++i)
        {
            const Token& t{m_Code[i]};
            const bool control{
                t.kind == TokenKind::Identifier &&
                (t.text == "if" || t.text == "for" || t.text == "while" || t.text == "do" || t.text == "switch")};
            if (control && !parser.IsVisited(i))
                Check(parser.ParseAt(i), 0);
        }
        std::sort(m_Violations.begin(), m_Violations.end(),
                  [](const Violation& a, const Violation& b) { return a.keywordIdx < b.keywordIdx; });
        return m_Violations;
    }

private:
    // What a body holds once its braces are taken away: one statement, or several (nullptr).
    const Node* Content(const Node& body) const
    {
        if (body.kind != NodeKind::Block)
            return &body;
        if (body.children.size() != 1 || HasComment(body))
            return nullptr;
        const Node& only{body.children.front()};
        if (only.kind == NodeKind::Preprocessor || only.kind == NodeKind::Label)
            return nullptr;
        return &only;
    }

    // A comment inside the block on its own line or right after the `{` (trailing comments after code don't count).
    bool HasComment(const Node& block) const
    {
        const Token& open{m_Code[block.firstIdx]};
        const std::size_t end{m_Code[block.lastIdx].offset};
        return std::any_of(m_Comments.begin(), m_Comments.end(),
                           [&](const Token& c) {
                               return c.offset > open.offset && c.offset < end && (c.startsLine || c.line == open.line);
                           });
    }

    static bool IsPlain(const Node* content)
    {
        return content != nullptr &&
               (content->kind == NodeKind::Empty || (content->kind == NodeKind::Plain && !content->hasMultiLineLambda));
    }

    // Rule 1: why an if branch with this content needs braces, or nothing.
    static std::optional<std::string> IfReason(const Node* content)
    {
        if (IsPlain(content))
            return std::nullopt;
        return "it " + Describe(content);
    }

    // Rule 2 and 3: why a loop with this content needs braces, or nothing.
    std::optional<std::string> LoopReason(const Node* content) const
    {
        if (IsPlain(content))
            return std::nullopt;
        if (content != nullptr && content->kind == NodeKind::Loop)
        {
            if (const std::optional<std::string> inner{LoopReason(Content(content->children.front()))})
                return "the loop inside needs braces (" + *inner + ")";
            return std::nullopt;
        }
        if (content != nullptr && content->kind == NodeKind::If)
        {
            if (content->hasElse || content->children.size() > 1)
                return "the if inside has an else";
            if (const std::optional<std::string> inner{IfReason(Content(content->children.front()))})
                return "the if inside needs braces (" + *inner + ")";
            return std::nullopt;
        }
        return "it " + Describe(content);
    }

    static std::string Describe(const Node* content)
    {
        if (content == nullptr)
            return "holds several statements";
        switch (content->kind)
        {
            case NodeKind::If:
                return "contains an if";
            case NodeKind::Loop:
            case NodeKind::Do:
                return "contains a loop";
            case NodeKind::Switch:
                return "contains a switch";
            case NodeKind::Try:
                return "contains a try block";
            case NodeKind::Block:
                return "contains a nested block";
            case NodeKind::Plain:
                return content->hasMultiLineLambda ? "contains a multi-line lambda" : "holds several statements";
            default:
                return "holds several statements";
        }
    }

    std::string Name(std::size_t keywordIdx) const
    {
        const std::string_view text{m_Code[keywordIdx].text};
        if (text == "else" && keywordIdx + 1 < m_Code.size() && m_Code[keywordIdx + 1].text == "if")
            return "'else if'";
        return "'" + std::string{text} + "'";
    }

    void Report(std::size_t keywordIdx, const Node& body, bool addBraces, const std::string& why, int depth)
    {
        Violation v{};
        v.line = m_Code[keywordIdx].line;
        v.addBraces = addBraces;
        v.keywordIdx = keywordIdx;
        v.bodyFirstIdx = body.firstIdx;
        v.bodyLastIdx = body.lastIdx;
        v.depth = depth;
        v.message = Name(keywordIdx) + (addBraces ? " body needs braces: " : " body must not have braces: ") + why;
        m_Violations.push_back(v);
    }

    void CheckBody(std::size_t keywordIdx, const Node& body, const std::optional<std::string>& needReason,
                   const std::string& rule, int depth)
    {
        const bool hasBraces{body.kind == NodeKind::Block};
        if (needReason && !hasBraces)
            Report(keywordIdx, body, true, *needReason + " (CONVENTIONS " + rule + ")", depth);
        else if (!needReason && hasBraces)
            Report(keywordIdx, body, false, "its body is one statement (CONVENTIONS " + rule + ")", depth);
        Check(body, depth + 1);
    }

    void Check(const Node& node, int depth)
    {
        switch (node.kind)
        {
            case NodeKind::If:
                for (std::size_t i{}; i < node.children.size(); ++i)
                    CheckBody(node.keywordIdxs[i], node.children[i], IfReason(Content(node.children[i])),
                              "3.1.2 rule 1", depth);
                break;
            case NodeKind::Loop:
            {
                const Node& body{node.children.front()};
                const std::optional<std::string> reason{LoopReason(Content(body))};
                CheckBody(node.keywordIdxs.front(), body, reason, reason ? "3.1.2 rules 2 and 3" : "3.1", depth);
                break;
            }
            case NodeKind::Do:
            {
                const Node& body{node.children.front()};
                if (body.kind != NodeKind::Block)
                    Report(node.keywordIdxs.front(), body, true, "a do loop always has braces", depth);
                Check(body, depth + 1);
                break;
            }
            case NodeKind::Block:
            case NodeKind::Switch:
            case NodeKind::Try:
                for (const Node& child : node.children)
                    Check(child, depth + 1);
                break;
            default:
                break;
        }
    }

    const std::vector<Token>& m_Code;
    const std::vector<Token>& m_Comments;
    std::vector<Violation> m_Violations{};
};

// Which rules apply to a file, from its first directory.
enum class Area
{
    Engine,  // include/, src/
    Tests,  // tests/: may use platform code and its own macros
    Other,
};

bool IsDigitText(std::string_view text) { return !text.empty() && IsDigit(text.front()); }

// The rules that are decided by token patterns. Each one is exact on the project's code: a rule that needs
// judgement or type information is left to review.
class RuleChecker
{
public:
    RuleChecker(const std::vector<Token>& code, const std::vector<Token>& comments, Area area)
        : m_Code{code}, m_Comments{comments}, m_Area{area}
    {}

    std::vector<Violation> Run()
    {
        for (std::size_t i{}; i < m_Code.size(); ++i)
        {
            switch (m_Code[i].kind)
            {
                case TokenKind::Preprocessor:
                    CheckPreprocessor(m_Code[i]);
                    break;
                case TokenKind::Number:
                    CheckNumber(m_Code[i]);
                    break;
                case TokenKind::Identifier:
                    CheckIdentifier(i);
                    break;
                case TokenKind::Punct:
                    CheckPunct(i);
                    break;
                default:
                    break;
            }
        }
        for (const Token& c : m_Comments)
            CheckComment(c);
        return m_Violations;
    }

private:
    bool Is(std::size_t idx, std::string_view text) const
    {
        return idx < m_Code.size() && m_Code[idx].kind != TokenKind::Literal &&
               m_Code[idx].kind != TokenKind::Preprocessor && m_Code[idx].text == text;
    }

    bool IsIdent(std::size_t idx) const { return idx < m_Code.size() && m_Code[idx].kind == TokenKind::Identifier; }

    // The token before `idx`, or a token that matches nothing.
    std::size_t Prev(std::size_t idx) const { return idx == 0 ? m_Code.size() : idx - 1; }

    void Report(int line, const std::string& message)
    {
        Violation v{};
        v.line = line;
        v.message = message;
        m_Violations.push_back(v);
    }

    static bool IsPlatformMacro(std::string_view name)
    {
        static constexpr std::string_view NAMES[]{
            "_MSC_VER",    "_MSC_FULL_VER", "__GNUC__",    "__GNUC_MINOR__", "__clang__",           "__clang_major__",
            "_WIN32",      "_WIN64",        "__linux__",   "__unix__",       "__APPLE__",           "__MACH__",
            "__x86_64__",  "__i386__",      "_M_X64",      "_M_IX86",        "__aarch64__",         "_M_ARM64",
            "__arm__",     "__ANDROID__",   "__MINGW32__", "__EMSCRIPTEN__", "__PRETTY_FUNCTION__", "__FUNCSIG__",
            "__FUNCTION__"};
        return std::find(std::begin(NAMES), std::end(NAMES), name) != std::end(NAMES);
    }

    // Identifiers that may stand before a `const` that is west const (the specifiers of a declaration).
    static bool IsSpecifier(std::string_view word)
    {
        static constexpr std::string_view WORDS[]{
            "static",   "constexpr", "inline",    "extern",   "mutable",  "thread_local", "constinit", "consteval",
            "typename", "friend",    "virtual",   "return",   "case",     "operator",     "using",     "typedef",
            "explicit", "volatile",  "co_return", "co_yield", "throw",    "else",         "do",        "template",
            "class",    "struct",    "enum",      "union",    "public",   "private",      "protected", "noexcept",
            "override", "final",     "requires",  "concept",  "decltype", "sizeof",       "alignof",   "new"};
        return std::find(std::begin(WORDS), std::end(WORDS), word) != std::end(WORDS);
    }

    // Removes `//` and `/* */` comments from a preprocessor line.
    static std::string StripComments(std::string_view text)
    {
        std::string out{};
        for (std::size_t i{}; i < text.size(); ++i)
        {
            if (text.substr(i, 2) == "//")
                break;
            if (text.substr(i, 2) == "/*")
            {
                const std::size_t end{text.find("*/", i + 2)};
                if (end == std::string_view::npos)
                    break;
                i = end + 1;
                out += ' ';
                continue;
            }
            out += text[i];
        }
        return out;
    }

    static std::vector<std::string> Identifiers(std::string_view text)
    {
        std::vector<std::string> names{};
        for (std::size_t i{}; i < text.size();)
        {
            if (IsIdentStart(text[i]) && (i == 0 || !IsIdentChar(text[i - 1])))
            {
                std::size_t end{i};
                while (end < text.size() && IsIdentChar(text[end]))
                    ++end;
                names.emplace_back(text.substr(i, end - i));
                i = end;
            }
            else
                ++i;
        }
        return names;
    }

    // 6 and 2.8: macros, conditional compilation, OS headers and pragmas.
    void CheckPreprocessor(const Token& t)
    {
        const std::string line{StripComments(t.text)};
        const std::vector<std::string> words{Identifiers(line)};
        if (words.empty())
            return;
        const std::string& directive{words.front()};
        const bool tests{m_Area == Area::Tests};
        if ((directive == "define" || directive == "undef") && words.size() > 1)
        {
            const std::string& name{words[1]};
            if (name == "NDEBUG")
                Report(t.line,
                       "#" + directive + " NDEBUG: the build type sets NDEBUG, never a source file (CONVENTIONS 6)");
            else if (!tests && directive == "define" && !name.starts_with("ECS_"))
                Report(t.line, "macro " + name + ": macros are named ECS_UPPER_SNAKE_CASE (CONVENTIONS 2.8)");
        }
        else if (!tests && (directive == "if" || directive == "ifdef" || directive == "ifndef" || directive == "elif" ||
                            directive == "elifdef" || directive == "elifndef"))
        {
            for (std::size_t i{1}; i < words.size(); ++i)
            {
                const std::string& name{words[i]};
                if (name != "defined" && name != "NDEBUG" && !name.starts_with("ECS_") && !IsDigitText(name))
                {
                    Report(t.line, "#" + directive + " tests " + name +
                                       ": only NDEBUG and the project's ECS_ switches may switch code (CONVENTIONS 6)");
                    break;
                }
            }
        }
        else if (!tests && directive == "include")
        {
            const std::size_t open{line.find('<')};
            const std::size_t close{line.find('>', open == std::string::npos ? 0 : open)};
            if (open == std::string::npos || close == std::string::npos)
                return;
            const std::string header{line.substr(open + 1, close - open - 1)};
            static constexpr std::string_view OS_HEADERS[]{"unistd.h",    "windows.h",   "pthread.h",   "dlfcn.h",
                                                           "fcntl.h",     "io.h",        "direct.h",    "intrin.h",
                                                           "x86intrin.h", "immintrin.h", "emmintrin.h", "arm_neon.h"};
            const bool os{header.starts_with("sys/") ||
                          std::find(std::begin(OS_HEADERS), std::end(OS_HEADERS), header) != std::end(OS_HEADERS)};
            if (os)
                Report(t.line,
                       "#include <" + header + ">: standard C++ only, no OS headers or intrinsics (CONVENTIONS 6)");
        }
        else if (!tests && directive == "pragma" && (words.size() < 2 || words[1] != "once"))
            Report(t.line,
                   "#pragma other than once: compiler-specific settings belong in CMakeLists.txt (CONVENTIONS 6)");
    }

    // 4.4: a literal with a point has a digit on both sides of it.
    void CheckNumber(const Token& t)
    {
        const std::string_view text{t.text};
        if (text.starts_with("0x") || text.starts_with("0X") || text.starts_with("0b") || text.starts_with("0B"))
            return;
        const std::size_t point{text.find('.')};
        if (point == std::string_view::npos)
            return;
        if (point == 0 || point + 1 >= text.size() || !IsDigit(text[point + 1]))
            Report(t.line, "literal " + std::string{text} +
                               ": write a digit on both sides of the point (1.0f, 0.5f, 1.0) (CONVENTIONS 4.4)");
    }

    void CheckIdentifier(std::size_t i)
    {
        const Token& t{m_Code[i]};
        const std::string_view word{t.text};
        if (word == "enum")
        {
            if (!Is(i + 1, "class") && !Is(i + 1, "struct") && !Is(Prev(i), "using"))
                Report(t.line, "plain enum: use enum class (CONVENTIONS 2.6)");
            CheckTypeDefinition(i);
        }
        else if (word == "struct" || word == "class" || word == "union")
        {
            if (!Is(Prev(i), "enum"))
                CheckTypeDefinition(i);
        }
        else if (word == "new")
        {
            if (!Is(Prev(i), "operator") && !Is(i + 1, "("))
                Report(t.line, "naked new: hold by value or use std::make_unique (CONVENTIONS 4.9)");
        }
        else if (word == "delete")
        {
            if (!Is(Prev(i), "=") && !Is(Prev(i), "operator"))
                Report(t.line, "naked delete: let an owner (a value, std::unique_ptr) free it (CONVENTIONS 4.9)");
        }
        else if (word == "virtual")
            CheckVirtual(i);
        else if (word == "throw")
        {
            if (m_Area == Area::Engine && !Is(i + 1, ";"))
                Report(t.line, "throw in the engine: report mistakes with ecs::Fatal, recoverable cases with a return "
                               "value (CONVENTIONS 4.7)");
        }
        else if (word == "const")
            CheckEastConst(i);
        else if (m_Area != Area::Tests && (IsPlatformMacro(word) || word == "asm" || word == "__asm__"))
            Report(t.line, std::string{word} + ": no compiler- or platform-specific macros or asm (CONVENTIONS 6)");
    }

    // 4.10: `virtual` is not repeated on a function that has override or final.
    void CheckVirtual(std::size_t i)
    {
        int depth{};
        for (std::size_t j{i + 1}; j < m_Code.size(); ++j)
        {
            if (Is(j, "(") || Is(j, "["))
                ++depth;
            else if (Is(j, ")") || Is(j, "]"))
                --depth;
            else if (depth == 0 && (Is(j, ";") || Is(j, "{")))
                return;
            else if (depth == 0 && (Is(j, "override") || Is(j, "final")))
            {
                Report(m_Code[i].line, "virtual together with " + std::string{m_Code[j].text} +
                                           ": write only override or final (CONVENTIONS 4.10)");
                return;
            }
        }
    }

    // Whether the `>` at `idx` closes a `template <...>` parameter list.
    bool ClosesTemplateHead(std::size_t idx) const
    {
        int depth{};
        for (std::size_t j{idx + 1}; j-- > 0;)
        {
            if (Is(j, ">"))
                ++depth;
            else if (Is(j, "<") && --depth == 0)
                return Is(Prev(j), "template");
            else if (Is(j, ";") || Is(j, "{") || Is(j, "}"))
                return false;
        }
        return false;
    }

    // 4.8: west const (`const T&`, not `T const&`).
    void CheckEastConst(std::size_t i)
    {
        const std::size_t prev{Prev(i)};
        const bool afterType{(IsIdent(prev) && !IsSpecifier(m_Code[prev].text)) ||
                             (Is(prev, ">") && !ClosesTemplateHead(prev))};
        const bool beforeDeclarator{Is(i + 1, "&") || Is(i + 1, "*") || IsIdent(i + 1)};
        if (afterType && beforeDeclarator && !(IsIdent(i + 1) && IsSpecifier(m_Code[i + 1].text)))
            Report(m_Code[i].line, "east const: write const before the type (const T&) (CONVENTIONS 4.8)");
    }

    void CheckPunct(std::size_t i)
    {
        const Token& t{m_Code[i]};
        if (t.text == "[")
        {
            // 4.5: the only attribute is [[noreturn]].
            if (Is(i + 1, "[") && !Is(Prev(i), "[") && IsIdent(i + 2) && m_Code[i + 2].text != "noreturn")
                Report(t.line, "attribute [[" + std::string{m_Code[i + 2].text} +
                                   "]]: the only attribute is [[noreturn]] (CONVENTIONS 4.5)");
            // 4.11: no [=].
            if (Is(i + 1, "=") && (Is(i + 2, "]") || Is(i + 2, ",")))
                Report(t.line, "[=] capture: capture with [&] or list the captures (CONVENTIONS 4.11)");
        }
        else if (t.text == "(")
            CheckCStyleCast(i);
        else if (t.text == "*" && Is(i + 1, "const") && IsIdent(i + 2) && !IsSpecifier(m_Code[i + 2].text))
            Report(t.line, "T* const: a top-level const pointer is not used (CONVENTIONS 4.8)");
    }

    // 4.4: `(float)x` and friends. Only arithmetic types are recognised, so every hit is a cast.
    void CheckCStyleCast(std::size_t i)
    {
        const std::size_t prev{Prev(i)};
        const bool castPosition{
            prev == m_Code.size() ||
            (m_Code[prev].kind == TokenKind::Punct && !Is(prev, ")") && !Is(prev, "]") && !Is(prev, ">")) ||
            Is(prev, "return") || Is(prev, "case") || Is(prev, "co_return") || Is(prev, "co_yield")};
        if (!castPosition)
            return;
        static constexpr std::string_view WORDS[]{"unsigned", "signed", "int",    "long", "short",
                                                  "char",     "float",  "double", "bool"};
        static constexpr std::string_view STD_TYPES[]{"size_t",  "ptrdiff_t", "int8_t",   "int16_t",  "int32_t",
                                                      "int64_t", "uint8_t",   "uint16_t", "uint32_t", "uint64_t"};
        std::size_t j{i + 1};
        bool any{};
        while (j < m_Code.size())
        {
            if (IsIdent(j) && std::find(std::begin(WORDS), std::end(WORDS), m_Code[j].text) != std::end(WORDS))
                ++j;
            else if (Is(j, "std") && Is(j + 1, "::") && IsIdent(j + 2) &&
                     std::find(std::begin(STD_TYPES), std::end(STD_TYPES), m_Code[j + 2].text) != std::end(STD_TYPES))
                j += 3;
            else
                break;
            any = true;
        }
        if (!any || !Is(j, ")"))
            return;
        const std::size_t next{j + 1};
        const bool operand{
            next < m_Code.size() &&
            (m_Code[next].kind == TokenKind::Number || m_Code[next].kind == TokenKind::Literal || Is(next, "(") ||
             (IsIdent(next) && !IsSpecifier(m_Code[next].text) && !Is(next, "const") && !Is(next, "mutable")))};
        if (operand)
            Report(m_Code[i].line, "C-style cast: write float(x) between arithmetic types, a named cast otherwise "
                                   "(CONVENTIONS 4.4)");
    }

    // 3.4: a type is never written on one line. 2.3.1: a struct has no private or protected members.
    void CheckTypeDefinition(std::size_t i)
    {
        const bool isStruct{m_Code[i].text == "struct" && !Is(Prev(i), "enum")};
        std::size_t j{i + 1};
        if (Is(j, "class") || Is(j, "struct"))
            ++j;
        if (IsIdent(j))
        {
            ++j;
            if (Is(j, "final"))
                ++j;
            if (!Is(j, "{") && !Is(j, ":"))
                return;
        }
        else if (!Is(j, "{"))
            return;
        while (j < m_Code.size() && !Is(j, "{") && !Is(j, ";"))
            ++j;
        if (!Is(j, "{"))
            return;
        const std::size_t open{j};
        int depth{};
        for (; j < m_Code.size(); ++j)
        {
            if (Is(j, "{") || Is(j, "(") || Is(j, "["))
                ++depth;
            else if (Is(j, "}") || Is(j, ")") || Is(j, "]"))
            {
                if (--depth == 0)
                    break;
            }
            else if (isStruct && depth == 1 && (Is(j, "private") || Is(j, "protected")) && Is(j + 1, ":"))
                Report(m_Code[j].line, "struct with " + std::string{m_Code[j].text} +
                                           " members: a struct is plain data; make it a class (CONVENTIONS 2.3.1)");
        }
        if (j < m_Code.size() && m_Code[j].line == m_Code[open].line)
            Report(m_Code[i].line, "type on one line: put the braces and every member on their own lines "
                                   "(CONVENTIONS 3.4)");
    }

    // 3.7: no brief tag (the first sentence is the brief), Doxygen commands with @, no references to documents.
    void CheckComment(const Token& c)
    {
        const std::string_view text{c.text};
        if (text.find("@brief") != std::string_view::npos)
            Report(c.line, "@brief: the first sentence is the brief (CONVENTIONS 3.7)");
        if (text.starts_with("///") || text.starts_with("/**"))
        {
            static constexpr std::string_view COMMANDS[]{"\\brief", "\\param", "\\tparam", "\\return", "\\returns",
                                                         "\\pre",   "\\post",  "\\note",   "\\see",    "\\throws"};
            for (const std::string_view command : COMMANDS)
            {
                const std::size_t at{text.find(command)};
                if (at != std::string_view::npos &&
                    (at + command.size() >= text.size() || !IsIdentChar(text[at + command.size()])))
                {
                    Report(c.line, std::string{command} + ": Doxygen commands use @ (CONVENTIONS 3.7)");
                    break;
                }
            }
        }
        const bool docPath{text.find("docs/") != std::string_view::npos ||
                           text.find("CONVENTIONS.md") != std::string_view::npos};
        if (docPath || RefersToNumbered(text, "IMPROVEMENTS") || RefersToNumbered(text, "spec"))
            Report(c.line, "comment refers to a document: write the reason itself (CONVENTIONS 3.7)");
    }

    // `word` followed by a space and a number: a section or item of a document.
    static bool RefersToNumbered(std::string_view text, std::string_view word)
    {
        for (std::size_t at{text.find(word)}; at != std::string_view::npos; at = text.find(word, at + 1))
        {
            const bool wordStart{at == 0 || !IsIdentChar(text[at - 1])};
            const std::size_t after{at + word.size()};
            if (wordStart && after + 1 < text.size() && text[after] == ' ' && IsDigit(text[after + 1]))
                return true;
        }
        return false;
    }

    const std::vector<Token>& m_Code;
    const std::vector<Token>& m_Comments;
    Area m_Area{};
    std::vector<Violation> m_Violations{};
};

struct FileCheck
{
    std::vector<Token> tokens{};  // every token, comments included
    std::vector<Token> code{};  // without comments: the parser's view
    std::vector<Violation> braces{};  // the brace rules (3.1), which --fix repairs
    std::vector<Violation> rules{};  // every other rule
};

FileCheck CheckSource(std::string_view src, Area area)
{
    FileCheck result{};
    result.tokens = Tokenize(src);
    std::vector<Token> comments{};
    for (const Token& t : result.tokens)
        (t.kind == TokenKind::Comment ? comments : result.code).push_back(t);
    result.braces = Checker{result.code, comments}.Run();
    result.rules = RuleChecker{result.code, comments, area}.Run();
    return result;
}

// Both kinds of violation, in line order.
std::vector<Violation> AllViolations(const FileCheck& file)
{
    std::vector<Violation> all{file.braces};
    all.insert(all.end(), file.rules.begin(), file.rules.end());
    std::stable_sort(all.begin(), all.end(), [](const Violation& a, const Violation& b) { return a.line < b.line; });
    return all;
}

// ---- fixing ---------------------------------------------------------------------------------------------------

struct Edit
{
    std::size_t offset{};
    std::size_t length{};  // characters removed at offset
    std::string text{};  // inserted at offset
    int order{};  // among edits at the same offset: lower first
};

std::size_t LineStart(std::string_view src, std::size_t offset)
{
    const std::size_t newline{src.rfind('\n', offset == 0 ? 0 : offset - 1)};
    return offset == 0 || newline == std::string_view::npos ? 0 : newline + 1;
}

std::size_t LineEnd(std::string_view src, std::size_t offset)
{
    const std::size_t newline{src.find('\n', offset)};
    return newline == std::string_view::npos ? src.size() : newline;
}

std::string IndentOf(std::string_view src, std::size_t offset)
{
    const std::size_t start{LineStart(src, offset)};
    std::size_t end{start};
    while (end < src.size() && IsSpace(src[end]))
        ++end;
    return std::string{src.substr(start, end - start)};
}

bool IsBlank(std::string_view text) { return std::all_of(text.begin(), text.end(), IsSpace); }

// Removes the brace at `offset`: its whole line when nothing else is on it.
Edit RemoveBrace(std::string_view src, std::size_t offset)
{
    const std::size_t start{LineStart(src, offset)};
    const std::size_t end{LineEnd(src, offset)};
    if (IsBlank(src.substr(start, offset - start)) && IsBlank(src.substr(offset + 1, end - offset - 1)))
        return {start, std::min(end + 1, src.size()) - start, "", 0};
    return {offset, 1, "", 0};
}

void AddBraces(std::string_view src, const FileCheck& file, const Violation& v, std::vector<Edit>& edits)
{
    const std::vector<Token>& code{file.code};
    const std::string indent{IndentOf(src, code[v.keywordIdx].offset)};
    const Token& first{code[v.bodyFirstIdx]};
    if (first.line > code[v.keywordIdx].line)
        edits.push_back({LineStart(src, first.offset), 0, indent + "{\n", v.depth});
    else
        edits.push_back({first.offset, 0, "\n" + indent + "{\n" + indent + "    ", v.depth});

    const Token& last{code[v.bodyLastIdx]};
    const std::size_t lastEnd{last.offset + last.text.size()};
    const bool codeFollows{v.bodyLastIdx + 1 < code.size() && code[v.bodyLastIdx + 1].line == last.line};
    if (codeFollows)
        edits.push_back({lastEnd, 0, "\n" + indent + "}\n" + indent, -v.depth});
    else
        edits.push_back({LineEnd(src, lastEnd), 0, "\n" + indent + "}", -v.depth});
}

std::string ApplyEdits(std::string_view src, std::vector<Edit> edits)
{
    std::stable_sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b)
                     { return a.offset != b.offset ? a.offset < b.offset : a.order < b.order; });
    std::string out{};
    std::size_t pos{};
    for (const Edit& e : edits)
    {
        if (e.offset < pos)
            continue;  // overlaps an earlier edit; the next pass picks it up again
        out.append(src.substr(pos, e.offset - pos));
        out.append(e.text);
        pos = e.offset + e.length;
    }
    out.append(src.substr(pos));
    return out;
}

// Removals first, then additions, each in its own pass on a fresh parse, so their edits never touch the same
// lines. Returns the fixed text and the brace violations left (normally none).
std::string Fix(std::string src, std::vector<Violation>& remaining)
{
    for (int pass{}; pass < 4; ++pass)
    {
        const FileCheck file{CheckSource(src, Area::Other)};
        remaining = file.braces;
        if (remaining.empty())
            break;
        const bool removing{
            std::any_of(remaining.begin(), remaining.end(), [](const Violation& v) { return !v.addBraces; })};
        std::vector<Edit> edits{};
        for (const Violation& v : remaining)
        {
            if (removing && !v.addBraces)
            {
                edits.push_back(RemoveBrace(src, file.code[v.bodyFirstIdx].offset));
                edits.push_back(RemoveBrace(src, file.code[v.bodyLastIdx].offset));
            }
            else if (!removing)
                AddBraces(src, file, v, edits);
        }
        src = ApplyEdits(src, std::move(edits));
    }
    return src;
}

// ---- files and commands ---------------------------------------------------------------------------------------

std::optional<std::string> ReadFile(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    if (!in)
        return std::nullopt;
    std::ostringstream text{};
    text << in.rdbuf();
    return text.str();
}

bool WriteFile(const fs::path& path, std::string_view text)
{
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out.write(text.data(), std::streamsize(text.size()));
    return bool(out);
}

bool IsSource(const fs::path& path)
{
    const fs::path ext{path.extension()};
    return ext == ".h" || ext == ".cpp";
}

bool IsSkippedDir(const fs::path& dir, const std::vector<fs::path>& excludes)
{
    const std::string name{dir.filename().string()};
    if (name == "third_party" || name.starts_with("build") || (name.starts_with(".") && name != "." && name != ".."))
        return true;
    std::error_code ec{};
    return std::any_of(excludes.begin(), excludes.end(),
                       [&](const fs::path& ex) { return fs::equivalent(dir, ex, ec); });
}

// The source files under `paths`, sorted. Returns false (after printing why) when a path does not exist.
bool CollectFiles(const std::vector<fs::path>& paths, const std::vector<fs::path>& excludes,
                  std::vector<fs::path>& files)
{
    for (const fs::path& path : paths)
    {
        std::error_code ec{};
        if (fs::is_regular_file(path, ec))
        {
            files.push_back(path);
            continue;
        }
        if (!fs::is_directory(path, ec))
        {
            std::fprintf(stderr, "convention_check: no such file or directory: %s\n", path.string().c_str());
            return false;
        }
        fs::recursive_directory_iterator it{path, ec};
        for (; !ec && it != fs::recursive_directory_iterator{}; it.increment(ec))
        {
            if (it->is_directory(ec) && IsSkippedDir(it->path(), excludes))
                it.disable_recursion_pending();
            else if (it->is_regular_file(ec) && IsSource(it->path()))
                files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    return true;
}

Area AreaOf(const fs::path& path)
{
    std::error_code ec{};
    const fs::path relative{fs::proximate(path, ec)};
    if (ec || relative.empty())
        return Area::Other;
    const std::string first{relative.begin()->string()};
    if (first == "include" || first == "src")
        return Area::Engine;
    if (first == "tests")
        return Area::Tests;
    return Area::Other;
}

std::optional<Area> AreaNamed(std::string_view dir)
{
    if (dir == "include" || dir == "src")
        return Area::Engine;
    if (dir == "tests")
        return Area::Tests;
    if (dir == "game" || dir == "app" || dir == "demo" || dir == "tools" || dir == "config")
        return Area::Other;
    return std::nullopt;
}

void Print(const fs::path& path, const std::vector<Violation>& violations)
{
    for (const Violation& v : violations)
        std::printf("%s:%d: %s\n", path.string().c_str(), v.line, v.message.c_str());
}

int RunCheck(const std::vector<fs::path>& paths, const std::vector<fs::path>& excludes, bool fix)
{
    std::vector<fs::path> files{};
    if (!CollectFiles(paths, excludes, files))
        return 2;
    std::size_t total{};
    std::size_t fixedFiles{};
    for (const fs::path& path : files)
    {
        const std::optional<std::string> src{ReadFile(path)};
        if (!src)
        {
            std::fprintf(stderr, "convention_check: cannot read %s\n", path.string().c_str());
            return 2;
        }
        const Area area{AreaOf(path)};
        FileCheck file{CheckSource(*src, area)};
        if (fix && !file.braces.empty())
        {
            std::vector<Violation> remaining{};
            const std::string fixed{Fix(*src, remaining)};
            if (!WriteFile(path, fixed))
            {
                std::fprintf(stderr, "convention_check: cannot write %s\n", path.string().c_str());
                return 2;
            }
            std::printf("fixed %s\n", path.string().c_str());
            ++fixedFiles;
            file = CheckSource(fixed, area);
        }
        const std::vector<Violation> violations{AllViolations(file)};
        Print(path, violations);
        total += violations.size();
    }
    if (fixedFiles > 0)
        std::printf("convention_check: fixed %zu file(s); run clang-format on them\n", fixedFiles);
    if (total > 0)
        std::printf("convention_check: %zu violation(s) of the coding conventions (docs/CONVENTIONS.md)\n", total);
    return total > 0 ? 1 : 0;
}

// Every line containing "expect-error" must be reported, and nothing else.
int RunTestExpect(const std::vector<fs::path>& files, Area area)
{
    int failures{};
    for (const fs::path& path : files)
    {
        const std::optional<std::string> src{ReadFile(path)};
        if (!src)
        {
            std::fprintf(stderr, "convention_check: cannot read %s\n", path.string().c_str());
            return 2;
        }
        std::set<int> expected{};
        for (const Token& t : Tokenize(*src))
            if ((t.kind == TokenKind::Comment || t.kind == TokenKind::Preprocessor) &&
                t.text.find("expect-error") != std::string_view::npos)
                expected.insert(t.line);
        std::set<int> reported{};
        for (const Violation& v : AllViolations(CheckSource(*src, area)))
        {
            reported.insert(v.line);
            if (!expected.contains(v.line))
            {
                std::printf("%s:%d: unexpected: %s\n", path.string().c_str(), v.line, v.message.c_str());
                ++failures;
            }
        }
        for (const int line : expected)
        {
            if (!reported.contains(line))
            {
                std::printf("%s:%d: expected an error, none reported\n", path.string().c_str(), line);
                ++failures;
            }
        }
    }
    std::printf("convention_check --test-expect: %s\n", failures == 0 ? "passed" : "FAILED");
    return failures == 0 ? 0 : 1;
}

int RunTestFix(const fs::path& inputPath, const fs::path& expectedPath)
{
    const std::optional<std::string> input{ReadFile(inputPath)};
    const std::optional<std::string> expected{ReadFile(expectedPath)};
    if (!input || !expected)
    {
        std::fprintf(stderr, "convention_check: cannot read the --test-fix files\n");
        return 2;
    }
    std::vector<Violation> remaining{};
    const std::string fixed{Fix(*input, remaining)};
    Print(inputPath, remaining);
    if (fixed == *expected && remaining.empty())
    {
        std::printf("convention_check --test-fix: passed\n");
        return 0;
    }
    std::istringstream got{fixed};
    std::istringstream want{*expected};
    std::string gotLine{};
    std::string wantLine{};
    for (int line{1};; ++line)
    {
        const bool hasGot{bool(std::getline(got, gotLine))};
        const bool hasWant{bool(std::getline(want, wantLine))};
        if (!hasGot && !hasWant)
            break;
        if (hasGot != hasWant || gotLine != wantLine)
        {
            std::printf("%s:%d: fixed text differs\n  got:  %s\n  want: %s\n", expectedPath.string().c_str(), line,
                        hasGot ? gotLine.c_str() : "<end of file>", hasWant ? wantLine.c_str() : "<end of file>");
            break;
        }
    }
    std::printf("convention_check --test-fix: FAILED\n");
    return 1;
}

int Usage()
{
    std::fprintf(stderr, "usage: convention_check [--fix] [--exclude PATH]... PATH...\n"
                         "       convention_check --test-expect [--area DIR] FILE...\n"
                         "       convention_check --test-fix INPUT EXPECTED\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv)
{
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    if (!args.empty() && args.front() == "--test-expect")
    {
        std::size_t first{1};
        Area area{Area::Other};
        if (args.size() > 2 && args[1] == "--area")
        {
            const std::optional<Area> named{AreaNamed(args[2])};
            if (!named)
                return Usage();
            area = *named;
            first = 3;
        }
        return args.size() <= first ? Usage() : RunTestExpect({args.begin() + std::ptrdiff_t(first), args.end()}, area);
    }
    if (!args.empty() && args.front() == "--test-fix")
        return args.size() != 3 ? Usage() : RunTestFix(args[1], args[2]);

    bool fix{};
    std::vector<fs::path> excludes{};
    std::vector<fs::path> paths{};
    for (std::size_t i{}; i < args.size(); ++i)
    {
        if (args[i] == "--fix")
            fix = true;
        else if (args[i] == "--exclude" && i + 1 < args.size())
            excludes.emplace_back(args[++i]);
        else if (args[i].starts_with("--"))
            return Usage();
        else
            paths.emplace_back(args[i]);
    }
    if (paths.empty())
        return Usage();
    return RunCheck(paths, excludes, fix);
}
