// convention_check: checks C++ coding conventions that clang-format cannot, and fixes what can be fixed safely.
// It knows nothing about a project: every rule is off until the configuration file turns it on.
//
//   convention_check [--config FILE] [--fix] [--exclude PATH]... [PATH...]
//                                       no PATH: the configuration's paths
//   convention_check [--config FILE] --size-baseline [PATH...]
//                                       size-allowances entries for every size over a limit today
//   convention_check [--config FILE] --test-expect [--area DIR | --path PATH] FILE...
//                                       lines marked expect-error / expect-warning must be exactly the reported ones
//   convention_check [--config FILE] --test-fix INPUT EXPECTED
//                                       --fix on INPUT must give EXPECTED
//   convention_check --list-rules       every rule, with its options
//
// The configuration is .convention-check.yaml in the current directory or the nearest one above it (or --config):
// its directory is the project root (or the `root` it names), and paths are reported relative to the root. It
// says which rules are on and with which options (`rules`), how areas of the project change them (`areas`: path
// patterns such as "tests" or "**/tests"), which directories are checked (`paths`), whose files and types the rules
// know (`read`, by default `paths`), which are never entered (`skip`: name or path patterns; dot directories never
// are), which files are headers and sources (`extensions`), and the indent --fix writes (`fix`). A rule's `doc`
// option names the section of the document (`document`) its messages refer to. Files with CRLF line ends are
// checked as if they had LF ones, and --fix keeps their CRLF.
//
// The rules:
// * BraceRules: which control-flow bodies have braces. Fixable.
// * TokenRules: rules decided by token patterns (attributes, enum class, literals, casts, preprocessor use,
//   comments, ownership, ...).
// * DeclarationRules: brace initialisation of members and locals, one member per declaration, member names by
//   keyword. Fixable.
// * FunctionRules: Try and Get names, noexcept. ClassRules: final, the order in a class.
// * FileRules: file names, #pragma once, the order and spelling of includes, namespaces.
// * SizeRules: the length and nesting of functions, the members of classes, the lines of files. Over a limit is an
//   error, unless `size-allowances` lists the code: then it is a warning (or nothing, within an approved allowance).
//   What the rules know about the project's types (TypeFacts) is collected from all its files first.
//
// --area gives a fixture file the rules of that area; --path makes it the file at that path (file rules
// included). Exit code: 0 clean, 1 violations found or a test failed, 2 usage, configuration or I/O error. Size
// warnings are printed as "path:line: warning: ..." and leave the exit code 0: they ask the owner, they do not fail.
//
// --fix rewrites the files in place: braces first, then declarations and east const. It keeps the indentation right
// for code that clang-format already formatted; run clang-format on the fixed files afterwards, and build: a value
// that narrows does not compile in braces and needs an explicit conversion.
#include "BraceRules.h"
#include "ClassRules.h"
#include "Config.h"
#include "DeclarationRules.h"
#include "Edits.h"
#include "FileRules.h"
#include "FunctionRules.h"
#include "SizeRules.h"
#include "TokenRules.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{

namespace fs = std::filesystem;
using namespace convention_check;

// `text` with every "\r\n" replaced by "\n" when `to` is "\n", or every "\n" by "\r\n" when it is "\r\n".
std::string WithLineEnds(std::string_view text, std::string_view to)
{
    std::string out{};
    out.reserve(text.size());
    for (std::size_t i{}; i < text.size(); ++i)
    {
        if (to == "\n" && text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
            continue;
        if (to == "\r\n" && text[i] == '\n')
            out += '\r';
        out += text[i];
    }
    return out;
}

// A file's text with "\n" line ends (the rules see no '\r'), and whether the file had "\r\n" ones.
struct Source
{
    std::string text{};
    bool crlf{};
};

std::optional<Source> ReadFile(const fs::path& path)
{
    const std::ifstream in{path, std::ios::binary};
    if (!in)
        return std::nullopt;
    std::ostringstream text{};
    text << in.rdbuf();
    const std::string raw{text.str()};
    const bool crlf{raw.find("\r\n") != std::string::npos};
    return Source{crlf ? WithLineEnds(raw, "\n") : raw, crlf};
}

// Writes `text` (with "\n" line ends) with the line ends the file had.
bool WriteFile(const fs::path& path, std::string_view text, bool crlf)
{
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    const std::string written{crlf ? WithLineEnds(text, "\r\n") : std::string{text}};
    out.write(written.data(), std::streamsize(written.size()));
    return bool(out);
}

// A path relative to the project root with '/', or nothing for a file outside it.
std::string RelativePath(const fs::path& path, const Config& config)
{
    std::error_code ec{};
    const std::string relative{fs::proximate(fs::absolute(path, ec), config.Root(), ec).generic_string()};
    return ec || relative.starts_with("..") ? std::string{} : relative;
}

bool IsSkippedDir(const fs::path& dir, const Config& config, const std::vector<fs::path>& excludes)
{
    if (config.IsSkippedDir(dir.filename().string(), RelativePath(dir, config)))
        return true;
    std::error_code ec{};
    return std::any_of(excludes.begin(), excludes.end(),
                       [&](const fs::path& ex) { return fs::equivalent(dir, ex, ec); });
}

// The source files under `paths`, sorted. Returns false (after printing why) when a path does not exist.
bool CollectFiles(const std::vector<fs::path>& paths, const Config& config, const std::vector<fs::path>& excludes,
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
            if (it->is_directory(ec) && IsSkippedDir(it->path(), config, excludes))
                it.disable_recursion_pending();
            else if (it->is_regular_file(ec) && config.IsChecked(it->path()))
                files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    return true;
}

// What the rules know about the whole project.
struct Project
{
    TypeFacts facts{};
    ProjectFiles files{};
};

// Those of the directories `dirs` (relative to the root) that exist.
std::vector<fs::path> ExistingDirs(const Config& config, const std::vector<std::string>& dirs)
{
    std::vector<fs::path> roots{};
    for (const std::string& dir : dirs)
    {
        std::error_code ec{};
        const fs::path path{config.Root() / dir};
        if (fs::exists(path, ec))
            roots.push_back(path);
    }
    return roots;
}

// The module of a file under a public include directory: "libs/net/include/net/Socket.h" is in module libs/net,
// whose scope is net (the folder after `includeDir` repeats the module's name). Adds it to `modules`.
void AddModule(std::string_view relative, std::string_view includeDir,
               std::map<std::string, std::string, std::less<>>& modules)
{
    std::vector<std::string_view> folders{};
    for (std::string_view rest{relative}; !rest.empty();)
    {
        const std::size_t slash{rest.find('/')};
        folders.push_back(rest.substr(0, slash));
        rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);
    }
    for (std::size_t i{1}; i + 2 < folders.size(); ++i)
    {
        if (folders[i] != includeDir || folders[i + 1] != folders[i - 1])
            continue;
        std::string dir{};
        for (std::size_t k{}; k < i; ++k)
            dir += (k == 0 ? "" : "/") + std::string{folders[k]};
        modules.try_emplace(std::string{folders[i - 1]}, dir);
    }
}

// The project's files (the configuration's `read` directories) and what they say about its types, and the
// `extra` files' types.
Project CollectProject(const Config& config, const std::vector<fs::path>& extra)
{
    std::vector<fs::path> files{};
    CollectFiles(ExistingDirs(config, config.ReadPaths()), config, {}, files);
    const Rules rules{config.For({})};
    Project project{};
    project.files.includeDir = rules.Text("includes.modules", "include-dir", "include");
    project.files.sourceDir = rules.Text("includes.modules", "source-dir", "src");
    project.files.headerExtensions = config.HeaderExtensions();
    for (const fs::path& path : files)
    {
        const std::string relative{RelativePath(path, config)};
        project.files.paths.insert(relative);
        if (config.IsHeader(path))
            project.files.headerNames.insert(path.filename().string());
        AddModule(relative, project.files.includeDir, project.files.modules);
    }
    files.insert(files.end(), extra.begin(), extra.end());
    for (const fs::path& path : files)
        if (const std::optional<Source> src{ReadFile(path)})
            project.facts.Collect(Split(Tokenize(src->text)).code);
    return project;
}

// Whether the file at `path` is a header: its extension is one of the project's header extensions.
bool IsHeaderPath(std::string_view path, const Project& project)
{
    const std::string extension{fs::path{path}.extension().string()};
    const std::vector<std::string>& headers{project.files.headerExtensions};
    return std::find(headers.begin(), headers.end(), extension) != headers.end();
}

// Every violation of one source text, in line order. `path` is relative to the root; empty: no file rules, and no
// size allowances.
std::vector<Violation> CheckSource(std::string_view src, std::string_view path, const Rules& rules,
                                   const Project& project, std::span<const SizeAllowance> allowances)
{
    const SplitTokens tokens{Split(Tokenize(src))};
    std::vector<Violation> all{CheckBraces(tokens.code, tokens.comments, rules)};
    for (const std::vector<Violation>& more :
         {CheckTokenRules(tokens.code, tokens.comments, rules),
          CheckDeclarations(src, tokens.code, tokens.comments, project.facts, rules),
          CheckFunctions(tokens.code, project.facts, rules), CheckClasses(tokens.code, project.facts, rules)})
        all.insert(all.end(), more.begin(), more.end());
    if (!path.empty())
    {
        const std::vector<Violation> fileRules{CheckFileRules(path, tokens.code, project.files, rules)};
        all.insert(all.end(), fileRules.begin(), fileRules.end());
    }
    const std::vector<Violation> sizes{
        CheckSizes(MeasureSizes(src, tokens.code, IsHeaderPath(path, project), rules), path, allowances)};
    all.insert(all.end(), sizes.begin(), sizes.end());
    std::stable_sort(all.begin(), all.end(), [](const Violation& a, const Violation& b) { return a.line < b.line; });
    return all;
}

// The braces, then the declarations and token rules, each until nothing fixable is left (or a few passes).
std::string FixSource(std::string src, const TypeFacts& facts, const Rules& rules, std::string_view indent)
{
    std::vector<Violation> remaining{};
    src = FixBraces(std::move(src), rules, indent, remaining);
    for (int pass{}; pass < 4; ++pass)
    {
        std::vector<Edit> edits{};
        const SplitTokens tokens{Split(Tokenize(src))};
        for (const std::vector<Violation>& found : {CheckDeclarations(src, tokens.code, tokens.comments, facts, rules),
                                                    CheckTokenRules(tokens.code, tokens.comments, rules)})
            for (const Violation& v : found)
                edits.insert(edits.end(), v.edits.begin(), v.edits.end());
        if (edits.empty())
            break;
        src = ApplyEdits(src, std::move(edits));
    }
    return src;
}

// Prints the violations of the file at `path` (`relative`: from the project root, or empty outside it).
void Print(const fs::path& path, std::string_view relative, const std::vector<Violation>& violations,
           const Rules& rules)
{
    const std::string name{relative.empty() ? path.string() : std::string{relative}};
    for (const Violation& v : violations)
        std::printf("%s:%d: %s%s%s\n", name.c_str(), v.line, v.warning ? "warning: " : "", v.message.c_str(),
                    rules.Suffix(v.rule).c_str());
}

int RunCheck(const Config& config, std::vector<fs::path> paths, const std::vector<fs::path>& excludes, bool fix)
{
    if (paths.empty())
        paths = ExistingDirs(config, config.Paths());
    if (paths.empty())
    {
        std::fprintf(stderr, "convention_check: nothing to check (no PATH, and no existing `paths` in the "
                             "configuration)\n");
        return 2;
    }
    std::vector<fs::path> files{};
    if (!CollectFiles(paths, config, excludes, files))
        return 2;
    const Project project{CollectProject(config, files)};
    std::size_t total{};
    std::size_t warnings{};
    std::size_t fixedFiles{};
    for (const fs::path& path : files)
    {
        const std::optional<Source> src{ReadFile(path)};
        if (!src)
        {
            std::fprintf(stderr, "convention_check: cannot read %s\n", path.string().c_str());
            return 2;
        }
        const std::string relative{RelativePath(path, config)};
        const Rules rules{config.For(relative)};
        std::vector<Violation> violations{CheckSource(src->text, relative, rules, project, config.SizeAllowances())};
        if (fix && !violations.empty())
        {
            const std::string fixed{FixSource(src->text, project.facts, rules, config.Indent())};
            if (fixed != src->text)
            {
                if (!WriteFile(path, fixed, src->crlf))
                {
                    std::fprintf(stderr, "convention_check: cannot write %s\n", path.string().c_str());
                    return 2;
                }
                std::printf("fixed %s\n", path.string().c_str());
                ++fixedFiles;
                violations = CheckSource(fixed, relative, rules, project, config.SizeAllowances());
            }
        }
        Print(path, relative, violations, rules);
        const auto warned =
            std::count_if(violations.begin(), violations.end(), [](const Violation& v) { return v.warning; });
        warnings += std::size_t(warned);
        total += violations.size() - std::size_t(warned);
    }
    if (fixedFiles > 0)
        std::printf("convention_check: fixed %zu file(s); run clang-format on them and build\n", fixedFiles);
    if (total > 0)
    {
        const std::string document{config.DocumentFile().empty() ? std::string{} : " (" + config.DocumentFile() + ")"};
        std::printf("convention_check: %zu violation(s) of the coding conventions%s\n", total, document.c_str());
    }
    if (warnings > 0)
        std::printf("convention_check: %zu size warning(s), allowed in the configuration's size-allowances for now: "
                    "they do not fail the check; ask the owner about them, never restructure on your own\n",
                    warnings);
    return total > 0 ? 1 : 0;
}

// Prints a size-allowances entry for every file, function and class over a size limit today, at its size today.
int RunSizeBaseline(const Config& config, std::vector<fs::path> paths)
{
    if (paths.empty())
        paths = ExistingDirs(config, config.Paths());
    std::vector<fs::path> files{};
    if (paths.empty() || !CollectFiles(paths, config, {}, files))
        return 2;
    const Project project{CollectProject(config, {})};
    std::printf("size-allowances:\n");
    for (const fs::path& path : files)
    {
        const std::optional<Source> src{ReadFile(path)};
        if (!src)
            return 2;
        const std::string relative{RelativePath(path, config)};
        const std::vector<SizeFinding> findings{MeasureSizes(src->text, Split(Tokenize(src->text)).code,
                                                             IsHeaderPath(relative, project), config.For(relative))};
        for (const std::string& entry : AllowanceEntries(findings, relative))
            std::printf("%s\n", entry.c_str());
    }
    return 0;
}

// Every line containing "expect-error" must be reported as an error, every line containing "expect-warning" as a
// warning, and nothing else. The type facts come from the fixtures,
// the project files from the configuration's paths. `playedPath`: the file each fixture plays (empty: none, no
// file rules); `area`: the area whose rules apply when there is none.
int RunTestExpect(const Config& config, const std::vector<fs::path>& files, std::string_view area,
                  std::string_view playedPath)
{
    Project project{CollectProject(config, {})};
    project.facts = TypeFacts{};
    std::vector<std::string> sources{};
    for (const fs::path& path : files)
    {
        const std::optional<Source> src{ReadFile(path)};
        if (!src)
        {
            std::fprintf(stderr, "convention_check: cannot read %s\n", path.string().c_str());
            return 2;
        }
        project.facts.Collect(Split(Tokenize(src->text)).code);
        sources.push_back(src->text);
    }
    const Rules rules{config.For(playedPath.empty() ? area : playedPath)};
    int failures{};
    for (std::size_t i{}; i < files.size(); ++i)
    {
        const std::string fixture{files[i].string()};
        std::set<std::pair<int, bool>> expected{};  // line, warning
        for (const Token& t : Tokenize(sources[i]))
        {
            if (t.kind != TokenKind::Comment && t.kind != TokenKind::Preprocessor)
                continue;
            if (t.text.find("expect-error") != std::string_view::npos)
                expected.insert({t.line, false});
            if (t.text.find("expect-warning") != std::string_view::npos)
                expected.insert({t.line, true});
        }
        std::set<std::pair<int, bool>> reported{};
        for (const Violation& v : CheckSource(sources[i], playedPath, rules, project, config.SizeAllowances()))
        {
            reported.insert({v.line, v.warning});
            if (!expected.contains({v.line, v.warning}))
            {
                std::printf("%s:%d: unexpected %s: %s%s\n", fixture.c_str(), v.line, v.warning ? "warning" : "error",
                            v.message.c_str(), rules.Suffix(v.rule).c_str());
                ++failures;
            }
        }
        for (const auto& [line, warning] : expected)
        {
            if (!reported.contains({line, warning}))
            {
                std::printf("%s:%d: expected %s, none reported\n", fixture.c_str(), line,
                            warning ? "a warning" : "an error");
                ++failures;
            }
        }
    }
    std::printf("convention_check --test-expect: %s\n", failures == 0 ? "passed" : "FAILED");
    return failures == 0 ? 0 : 1;
}

int RunTestFix(const Config& config, const fs::path& inputPath, const fs::path& expectedPath)
{
    const std::optional<Source> input{ReadFile(inputPath)};
    const std::optional<Source> expected{ReadFile(expectedPath)};
    if (!input || !expected)
    {
        std::fprintf(stderr, "convention_check: cannot read the --test-fix files\n");
        return 2;
    }
    Project project{};
    project.facts.Collect(Split(Tokenize(input->text)).code);
    const Rules rules{config.For({})};
    const std::string fixed{FixSource(input->text, project.facts, rules, config.Indent())};
    const std::vector<Violation> remaining{CheckSource(fixed, {}, rules, project, {})};
    Print(inputPath, {}, remaining, rules);
    if (fixed == expected->text && remaining.empty())
    {
        std::printf("convention_check --test-fix: passed\n");
        return 0;
    }
    std::istringstream got{fixed};
    std::istringstream want{expected->text};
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

int ListRules()
{
    for (const RuleInfo& rule : AllRules())
        std::printf("%-36s %.*s%s%.*s\n", std::string{rule.id}.c_str(), int(rule.summary.size()), rule.summary.data(),
                    rule.options.empty() ? "" : "; options: ", int(rule.options.size()), rule.options.data());
    std::printf("Every rule also takes `doc`: the section of the configured document its messages name.\n");
    return 0;
}

int Usage()
{
    std::fprintf(stderr, "usage: convention_check [--config FILE] [--fix] [--exclude PATH]... [PATH...]\n"
                         "       convention_check [--config FILE] --size-baseline [PATH...]\n"
                         "       convention_check [--config FILE] --test-expect [--area DIR | --path PATH] FILE...\n"
                         "       convention_check [--config FILE] --test-fix INPUT EXPECTED\n"
                         "       convention_check --list-rules\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv)
{
    std::vector<std::string_view> args(argv + 1, argv + argc);
    if (args.size() == 1 && args.front() == "--list-rules")
        return ListRules();
    std::optional<fs::path> configPath{};
    if (args.size() >= 2 && args.front() == "--config")
    {
        configPath = fs::path{args[1]};
        args.erase(args.begin(), args.begin() + 2);
    }
    else
    {
        std::error_code ec{};
        configPath = TryFindConfig(fs::current_path(ec));
    }
    if (!configPath)
    {
        std::fprintf(stderr, "convention_check: no %s in this directory or above it (or pass --config FILE)\n",
                     std::string{CONFIG_FILE_NAME}.c_str());
        return 2;
    }
    const std::expected<Config, std::string> config{Config::Load(*configPath)};
    if (!config)
    {
        std::fprintf(stderr, "convention_check: %s\n", config.error().c_str());
        return 2;
    }

    if (!args.empty() && args.front() == "--test-expect")
    {
        std::size_t first{1};
        std::string_view area{};
        std::string_view path{};
        if (args.size() > 2 && (args[1] == "--area" || args[1] == "--path"))
        {
            (args[1] == "--area" ? area : path) = args[2];
            first = 3;
        }
        return args.size() <= first
                   ? Usage()
                   : RunTestExpect(*config, {args.begin() + std::ptrdiff_t(first), args.end()}, area, path);
    }
    if (!args.empty() && args.front() == "--size-baseline")
        return RunSizeBaseline(*config, {args.begin() + 1, args.end()});
    if (!args.empty() && args.front() == "--test-fix")
        return args.size() != 3 ? Usage() : RunTestFix(*config, args[1], args[2]);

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
    return RunCheck(*config, std::move(paths), excludes, fix);
}
