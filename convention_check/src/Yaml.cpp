#include "Yaml.h"

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

// A line with content: its indentation, and its text without the indentation and the comment.
struct Line
{
    int number{};
    int indent{};
    std::string text{};
};

bool IsBlankChar(char c) { return c == ' ' || c == '\t'; }

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && IsBlankChar(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && IsBlankChar(text.back()))
        text.remove_suffix(1);
    return text;
}

// Whether a quote at `i` opens a quoted scalar: only at the start of a value, not inside a plain one (it's).
bool OpensQuote(std::string_view text, std::size_t i)
{
    if (text[i] != '"' && text[i] != '\'')
        return false;
    if (i == 0)
        return true;
    const char before{text[i - 1]};
    return IsBlankChar(before) || before == '[' || before == '{' || before == ',' || before == ':' || before == '-';
}

// The end of the quoted scalar that opens at `i` (the index after its closing quote), or npos.
std::size_t QuotedEnd(std::string_view text, std::size_t i)
{
    const char quote{text[i]};
    for (std::size_t j{i + 1}; j < text.size(); ++j)
    {
        if (quote == '"' && text[j] == '\\')
            ++j;
        else if (text[j] == quote)
        {
            if (quote == '\'' && j + 1 < text.size() && text[j + 1] == '\'')
                ++j;
            else
                return j + 1;
        }
    }
    return std::string_view::npos;
}

// The text of a line without its comment: a `#` at the start or after a blank, outside quotes.
std::string_view StripComment(std::string_view text)
{
    for (std::size_t i{}; i < text.size(); ++i)
    {
        if (OpensQuote(text, i))
        {
            const std::size_t end{QuotedEnd(text, i)};
            if (end == std::string_view::npos)
                return text;
            i = end - 1;
        }
        else if (text[i] == '#' && (i == 0 || IsBlankChar(text[i - 1])))
            return text.substr(0, i);
    }
    return text;
}

bool IsDash(std::string_view text) { return text == "-" || text.starts_with("- "); }

// The position of the `:` that ends a key (followed by a blank or the end, outside quotes), or npos.
std::size_t KeyColon(std::string_view text)
{
    for (std::size_t i{}; i < text.size(); ++i)
    {
        if (OpensQuote(text, i))
        {
            const std::size_t end{QuotedEnd(text, i)};
            if (end == std::string_view::npos)
                return std::string_view::npos;
            i = end - 1;
        }
        else if (text[i] == ':' && (i + 1 == text.size() || IsBlankChar(text[i + 1])))
            return i;
        else if (i == 0 && (text[i] == '[' || text[i] == '{'))
            return std::string_view::npos;
    }
    return std::string_view::npos;
}

// Reads flow values (`[a, b]`, `{k: v}`, scalars) from one text.
class FlowReader final
{
public:
    FlowReader(std::string_view text, int line, std::string& error) : m_Text{text}, m_Line{line}, m_Error{error} {}

    YamlNode Value()
    {
        SkipBlanks();
        if (At('['))
            return List();
        if (At('{'))
            return Map();
        return Scalar(",]}");
    }

    bool AtEnd()
    {
        SkipBlanks();
        return m_Pos >= m_Text.size();
    }

private:
    bool At(char c) const { return m_Pos < m_Text.size() && m_Text[m_Pos] == c; }

    void SkipBlanks()
    {
        while (m_Pos < m_Text.size() && IsBlankChar(m_Text[m_Pos]))
            ++m_Pos;
    }

    void Fail(const std::string& message)
    {
        if (m_Error.empty())
            m_Error = "line " + std::to_string(m_Line) + ": " + message;
        m_Pos = m_Text.size();
    }

    // A plain or quoted scalar, up to one of `stops` (outside quotes).
    YamlNode Scalar(std::string_view stops)
    {
        YamlNode node{};
        node.kind = YamlKind::Scalar;
        node.line = m_Line;
        SkipBlanks();
        if (At('"') || At('\''))
        {
            const std::size_t end{QuotedEnd(m_Text, m_Pos)};
            if (end == std::string_view::npos)
            {
                Fail("unterminated quoted text");
                return node;
            }
            node.text = Unquote(m_Text.substr(m_Pos, end - m_Pos));
            m_Pos = end;
            return node;
        }
        const std::size_t start{m_Pos};
        while (m_Pos < m_Text.size() && stops.find(m_Text[m_Pos]) == std::string_view::npos)
            ++m_Pos;
        node.text = std::string{Trim(m_Text.substr(start, m_Pos - start))};
        return node;
    }

    YamlNode List()
    {
        YamlNode node{};
        node.kind = YamlKind::List;
        node.line = m_Line;
        ++m_Pos;  // [
        SkipBlanks();
        if (At(']'))
        {
            ++m_Pos;
            return node;
        }
        while (m_Pos < m_Text.size())
        {
            node.items.push_back(Value());
            SkipBlanks();
            if (At(','))
                ++m_Pos;
            else if (At(']'))
            {
                ++m_Pos;
                return node;
            }
            else
                Fail("expected ',' or ']' in a list");
        }
        Fail("unterminated list");
        return node;
    }

    YamlNode Map()
    {
        YamlNode node{};
        node.kind = YamlKind::Map;
        node.line = m_Line;
        ++m_Pos;  // {
        SkipBlanks();
        if (At('}'))
        {
            ++m_Pos;
            return node;
        }
        while (m_Pos < m_Text.size())
        {
            const YamlNode key{Scalar(":,}")};
            if (!At(':'))
            {
                Fail("expected 'key: value' in a map");
                return node;
            }
            ++m_Pos;
            if (node.TryFind(key.text))
                Fail("duplicate key '" + key.text + "'");
            node.keys.push_back(key.text);
            node.items.push_back(Value());
            SkipBlanks();
            if (At(','))
                ++m_Pos;
            else if (At('}'))
            {
                ++m_Pos;
                return node;
            }
            else
                Fail("expected ',' or '}' in a map");
        }
        Fail("unterminated map");
        return node;
    }

    static std::string Unquote(std::string_view quoted)
    {
        const char quote{quoted.front()};
        std::string out{};
        for (std::size_t i{1}; i + 1 < quoted.size(); ++i)
        {
            if (quote == '"' && quoted[i] == '\\' && i + 2 < quoted.size())
            {
                ++i;
                out += quoted[i] == 'n' ? '\n' : quoted[i] == 't' ? '\t' : quoted[i];
            }
            else if (quote == '\'' && quoted[i] == '\'')
            {
                out += '\'';
                ++i;
            }
            else
                out += quoted[i];
        }
        return out;
    }

    std::string_view m_Text{};
    std::size_t m_Pos{};
    int m_Line{};
    std::string& m_Error;
};

// Reads the block structure (maps and lists by indentation) of the lines.
class BlockReader final
{
public:
    explicit BlockReader(std::vector<Line> lines) : m_Lines{std::move(lines)} {}

    std::expected<YamlNode, std::string> Run()
    {
        YamlNode root{};
        root.kind = YamlKind::Map;
        root.line = 1;
        std::size_t i{};
        if (!m_Lines.empty())
            root = Block(i, m_Lines.front().indent);
        if (m_Error.empty() && i < m_Lines.size())
            Fail(m_Lines[i].number, "unexpected indentation");
        if (!m_Error.empty())
            return std::unexpected{m_Error};
        return root;
    }

private:
    void Fail(int line, const std::string& message)
    {
        if (m_Error.empty())
            m_Error = "line " + std::to_string(line) + ": " + message;
    }

    YamlNode Block(std::size_t& i, int indent) { return IsDash(m_Lines[i].text) ? List(i, indent) : Map(i, indent); }

    // A value written after `key:` or `- `: flow (which may continue on the next lines) or a scalar.
    YamlNode Inline(std::size_t& i, std::string_view rest)
    {
        const int line{m_Lines[i].number};
        std::string text{rest};
        if (rest.starts_with('[') || rest.starts_with('{'))
        {
            while (Depth(text) > 0 && i + 1 < m_Lines.size())
                text += " " + m_Lines[++i].text;
        }
        ++i;
        FlowReader reader{text, line, m_Error};
        YamlNode value{reader.Value()};
        if (m_Error.empty() && !reader.AtEnd())
            Fail(line, "unexpected text after a value");
        return value;
    }

    // How many brackets are still open at the end of `text`.
    static int Depth(std::string_view text)
    {
        int depth{};
        for (std::size_t i{}; i < text.size(); ++i)
        {
            if (OpensQuote(text, i))
            {
                const std::size_t end{QuotedEnd(text, i)};
                if (end == std::string_view::npos)
                    return depth;
                i = end - 1;
            }
            else if (text[i] == '[' || text[i] == '{')
                ++depth;
            else if (text[i] == ']' || text[i] == '}')
                --depth;
        }
        return depth;
    }

    YamlNode List(std::size_t& i, int indent)
    {
        YamlNode node{};
        node.kind = YamlKind::List;
        node.line = m_Lines[i].number;
        while (m_Error.empty() && i < m_Lines.size() && m_Lines[i].indent == indent && IsDash(m_Lines[i].text))
        {
            Line& line{m_Lines[i]};
            const std::string_view rest{Trim(std::string_view{line.text}.substr(1))};
            if (rest.empty())
            {
                ++i;
                if (i < m_Lines.size() && m_Lines[i].indent > indent)
                    node.items.push_back(Block(i, m_Lines[i].indent));
                else
                    node.items.push_back(YamlNode{YamlKind::Scalar, {}, {}, {}, line.number});
            }
            else if (KeyColon(rest) != std::string_view::npos)
            {
                // `- key: value` starts a map whose keys line up with `key`.
                const int column{indent + int(line.text.size() - rest.size())};
                line.text = std::string{rest};
                line.indent = column;
                node.items.push_back(Map(i, column));
            }
            else
                node.items.push_back(Inline(i, rest));
        }
        return node;
    }

    YamlNode Map(std::size_t& i, int indent)
    {
        YamlNode node{};
        node.kind = YamlKind::Map;
        node.line = m_Lines[i].number;
        while (m_Error.empty() && i < m_Lines.size() && m_Lines[i].indent == indent)
        {
            const Line& line{m_Lines[i]};
            if (IsDash(line.text))
            {
                Fail(line.number, "a list item where a key was expected");
                break;
            }
            const std::size_t colon{KeyColon(line.text)};
            if (colon == std::string_view::npos)
            {
                Fail(line.number, "expected 'key: value'");
                break;
            }
            std::string error{};
            FlowReader keyReader{std::string_view{line.text}.substr(0, colon), line.number, error};
            const std::string key{keyReader.Value().text};
            if (node.TryFind(key))
                Fail(line.number, "duplicate key '" + key + "'");
            const std::string_view rest{Trim(std::string_view{line.text}.substr(colon + 1))};
            if (!rest.empty())
            {
                node.keys.push_back(key);
                node.items.push_back(Inline(i, rest));
                continue;
            }
            const int number{line.number};
            ++i;
            const bool nested{i < m_Lines.size() &&
                              (m_Lines[i].indent > indent || (m_Lines[i].indent == indent && IsDash(m_Lines[i].text)))};
            node.keys.push_back(key);
            node.items.push_back(nested ? Block(i, m_Lines[i].indent) : YamlNode{YamlKind::Scalar, {}, {}, {}, number});
        }
        return node;
    }

    std::vector<Line> m_Lines{};
    std::string m_Error{};
};

}  // namespace

const YamlNode* YamlNode::TryFind(std::string_view key) const
{
    for (const auto& [name, value] : Entries())
        if (name == key)
            return &value;
    return nullptr;
}

std::expected<YamlNode, std::string> ParseYaml(std::string_view text)
{
    std::vector<Line> lines{};
    int number{};
    while (!text.empty())
    {
        ++number;
        const std::size_t end{text.find('\n')};
        std::string_view raw{text.substr(0, end)};
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (raw.ends_with('\r'))
            raw.remove_suffix(1);
        std::size_t indent{};
        while (indent < raw.size() && (raw[indent] == ' ' || raw[indent] == '\t'))
        {
            if (raw[indent] == '\t')
                return std::unexpected{"line " + std::to_string(number) + ": a tab in the indentation (use spaces)"};
            ++indent;
        }
        const std::string_view content{Trim(StripComment(raw.substr(indent)))};
        if (!content.empty())
            lines.push_back(Line{number, int(indent), std::string{content}});
    }
    return BlockReader{std::move(lines)}.Run();
}

}  // namespace convention_check
