#include "FileRules.h"

#include "Config.h"
#include "Patterns.h"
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

// The header the file at `path` names as its own, and how it is spelled ("Widget.h", in which directory).
struct OwnHeader
{
    std::string path{};
    std::string name{};
};

class FileChecker final
{
public:
    FileChecker(std::string_view path, const std::vector<Token>& code, const ProjectFiles& files, const Rules& rules)
        : m_Code{code}, m_Files{files}, m_Rules{rules}, m_Path{path}
    {
        const std::size_t slash{path.rfind('/')};
        m_Dir = slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash);
        m_FileName = slash == std::string_view::npos ? path : path.substr(slash + 1);
        m_Stem = m_FileName.substr(0, m_FileName.rfind('.'));
        m_IsHeader = std::any_of(files.headerExtensions.begin(), files.headerExtensions.end(),
                                 [&](const std::string& e) { return m_FileName.ends_with(e); });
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
    void Report(std::string_view rule, int line, std::string message)
    {
        if (!m_Rules.On(rule))
            return;
        Violation v{};
        v.line = line;
        v.rule = rule;
        v.message = std::move(message);
        m_Violations.push_back(std::move(v));
    }

    // The naming style of file names (files.name-case): the name up to its first '.', so Widget.test.cpp is checked
    // as Widget. A file name that matches one of the `exceptions` patterns is not checked.
    void CheckName()
    {
        const std::string_view rule{"files.name-case"};
        for (const std::string& pattern : m_Rules.List(rule, "exceptions"))
            if (MatchesGlob(pattern, m_FileName))
                return;
        const std::string style{m_Rules.Text(rule, "case", "PascalCase")};
        if (!MatchesNameStyle(m_FileName.substr(0, m_FileName.find('.')), style))
            Report(rule, 1, "file name " + std::string{m_FileName} + ": files are " + style);
    }

    // Headers start with #pragma once.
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
            Report("files.pragma-once", m_Code.empty() ? 1 : m_Code.front().line,
                   "header does not start with #pragma once");
    }

    // The module whose directory holds `dir` under `sub` (sourceDir or includeDir/scope), the innermost one: its
    // scope and what follows that directory ("ai" for lib/src/ai), or nothing.
    std::optional<std::pair<std::string, std::string>> TryModuleOf(std::string_view dir, bool publicDir) const
    {
        std::optional<std::pair<std::string, std::string>> found{};
        std::size_t longest{};
        for (const auto& [scope, moduleDir] : m_Files.modules)
        {
            const std::string base{moduleDir + "/" +
                                   (publicDir ? m_Files.includeDir + "/" + scope : m_Files.sourceDir)};
            const bool inside{dir == base ||
                              (dir.starts_with(base) && dir.size() > base.size() && dir[base.size()] == '/')};
            if (inside && base.size() > longest)
            {
                longest = base.size();
                found = std::pair{scope, std::string{dir.substr(std::min(dir.size(), base.size() + 1))}};
            }
        }
        return found;
    }

    // The header that belongs to this source: the header next to it with its stem, or with includes.modules the
    // public one of a source in a module's source directory (lib/src/ai/Planner.cpp: lib/include/lib/ai/Planner.h).
    std::optional<OwnHeader> TryOwnHeader() const
    {
        if (m_IsHeader)
            return std::nullopt;
        for (const std::string& extension : m_Files.headerExtensions)
        {
            const std::string name{std::string{m_Stem} + extension};
            const std::string next{m_Dir.empty() ? name : std::string{m_Dir} + "/" + name};
            if (m_Files.paths.contains(next))
                return OwnHeader{next, name};
            if (!m_Rules.On("includes.modules"))
                continue;
            if (const std::optional<std::pair<std::string, std::string>> module{TryModuleOf(m_Dir, false)})
            {
                const auto& [scope, sub] = *module;
                const std::string published{m_Files.modules.at(scope) + "/" + m_Files.includeDir + "/" + scope + "/" +
                                            (sub.empty() ? "" : sub + "/") + name};
                if (m_Files.paths.contains(published))
                    return OwnHeader{published, name};
            }
        }
        return std::nullopt;
    }

    // The first directory of an include ("net" for "net/Socket.h"), empty without one.
    static std::string_view ScopeOf(std::string_view header)
    {
        const std::size_t slash{header.find('/')};
        return slash == std::string_view::npos ? std::string_view{} : header.substr(0, slash);
    }

    bool IsUnscoped(std::string_view header) const
    {
        for (const std::string& name : m_Rules.List("includes.modules", "unscoped"))
            if (name == header)
                return true;
        return false;
    }

    // Whether `header` ("net/Socket.h") is a public header of the module its scope names.
    bool IsPublic(std::string_view header) const
    {
        const auto module = m_Files.modules.find(ScopeOf(header));
        return module != m_Files.modules.end() &&
               m_Files.paths.contains(module->second + "/" + m_Files.includeDir + "/" + std::string{header});
    }

    // includes.modules for one include. A public header (<module>/include/<scope>/) by its scoped path, in quotes
    // or angle brackets (`own-headers`), also next to it (`scoped-everywhere`); any other project header by its
    // name in quotes, from the file next to it; `unscoped` headers by their name in the own-headers spelling;
    // everything else (third-party) in angle brackets, or also in quotes (`third-party-quotes: allowed`).
    void CheckInclude(const Include& include)
    {
        const std::string_view rule{"includes.modules"};
        const bool angleOwn{m_Rules.Text(rule, "own-headers", "quotes") == "angle"};
        const bool quotedThirdParty{m_Rules.Text(rule, "third-party-quotes", "error") == "allowed"};
        const std::string& header{include.header};
        const std::string_view scope{ScopeOf(header)};
        const std::string quoted{"\"" + header + "\""};
        const std::string angled{"<" + header + ">"};
        const std::string own{angleOwn ? angled : quoted};
        if (IsUnscoped(header))
        {
            if (include.angle != angleOwn)
                Report(rule, include.line, (include.angle ? angled : quoted) + ": write " + own);
            return;
        }
        if (IsPublic(header))
        {
            if (include.angle != angleOwn)
                Report(rule, include.line,
                       (include.angle ? angled : quoted) + " is a public project header: write " + own);
            return;
        }
        if (const auto module = m_Files.modules.find(scope); module != m_Files.modules.end())
        {
            Report(rule, include.line,
                   (include.angle ? angled : quoted) + " is not a public header of module " + std::string{scope} +
                       " (" + module->second + "/" + m_Files.includeDir + "/" + std::string{scope} +
                       "/): a private header is included by its name, from the file next to it");
            return;
        }
        const bool projectName{scope.empty() && m_Files.headerNames.contains(header)};
        if (include.angle)
        {
            if (projectName)
                Report(rule, include.line, angled + " is a project header: write " + quoted);
            return;
        }
        const std::string dir{m_Dir};
        if (!m_Files.paths.contains(dir.empty() ? header : dir + "/" + header))
        {
            if (quotedThirdParty && !projectName)
                return;
            Report(rule, include.line,
                   quoted + " is not next to this file: a public project header is included by its scoped path " +
                       "(\"module/" + header + "\"), a third-party one in <>");
            return;
        }
        const std::optional<std::pair<std::string, std::string>> module{TryModuleOf(m_Dir, true)};
        if (module && m_Rules.Text(rule, "scoped-everywhere", "on") == "on")
        {
            const auto& [moduleScope, sub] = *module;
            const std::string scoped{moduleScope + "/" + (sub.empty() ? "" : sub + "/") + header};
            Report(rule, include.line,
                   "write " + (angleOwn ? "<" + scoped + ">" : "\"" + scoped + "\"") +
                       ": a public header is included by its scoped path, also next to it");
        }
    }

    // The own header first (includes.own-header-first), then every include as CheckInclude says.
    void CheckIncludes()
    {
        std::vector<Include> includes{};
        for (const Token& t : m_Code)
            if (std::optional<Include> include{ParseInclude(t)})
                includes.push_back(*include);
        if (const std::optional<OwnHeader> own{TryOwnHeader()})
        {
            const bool first{!includes.empty() && (includes.front().header == own->name ||
                                                   includes.front().header.ends_with("/" + own->name))};
            if (!first)
                Report("includes.own-header-first", includes.empty() ? 1 : includes.front().line,
                       "the first include is the file's own header, " + own->name);
        }
        if (m_Rules.On("includes.modules"))
        {
            for (const Include& include : includes)
                CheckInclude(include);
        }
    }

    // Never `using namespace std` (or a namespace inside std) in a header, at any scope: it would reach every file
    // that includes the header. A .cpp may use it.
    void CheckUsingStd()
    {
        if (!m_IsHeader)
            return;
        for (std::size_t i{}; i + 2 < m_Code.size(); ++i)
        {
            const bool usingStd{m_Code[i].text == "using" && m_Code[i + 1].text == "namespace" &&
                                m_Code[i + 2].text == "std" && m_Code[i].kind == TokenKind::Identifier};
            if (usingStd)
                Report("namespaces.no-using-std-in-header", m_Code[i].line,
                       "using namespace std in a header: write std::");
        }
    }

    // The namespace pattern of this file (namespaces.by-directory: its name in `files`, else the `directories`
    // pattern that matches the most leading folders of its path), and that pattern; empty: not checked.
    std::pair<std::string, std::string> ExpectedNamespace() const
    {
        const std::string_view rule{"namespaces.by-directory"};
        for (const auto& [name, pattern] : m_Rules.Pairs(rule, "files"))
            if (name == m_FileName)
                return {pattern, name};
        std::pair<std::string, std::string> best{};
        int longest{-1};
        for (const auto& [dirs, pattern] : m_Rules.Pairs(rule, "directories"))
        {
            const int matched{MatchedPrefix(dirs, m_Path)};
            if (matched > longest && matched < int(std::count(m_Path.begin(), m_Path.end(), '/')) + 1)
            {
                longest = matched;
                best = {pattern, dirs + "/"};
            }
        }
        return best;
    }

    // The namespace of each directory; std is allowed everywhere (std::hash specialisations), anonymous namespaces
    // in .cpp files.
    void CheckNamespaces()
    {
        const auto [expected, where] = ExpectedNamespace();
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
                    Report("namespaces.no-anonymous-in-header", t.line,
                           "anonymous namespace in a header: it belongs in a .cpp");
                continue;
            }
            if (expected.empty() || next >= m_Code.size() || m_Code[next].kind != TokenKind::Identifier)
                continue;
            if (next + 1 < m_Code.size() && m_Code[next + 1].text == "=")
                continue;  // namespace alias
            const std::string_view name{m_Code[next].text};
            if (name == "std" || name == "inline" || MatchesGlob(expected, name))
                continue;
            Report("namespaces.by-directory", t.line,
                   "namespace " + std::string{name} + " in " + where + ": " +
                       (expected.find('*') == std::string::npos ? "its code is in namespace " + expected
                                                                : "its namespaces are anonymous or match " + expected));
        }
    }

    const std::vector<Token>& m_Code;
    const ProjectFiles& m_Files;
    const Rules& m_Rules;
    std::string m_Path{};
    std::string_view m_Dir{};
    std::string_view m_FileName{};
    std::string_view m_Stem{};
    bool m_IsHeader{};
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckFileRules(std::string_view path, const std::vector<Token>& code, const ProjectFiles& files,
                                      const Rules& rules)
{
    return FileChecker{path, code, files, rules}.Run();
}

}  // namespace convention_check
