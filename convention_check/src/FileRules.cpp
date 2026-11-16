#include "FileRules.h"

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

// An `#include` line: the header as written, and whether it is in angle brackets.
struct Include
{
    std::string header{};
    bool angle{};
    int line{};
};

std::optional<Include> ParseInclude(const Token& t)
{
    if (t.kind != TokenKind::Preprocessor)
        return std::nullopt;
    std::string_view text{t.text};
    text.remove_prefix(1);  // '#'
    while (!text.empty() && IsSpace(text.front()))
        text.remove_prefix(1);
    if (!text.starts_with("include"))
        return std::nullopt;
    const std::size_t open{text.find_first_of("<\"")};
    if (open == std::string_view::npos)
        return std::nullopt;
    const bool angle{text[open] == '<'};
    const std::size_t close{text.find(angle ? '>' : '"', open + 1)};
    if (close == std::string_view::npos)
        return std::nullopt;
    return Include{std::string{text.substr(open + 1, close - open - 1)}, angle, t.line};
}

bool IsPascalCase(std::string_view name)
{
    return !name.empty() && name.front() >= 'A' && name.front() <= 'Z' &&
           std::all_of(name.begin(), name.end(), [](char c) { return IsIdentChar(c) && c != '_'; });
}

class FileChecker final
{
public:
    FileChecker(std::string_view path, const std::vector<Token>& code, const ProjectFiles& files)
        : m_Code{code}, m_Files{files}
    {
        const std::size_t slash{path.rfind('/')};
        m_Dir = slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash);
        m_FileName = slash == std::string_view::npos ? path : path.substr(slash + 1);
        const std::size_t dot{m_FileName.rfind('.')};
        m_Stem = m_FileName.substr(0, dot);
        m_IsHeader = m_FileName.ends_with(".h");
        const std::size_t topSlash{path.find('/')};
        m_TopDir = topSlash == std::string_view::npos ? std::string_view{} : path.substr(0, topSlash);
    }

    std::vector<Violation> Run()
    {
        CheckName();
        CheckPragmaOnce();
        CheckIncludes();
        CheckNamespaces();
        CheckUsingStd();
        return m_Violations;
    }

private:
    void Report(int line, std::string message)
    {
        Violation v{};
        v.line = line;
        v.message = std::move(message);
        m_Violations.push_back(std::move(v));
    }

    // 2.10: files are PascalCase.
    void CheckName()
    {
        if (!IsPascalCase(m_Stem))
            Report(1, "file name " + std::string{m_FileName} + ": files are PascalCase (CONVENTIONS 2.10)");
    }

    // 2.10: headers start with #pragma once.
    void CheckPragmaOnce()
    {
        if (!m_IsHeader)
            return;
        bool first{};
        if (!m_Code.empty() && m_Code.front().kind == TokenKind::Preprocessor)
        {
            // "#pragma once", spaces allowed after '#' and between the words
            std::string_view text{m_Code.front().text.substr(1)};
            const auto skipSpaces = [&text]
            {
                while (!text.empty() && IsSpace(text.front()))
                    text.remove_prefix(1);
            };
            skipSpaces();
            if (text.starts_with("pragma"))
            {
                text.remove_prefix(6);
                skipSpaces();
                first = text.starts_with("once") && (text.size() == 4 || !IsIdentChar(text[4]));
            }
        }
        if (!first)
            Report(m_Code.empty() ? 1 : m_Code.front().line,
                   "header does not start with #pragma once (CONVENTIONS 2.10)");
    }

    // The header that belongs to this .cpp (the X.h next to it, or for x/src/X.cpp the public x/include/x/X.h), if
    // any.
    std::optional<std::string> OwnHeader() const
    {
        if (m_IsHeader)
            return std::nullopt;
        const std::string name{std::string{m_Stem} + ".h"};
        const std::string next{m_Dir.empty() ? name : std::string{m_Dir} + "/" + name};
        if (m_Files.paths.contains(next))
            return next;
        const std::string topDir{m_TopDir};
        const std::string published{topDir + "/include/" + topDir + "/" + name};
        if (m_Dir == topDir + "/src" && m_Files.paths.contains(published))
            return published;
        return std::nullopt;
    }

    // The first directory of an include ("ecs" for "ecs/World.h"), empty without one.
    static std::string_view ScopeOf(std::string_view header)
    {
        const std::size_t slash{header.find('/')};
        return slash == std::string_view::npos ? std::string_view{} : header.substr(0, slash);
    }

    // 3.6 for one include: code of this repository in quotes, everything else in angle brackets. A public header by
    // its scoped path ("ecs/World.h", from ecs/include/), also next to it; any other project header by its name,
    // next to the including file. The engine's config, "EcsConfig.h", comes from the directory the build names.
    void CheckInclude(const Include& include)
    {
        const std::string& header{include.header};
        const std::string_view scope{ScopeOf(header)};
        const std::string quoted{"\"" + header + "\""};
        if (include.angle)
        {
            if (m_Files.scopes.contains(scope) || (scope.empty() && m_Files.headerNames.contains(header)))
                Report(include.line, "<" + header + "> is a project header: write " + quoted + " (CONVENTIONS 3.6)");
            return;
        }
        if (!scope.empty())
        {
            if (!m_Files.scopes.contains(scope) || !m_Files.paths.contains(std::string{scope} + "/include/" + header))
                Report(include.line, quoted +
                                         " is not a public project header (x/include/x/...): a project header is " +
                                         "included by its scoped path or, next to the file, by its name; a " +
                                         "third-party one in <> (CONVENTIONS 3.6)");
            return;
        }
        if (header == "EcsConfig.h")
            return;
        const std::string dir{m_Dir};
        if (!m_Files.paths.contains(dir.empty() ? header : dir + "/" + header))
        {
            Report(include.line, quoted + " is not next to this file: a project header is included by its scoped " +
                                     "path (\"game/" + header + "\"), a third-party one in <> (CONVENTIONS 3.6)");
            return;
        }
        const std::size_t published{dir.find("/include/")};
        if (published != std::string::npos)
            Report(include.line, "write \"" + dir.substr(published + 9) + "/" + header +
                                     "\": a public header is included by its scoped path, also next to it " +
                                     "(CONVENTIONS 3.6)");
    }

    // 3.6: the own header first, then every include spelled as CheckInclude says.
    void CheckIncludes()
    {
        std::vector<Include> includes{};
        for (const Token& t : m_Code)
            if (std::optional<Include> include{ParseInclude(t)})
                includes.push_back(*include);
        const std::optional<std::string> own{OwnHeader()};
        if (own)
        {
            const std::string ownName{std::string{m_Stem} + ".h"};
            const bool first{!includes.empty() &&
                             (includes.front().header == ownName || includes.front().header.ends_with("/" + ownName))};
            if (!first)
                Report(includes.empty() ? 1 : includes.front().line,
                       "the first include is the file's own header, " + ownName + " (CONVENTIONS 3.6)");
        }
        for (const Include& include : includes)
            CheckInclude(include);
    }

    // 2.7: never `using namespace std` (or a namespace inside std) in a header, at any scope: it would reach every
    // file that includes the header. A .cpp may use it.
    void CheckUsingStd()
    {
        if (!m_IsHeader)
            return;
        for (std::size_t i{}; i + 2 < m_Code.size(); ++i)
        {
            const bool usingStd{m_Code[i].text == "using" && m_Code[i + 1].text == "namespace" &&
                                m_Code[i + 2].text == "std" && m_Code[i].kind == TokenKind::Identifier};
            if (usingStd)
                Report(m_Code[i].line, "using namespace std in a header: write std:: (CONVENTIONS 2.7)");
        }
    }

    // 2.7 and 7: the namespace of each directory. std is allowed everywhere (std::hash specialisations), anonymous
    // namespaces in .cpp files.
    void CheckNamespaces()
    {
        std::string_view expected{};
        if (m_FileName == "EcsConfig.h")
            expected = "ecs";
        else if (m_TopDir == "demo")
            expected = "game";
        else if (m_TopDir == "ecs" || m_TopDir == "game" || m_TopDir == "app" || m_TopDir == "ui" ||
                 m_TopDir == "ecsui" || m_TopDir == "lab")
            expected = m_TopDir;  // a module's namespace is its name
        else if (m_TopDir != "tests")
            return;  // tools: a namespace per topic
        int depth{};
        for (std::size_t i{}; i < m_Code.size(); ++i)
        {
            const Token& t{m_Code[i]};
            if (t.kind == TokenKind::Punct && (t.text == "{" || t.text == "(" || t.text == "["))
                ++depth;
            else if (t.kind == TokenKind::Punct && (t.text == "}" || t.text == ")" || t.text == "]"))
                --depth;
            if (depth != 0 || t.kind != TokenKind::Identifier || t.text != "namespace")
                continue;
            if (i > 0 && m_Code[i - 1].text == "using")
                continue;  // using namespace
            const std::size_t next{i + 1};
            if (next < m_Code.size() && m_Code[next].text == "{")
            {
                if (m_IsHeader)
                    Report(t.line, "anonymous namespace in a header: it belongs in a .cpp (CONVENTIONS 2.7)");
                continue;
            }
            if (next >= m_Code.size() || m_Code[next].kind != TokenKind::Identifier)
                continue;
            if (next + 1 < m_Code.size() && m_Code[next + 1].text == "=")
                continue;  // namespace alias
            const std::string_view name{m_Code[next].text};
            if (name == "std" || name == "inline")
                continue;
            const bool ok{expected.empty() ? name.ends_with("_types") : name == expected};
            if (!ok)
                Report(t.line, expected.empty()
                                   ? "namespace " + std::string{name} +
                                         " in tests: tests use anonymous namespaces and <topic>_types (CONVENTIONS 7)"
                                   : "namespace " + std::string{name} + " in " + std::string{m_TopDir} +
                                         "/: its code is in namespace " + std::string{expected} + " (CONVENTIONS 2.7)");
        }
    }

    const std::vector<Token>& m_Code;
    const ProjectFiles& m_Files;
    std::string_view m_Dir{};
    std::string_view m_TopDir{};
    std::string_view m_FileName{};
    std::string_view m_Stem{};
    bool m_IsHeader{};
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckFileRules(std::string_view path, const std::vector<Token>& code, const ProjectFiles& files)
{
    return FileChecker{path, code, files}.Run();
}

}  // namespace convention_check
