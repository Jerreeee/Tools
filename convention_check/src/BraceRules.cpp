#include "BraceRules.h"

#include "Config.h"
#include "Edits.h"
#include "Statements.h"
#include "Tokens.h"
#include "Violation.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

class BraceChecker final
{
public:
    BraceChecker(const std::vector<Token>& code, const std::vector<Token>& comments, const Rules& rules)
        : m_Code{code}, m_Comments{comments}, m_Rules{rules}
    {}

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
        return std::any_of(
            m_Comments.begin(), m_Comments.end(), [&](const Token& c)
            { return c.offset > open.offset && c.offset < end && (c.startsLine || c.line == open.line); });
    }

    static bool IsPlain(const Node* contentPtr)
    {
        return contentPtr != nullptr && (contentPtr->kind == NodeKind::Empty ||
                                         (contentPtr->kind == NodeKind::Plain && !contentPtr->hasMultiLineLambda));
    }

    // Rule 1: why an if branch with this content needs braces, or nothing.
    static std::optional<std::string> IfReason(const Node* contentPtr)
    {
        if (IsPlain(contentPtr))
            return std::nullopt;
        return "it " + Describe(contentPtr);
    }

    // Rule 2 and 3: why a loop with this content needs braces, or nothing.
    std::optional<std::string> LoopReason(const Node* contentPtr) const
    {
        if (IsPlain(contentPtr))
            return std::nullopt;
        if (contentPtr != nullptr && contentPtr->kind == NodeKind::Loop)
        {
            if (const std::optional<std::string> inner{LoopReason(Content(contentPtr->children.front()))})
                return "the loop inside needs braces (" + *inner + ")";
            return std::nullopt;
        }
        if (contentPtr != nullptr && contentPtr->kind == NodeKind::If)
        {
            if (contentPtr->hasElse || contentPtr->children.size() > 1)
                return "the if inside has an else";
            if (const std::optional<std::string> inner{IfReason(Content(contentPtr->children.front()))})
                return "the if inside needs braces (" + *inner + ")";
            return std::nullopt;
        }
        return "it " + Describe(contentPtr);
    }

    static std::string Describe(const Node* contentPtr)
    {
        if (contentPtr == nullptr)
            return "holds several statements";
        switch (contentPtr->kind)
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
                return contentPtr->hasMultiLineLambda ? "contains a multi-line lambda" : "holds several statements";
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

    void Report(std::string_view rule, std::size_t keywordIdx, const Node& body, bool addBraces, const std::string& why,
                int depth)
    {
        if (!m_Rules.On(rule))
            return;
        Violation v{};
        v.line = m_Code[keywordIdx].line;
        v.rule = rule;
        v.addBraces = addBraces;
        v.keywordIdx = keywordIdx;
        v.bodyFirstIdx = body.firstIdx;
        v.bodyLastIdx = body.lastIdx;
        v.depth = depth;
        v.message = Name(keywordIdx) + (addBraces ? " body needs braces: " : " body must not have braces: ") + why;
        m_Violations.push_back(v);
    }

    void CheckBody(std::string_view rule, std::size_t keywordIdx, const Node& body,
                   const std::optional<std::string>& needReason, int depth)
    {
        const bool hasBraces{body.kind == NodeKind::Block};
        if (m_Rules.Text(rule, "style", "as-needed") == "always")
        {
            if (!hasBraces)
                Report(rule, keywordIdx, body, true, "every body has braces", depth);
        }
        else if (needReason && !hasBraces)
            Report(rule, keywordIdx, body, true, *needReason, depth);
        else if (!needReason && hasBraces)
            Report(rule, keywordIdx, body, false, "its body is one statement", depth);
        Check(body, depth + 1);
    }

    void Check(const Node& node, int depth)
    {
        switch (node.kind)
        {
            case NodeKind::If:
                for (std::size_t i{}; i < node.children.size(); ++i)
                    CheckBody("braces.if", node.keywordIdxs[i], node.children[i], IfReason(Content(node.children[i])),
                              depth);
                break;
            case NodeKind::Loop:
            {
                const Node& body{node.children.front()};
                CheckBody("braces.loop", node.keywordIdxs.front(), body, LoopReason(Content(body)), depth);
                break;
            }
            case NodeKind::Do:
            {
                const Node& body{node.children.front()};
                if (body.kind != NodeKind::Block)
                    Report("braces.do", node.keywordIdxs.front(), body, true, "a do loop always has braces", depth);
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
    const Rules& m_Rules;
    std::vector<Violation> m_Violations{};
};

// Removes the brace at `offset`: its whole line when nothing else is on it.
Edit RemoveBrace(std::string_view src, std::size_t offset)
{
    const std::size_t start{LineStart(src, offset)};
    const std::size_t end{LineEnd(src, offset)};
    if (IsBlank(src.substr(start, offset - start)) && IsBlank(src.substr(offset + 1, end - offset - 1)))
        return {start, std::min(end + 1, src.size()) - start, "", 0};
    return {offset, 1, "", 0};
}

void AddBraces(std::string_view src, const std::vector<Token>& code, const Violation& v, std::string_view inner,
               std::vector<Edit>& edits)
{
    const std::string indent{IndentOf(src, code[v.keywordIdx].offset)};
    const Token& first{code[v.bodyFirstIdx]};
    if (first.line > code[v.keywordIdx].line)
        edits.push_back({LineStart(src, first.offset), 0, indent + "{\n", v.depth});
    else
        edits.push_back({first.offset, 0, "\n" + indent + "{\n" + indent + std::string{inner}, v.depth});

    const Token& last{code[v.bodyLastIdx]};
    const std::size_t lastEnd{last.offset + last.text.size()};
    const bool codeFollows{v.bodyLastIdx + 1 < code.size() && code[v.bodyLastIdx + 1].line == last.line};
    if (codeFollows)
        edits.push_back({lastEnd, 0, "\n" + indent + "}\n" + indent, -v.depth});
    else
        edits.push_back({LineEnd(src, lastEnd), 0, "\n" + indent + "}", -v.depth});
}

}  // namespace

std::vector<Violation> CheckBraces(const std::vector<Token>& code, const std::vector<Token>& comments,
                                   const Rules& rules)
{
    return BraceChecker{code, comments, rules}.Run();
}

// Removals first, then additions, each in its own pass on a fresh parse, so their edits never touch the same
// lines. Returns the fixed text and the brace violations left (normally none).
std::string FixBraces(std::string src, const Rules& rules, std::string_view indent, std::vector<Violation>& remaining)
{
    for (int pass{}; pass < 4; ++pass)
    {
        const SplitTokens tokens{Split(Tokenize(src))};
        remaining = CheckBraces(tokens.code, tokens.comments, rules);
        if (remaining.empty())
            break;
        const bool removing{
            std::any_of(remaining.begin(), remaining.end(), [](const Violation& v) { return !v.addBraces; })};
        std::vector<Edit> edits{};
        for (const Violation& v : remaining)
        {
            if (removing && !v.addBraces)
            {
                edits.push_back(RemoveBrace(src, tokens.code[v.bodyFirstIdx].offset));
                edits.push_back(RemoveBrace(src, tokens.code[v.bodyLastIdx].offset));
            }
            else if (!removing)
                AddBraces(src, tokens.code, v, indent, edits);
        }
        src = ApplyEdits(src, std::move(edits));
    }
    return src;
}

}  // namespace convention_check
