#include "TokenRules.h"

#include "Edits.h"
#include "Tokens.h"
#include "Violation.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

bool IsDigitText(std::string_view text) { return !text.empty() && IsDigit(text.front()); }

// The rules that are decided by token patterns. Each one is exact on the project's code: a rule that needs
// judgement or type information is left to review.
class TokenRuleChecker final
{
public:
    TokenRuleChecker(const std::vector<Token>& code, const std::vector<Token>& comments, Area area)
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

    void Report(int line, const std::string& message, std::vector<Edit> edits = {})
    {
        Violation v{};
        v.line = line;
        v.message = message;
        v.edits = std::move(edits);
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
        const std::size_t comment{t.text.find("//")};
        if (comment != std::string_view::npos)
            CheckToolHint(t.text.substr(comment), t.line);
        const std::string line{StripComments(t.text)};
        const std::vector<std::string> words{Identifiers(line)};
        if (words.empty())
            return;
        const std::string& directive{words.front()};
        const bool tests{m_Area == Area::Tests};
        if ((directive == "define" || directive == "undef") && words.size() > 1)
        {
            const std::string& name{words[1]};
            if (name == "NDEBUG")  // macro names are checked by clang-tidy (2.8)
                Report(t.line,
                       "#" + directive + " NDEBUG: the build type sets NDEBUG, never a source file (CONVENTIONS 6)");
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
        if (!afterType || !beforeDeclarator || (IsIdent(i + 1) && IsSpecifier(m_Code[i + 1].text)))
            return;
        // The fix moves the const in front of the type: walk back over names, `::` and template arguments.
        std::size_t typeStart{prev};
        while (true)
        {
            if (Is(typeStart, ">"))
            {
                int depth{};
                for (; typeStart > 0; --typeStart)
                {
                    if (Is(typeStart, ">"))
                        ++depth;
                    else if (Is(typeStart, "<") && --depth == 0)
                        break;
                }
                if (typeStart == 0 || !IsIdent(typeStart - 1))
                    break;
                --typeStart;
            }
            if (typeStart >= 2 && Is(typeStart - 1, "::") && (IsIdent(typeStart - 2) || Is(typeStart - 2, ">")))
                typeStart -= 2;
            else
                break;
        }
        const Token& constToken{m_Code[i]};
        const Token& last{m_Code[prev]};
        const std::size_t lastEnd{last.offset + last.text.size()};
        Report(constToken.line, "east const: write const before the type (const T&) (CONVENTIONS 4.8)",
               {{m_Code[typeStart].offset, 0, "const ", 0},
                {lastEnd, constToken.offset + constToken.text.size() - lastEnd, "", 0}});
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
        {
            CheckCStyleCast(i);
            CheckVoidName(i);
        }
        else if (t.text == "*" && Is(i + 1, "const") && IsIdent(i + 2) && !IsSpecifier(m_Code[i + 2].text))
            Report(t.line, "T* const: a top-level const pointer is not used (CONVENTIONS 4.8)");
    }

    // 4.6: `(void)name;` or `static_cast<void>(name);` as a statement only "uses" a name to silence a warning.
    // A discarded call, `(void)Register();`, is not this.
    void CheckVoidName(std::size_t i)
    {
        std::size_t j{};
        std::size_t start{i};
        if (Is(i + 1, "void") && Is(i + 2, ")"))
            j = i + 3;  // (void)name
        else if (i >= 4 && Is(i - 1, ">") && Is(i - 2, "void") && Is(i - 3, "<") && Is(i - 4, "static_cast"))
        {
            j = i + 1;  // static_cast<void>(name)
            start = i - 4;
        }
        else
            return;
        const std::size_t before{Prev(start)};
        const bool statement{before == m_Code.size() || Is(before, ";") || Is(before, "{") || Is(before, "}") ||
                             Is(before, ")") || Is(before, "else")};
        if (!statement || !IsIdent(j))
            return;
        // the name, with members: x, x.y, p->y
        for (++j; (Is(j, ".") || Is(j, "->")) && IsIdent(j + 1); j += 2)
        {
        }
        if (start != i && Is(j, ")"))
            ++j;
        if (Is(j, ";"))
            Report(m_Code[i].line, "a name used only to silence a warning: leave the parameter unnamed or drop the "
                                   "variable (CONVENTIONS 4.6)");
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
    // 3.7: no comments that steer a tool; the tools are configured in their own files. clang-format obeys only a
    // comment that is exactly "clang-format off" / "on" (or followed by ':'), so prose about it is fine.
    void CheckToolHint(std::string_view comment, int line)
    {
        std::string_view body{comment};
        while (!body.empty() && (body.front() == '/' || body.front() == '*' || IsSpace(body.front())))
            body.remove_prefix(1);
        while (!body.empty() && (body.back() == '/' || body.back() == '*' || IsSpace(body.back())))
            body.remove_suffix(1);
        std::string_view hint{};
        for (const std::string_view directive :
             {std::string_view{"clang-format off"}, std::string_view{"clang-format on"}})
            if (body == directive || (body.starts_with(directive) && body.substr(directive.size()).starts_with(":")))
                hint = directive;
        if (hint.empty() && comment.find("NOLINT") != std::string_view::npos)
            hint = "NOLINT";
        if (hint.empty() && comment.find("IWYU pragma") != std::string_view::npos)
            hint = "IWYU pragma";
        if (!hint.empty())
            Report(line, std::string{hint} +
                             ": no comments that steer a tool; configure the tool in its own file (CONVENTIONS 3.7)");
    }

    void CheckComment(const Token& c)
    {
        const std::string_view text{c.text};
        CheckToolHint(text, c.line);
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

}  // namespace

std::vector<Violation> CheckTokenRules(const std::vector<Token>& code, const std::vector<Token>& comments, Area area)
{
    return TokenRuleChecker{code, comments, area}.Run();
}

}  // namespace convention_check
