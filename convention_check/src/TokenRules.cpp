#include "TokenRules.h"

#include "Config.h"
#include "Edits.h"
#include "Patterns.h"
#include "Structure.h"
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

// The rules that are decided by token patterns. Each one is exact: a rule that needs judgement or type
// information is left to review.
class TokenRuleChecker final
{
public:
    TokenRuleChecker(const std::vector<Token>& code, const std::vector<Token>& comments, const Rules& rules)
        : m_Code{code}, m_Comments{comments}, m_Rules{rules}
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

    void Report(std::string_view rule, int line, const std::string& message, std::vector<Edit> edits = {})
    {
        if (!m_Rules.On(rule))
            return;
        Violation v{};
        v.line = line;
        v.rule = rule;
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

    // Macros, conditional compilation, OS headers and pragmas.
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
        if ((directive == "define" || directive == "undef") && words.size() > 1)
        {
            const std::string& name{words[1]};
            if (name == "NDEBUG")
                Report("preprocessor.no-define-ndebug", t.line,
                       "#" + directive + " NDEBUG: the build type sets NDEBUG, never a source file");
        }
        else if (directive == "if" || directive == "ifdef" || directive == "ifndef" || directive == "elif" ||
                 directive == "elifdef" || directive == "elifndef")
            CheckCondition(t, directive, words);
        else if (directive == "include")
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
                          std::find(std::begin(OS_HEADERS), std::end(OS_HEADERS), header) != std::end(OS_HEADERS) ||
                          MatchesAny(m_Rules.List("portability.os-headers", "also"), header)};
            if (os)
                Report("portability.os-headers", t.line,
                       "#include <" + header + ">: standard C++ only, no OS headers or intrinsics");
        }
        else if (directive == "pragma" && (words.size() < 2 || words[1] != "once"))
            Report("preprocessor.pragma-once-only", t.line,
                   "#pragma other than once: compiler-specific settings belong in the build files");
    }

    // `#if` and friends test only the allowed macros (patterns: "NDEBUG", "ECS_*").
    void CheckCondition(const Token& t, const std::string& directive, const std::vector<std::string>& words)
    {
        if (!m_Rules.On("preprocessor.conditions"))
            return;
        const std::vector<std::string> allowed{m_Rules.List("preprocessor.conditions", "allowed")};
        for (std::size_t i{1}; i < words.size(); ++i)
        {
            const std::string& name{words[i]};
            const bool ok{name == "defined" || IsDigitText(name) ||
                          std::any_of(allowed.begin(), allowed.end(),
                                      [&](const std::string& pattern) { return MatchesGlob(pattern, name); })};
            if (!ok)
            {
                std::string list{};
                for (const std::string& pattern : allowed)
                    list += (list.empty() ? "" : ", ") + pattern;
                Report("preprocessor.conditions", t.line,
                       "#" + directive + " tests " + name + ": only " + (list.empty() ? "nothing" : list) +
                           " may switch code");
                return;
            }
        }
    }

    // A literal with a point has a digit on both sides of it.
    void CheckNumber(const Token& t)
    {
        const std::string_view text{t.text};
        if (text.starts_with("0x") || text.starts_with("0X") || text.starts_with("0b") || text.starts_with("0B"))
            return;
        const std::size_t point{text.find('.')};
        if (point == std::string_view::npos)
            return;
        if (point == 0 || point + 1 >= text.size() || !IsDigit(text[point + 1]))
            Report("literals.digit-around-point", t.line,
                   "literal " + std::string{text} + ": write a digit on both sides of the point (1.0f, 0.5f, 1.0)");
    }

    void CheckIdentifier(std::size_t i)
    {
        const Token& t{m_Code[i]};
        const std::string_view word{t.text};
        if (word == "enum")
        {
            if (!Is(i + 1, "class") && !Is(i + 1, "struct") && !Is(Prev(i), "using"))
                Report("enums.enum-class", t.line, "plain enum: use enum class");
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
                Report("memory.no-naked-new", t.line, "naked new: hold by value or use std::make_unique");
        }
        else if (word == "delete")
        {
            if (!Is(Prev(i), "=") && !Is(Prev(i), "operator"))
                Report("memory.no-naked-delete", t.line,
                       "naked delete: let an owner (a value, std::unique_ptr) free it");
        }
        else if (word == "throw")
        {
            if (!Is(i + 1, ";"))
                Report("errors.no-throw", t.line,
                       "throw: " + m_Rules.Text("errors.no-throw", "instead", "report errors without exceptions"));
        }
        else if (word == "const" && m_Rules.Text("const.side", "side", "west") == "east")
            CheckWestConst(i);
        else if (word == "const")
            CheckEastConst(i);
        else if (IsPlatformMacro(word) || word == "asm" || word == "__asm__" ||
                 MatchesAny(m_Rules.List("portability.platform-macros", "also"), word))
            Report("portability.platform-macros", t.line,
                   std::string{word} + ": no compiler- or platform-specific macros or asm");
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

    // West const (`const T&`, not `T const&`).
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
        Report("const.side", constToken.line, "east const: write const before the type (const T&)",
               {{m_Code[typeStart].offset, 0, "const ", 0},
                {lastEnd, constToken.offset + constToken.text.size() - lastEnd, "", 0}});
    }

    // The index after the type that starts at `idx` (names, `::`, template arguments, and several builtin words
    // such as `unsigned int`), or `idx` when no type starts there.
    std::size_t SkipType(std::size_t idx) const
    {
        std::size_t j{idx};
        if (Is(j, "::"))
            ++j;
        while (IsIdent(j) && !IsSpecifier(m_Code[j].text))
        {
            ++j;
            if (Is(j, "<"))
            {
                int depth{};
                for (; j < m_Code.size(); ++j)
                {
                    if (Is(j, "<"))
                        ++depth;
                    else if (Is(j, ">") && --depth == 0)
                        break;
                }
                ++j;
            }
            if (Is(j, "::"))
                ++j;
            else if (!IsIdent(j) || !IsBuiltinWord(m_Code[j - 1].text) || !IsBuiltinWord(m_Code[j].text))
                break;
        }
        return j;
    }

    // East const (`T const&`, not `const T&`): a const in front of a type that is followed by a declarator.
    void CheckWestConst(std::size_t i)
    {
        const std::size_t prev{Prev(i)};
        const bool afterType{(IsIdent(prev) && !IsSpecifier(m_Code[prev].text)) ||
                             (Is(prev, ">") && !ClosesTemplateHead(prev))};
        const std::size_t typeEnd{SkipType(i + 1)};
        const bool declarator{Is(typeEnd, "&") || Is(typeEnd, "*") || IsIdent(typeEnd) || Is(typeEnd, ">") ||
                              Is(typeEnd, ",") || Is(typeEnd, ")")};
        if (afterType || typeEnd == i + 1 || !declarator)
            return;
        const Token& constToken{m_Code[i]};
        const Token& last{m_Code[typeEnd - 1]};
        Report("const.side", constToken.line, "west const: write const after the type (T const&)",
               {{constToken.offset, m_Code[i + 1].offset - constToken.offset, "", 0},
                {last.offset + last.text.size(), 0, " const", 0}});
    }

    static bool MatchesAny(const std::vector<std::string>& patterns, std::string_view text)
    {
        return std::any_of(patterns.begin(), patterns.end(),
                           [&](const std::string& pattern) { return MatchesGlob(pattern, text); });
    }

    void CheckPunct(std::size_t i)
    {
        const Token& t{m_Code[i]};
        if (t.text == "[")
        {
            if (Is(i + 1, "[") && !Is(Prev(i), "[") && IsIdent(i + 2))
                CheckAttributes(i + 2);
            if (Is(i + 1, "=") && (Is(i + 2, "]") || Is(i + 2, ",")))
                Report("lambdas.no-copy-capture-default", t.line, "[=] capture: capture with [&] or list the captures");
        }
        else if (t.text == "(")
        {
            CheckCStyleCast(i);
            CheckVoidName(i);
        }
        else if (t.text == "*" && Is(i + 1, "const") && IsIdent(i + 2) && !IsSpecifier(m_Code[i + 2].text))
            Report("const.no-top-level-pointer", t.line, "T* const: a top-level const pointer is not used");
    }

    // Only the allowed attributes (patterns: "noreturn", "gnu::*"): every one in `[[a, b(x), ns::c]]`, from `idx`
    // (the first token after `[[`) to the closing `]]`.
    void CheckAttributes(std::size_t idx)
    {
        const std::vector<std::string> allowed{m_Rules.List("attributes.allowed", "allowed")};
        std::string list{};
        for (const std::string& a : allowed)
            list += (list.empty() ? "[[" : ", [[") + a + "]]";
        std::size_t j{idx};
        if (Is(j, "using") && IsIdent(j + 1) && Is(j + 2, ":"))
            j += 3;  // [[using gnu: ...]]
        while (IsIdent(j))
        {
            std::string name{m_Code[j].text};
            for (++j; Is(j, "::") && IsIdent(j + 1); j += 2)
                name += "::" + std::string{m_Code[j + 1].text};
            if (!MatchesAny(allowed, name))
                Report(
                    "attributes.allowed", m_Code[idx].line,
                    "attribute [[" + name + "]]: " +
                        (list.empty() ? std::string{"no attributes are used"} : "the allowed attributes are " + list));
            int depth{};
            for (; j < m_Code.size() && (depth > 0 || (!Is(j, ",") && !Is(j, "]"))); ++j)
            {
                if (Is(j, "("))
                    ++depth;
                else if (Is(j, ")"))
                    --depth;
            }
            if (!Is(j, ","))
                return;
            ++j;
        }
    }

    // `(void)name;` or `static_cast<void>(name);` as a statement only "uses" a name to silence a warning.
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
        {}
        if (start != i && Is(j, ")"))
            ++j;
        if (Is(j, ";"))
            Report("names.no-void-cast", m_Code[i].line,
                   "a name used only to silence a warning: leave the parameter unnamed or drop the variable");
    }

    // `(float)x` and friends. Only arithmetic types are recognised, so every hit is a cast.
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
            Report("casts.no-c-style", m_Code[i].line,
                   "C-style cast: write float(x) between arithmetic types, a named cast otherwise");
    }

    // A type is never written on one line (an empty one may be, with `empty: allowed`); a struct has no private or
    // protected members.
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
                Report("structs.plain-data", m_Code[j].line,
                       "struct with " + std::string{m_Code[j].text} +
                           " members: a struct is plain data; make it a class");
        }
        const bool emptyAllowed{j == open + 1 && m_Rules.Text("types.not-on-one-line", "empty", "error") == "allowed"};
        if (j < m_Code.size() && m_Code[j].line == m_Code[open].line && !emptyAllowed)
            Report("types.not-on-one-line", m_Code[i].line,
                   "type on one line: put the braces and every member on their own lines");
    }

    // No brief tag (the first sentence is the brief), Doxygen commands with @, no references to documents.
    // No comments that steer a tool; the tools are configured in their own files. clang-format obeys only a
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
            Report("comments.no-tool-hints", line,
                   std::string{hint} + ": no comments that steer a tool; configure the tool in its own file");
    }

    void CheckComment(const Token& c)
    {
        const std::string_view text{c.text};
        CheckToolHint(text, c.line);
        if (HasCommand(text, '@', "brief") || HasCommand(text, '\\', "brief"))
            Report("comments.no-brief", c.line, "brief tag: the first sentence is the brief");
        if (text.starts_with("///") || text.starts_with("/**"))
        {
            // comments.doxygen-style: `at` reports \param, `backslash` reports @param.
            const bool at{m_Rules.Text("comments.doxygen-style", "style", "at") == "at"};
            const char wrong{at ? '\\' : '@'};
            static constexpr std::string_view COMMANDS[]{"brief", "param", "tparam", "return", "returns",
                                                         "pre",   "post",  "note",   "see",    "throws"};
            for (const std::string_view command : COMMANDS)
            {
                if (HasCommand(text, wrong, command))
                {
                    Report("comments.doxygen-style", c.line,
                           wrong + std::string{command} + ": Doxygen commands use " + (at ? "@" : "a backslash"));
                    break;
                }
            }
        }
        if (RefersToDocument(text))
            Report("comments.no-document-references", c.line, "comment refers to a document: write the reason itself");
    }

    // Whether `text` holds the Doxygen command `command` written with `lead` ('@' or '\\'), as a whole word.
    static bool HasCommand(std::string_view text, char lead, std::string_view command)
    {
        const std::string spelled{lead + std::string{command}};
        for (std::size_t at{text.find(spelled)}; at != std::string_view::npos; at = text.find(spelled, at + 1))
            if (at + spelled.size() >= text.size() || !IsIdentChar(text[at + spelled.size()]))
                return true;
        return false;
    }

    // One of the configured texts that name a document, or a configured word followed by a number.
    bool RefersToDocument(std::string_view text) const
    {
        const std::string_view id{"comments.no-document-references"};
        if (!m_Rules.On(id))
            return false;
        for (const std::string& path : m_Rules.List(id, "paths"))
            if (text.find(path) != std::string_view::npos)
                return true;
        for (const std::string& word : m_Rules.List(id, "numbered"))
            if (RefersToNumbered(text, word))
                return true;
        return false;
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
    const Rules& m_Rules;
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckTokenRules(const std::vector<Token>& code, const std::vector<Token>& comments,
                                       const Rules& rules)
{
    return TokenRuleChecker{code, comments, rules}.Run();
}

}  // namespace convention_check
