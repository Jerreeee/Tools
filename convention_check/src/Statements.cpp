#include "Statements.h"

#include "Tokens.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <vector>

namespace convention_check
{

Node Parser::ParseAt(std::size_t idx)
{
    m_Pos = idx;
    return ParseStatement();
}

bool Parser::Is(std::string_view text, std::size_t ahead) const
{
    const std::size_t idx{m_Pos + ahead};
    return idx < m_Code.size() && m_Code[idx].kind != TokenKind::Literal && m_Code[idx].text == text;
}

void Parser::SkipBalanced()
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

void Parser::SkipAttributes()
{
    while (Is("[") && Is("[", 1))
        SkipBalanced();
}

void Parser::MarkKeyword(Node& node)
{
    m_Visited[m_Pos] = true;
    node.keywordIdxs.push_back(m_Pos);
    ++m_Pos;
}

Node Parser::ParseBody()
{
    while (!AtEnd() && m_Code[m_Pos].kind == TokenKind::Preprocessor)
        ++m_Pos;
    return ParseStatement();
}

Node Parser::ParseStatement()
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
        m_Visited[m_Pos] = true;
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

void Parser::ParseIf(Node& node)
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

void Parser::ParseCondition()
{
    while (Is("constexpr") || Is("!") || Is("consteval"))
        ++m_Pos;
    if (Is("("))
        SkipBalanced();
}

void Parser::ParsePlain(Node& node)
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

}  // namespace convention_check
