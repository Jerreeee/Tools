// convention_check: checks the coding conventions that clang-format cannot, and fixes what can be fixed safely.
//
//   convention_check [--fix] [--exclude PATH]... PATH...
//   convention_check --test-expect [--area DIR] FILE...   lines marked expect-error must be exactly the reported ones
//   convention_check --test-fix INPUT EXPECTED            --fix on INPUT must give EXPECTED
//
// The rules:
// * BraceRules: which control-flow bodies have braces (CONVENTIONS 3.1, 3.1.1, 3.1.2). Fixable.
// * TokenRules: rules decided by token patterns (attributes, enum class, literals, casts, preprocessor use,
//   comments, ownership, ...; the list is in CONVENTIONS 3.8).
// * DeclarationRules: brace initialisation of members and locals (4.1), one member per declaration (3.4). Fixable.
//   Whether a type has a default constructor comes from TypeFacts, collected from the whole project first.
//
// A PATH is a file or a directory, searched recursively for .h / .cpp files (third_party, build* and dot
// directories are skipped). Run it from the repository root: the first directory of a path decides which rules
// apply (include/ and src/ are the engine; tests/ may use platform code and its own macros, CONVENTIONS 6, 2.8), and
// the type facts are collected from the project directories there. --area gives a fixture file the rules of that
// directory. Exit code: 0 clean, 1 violations found or a test failed, 2 usage or I/O error.
//
// --fix rewrites the files in place: braces first, then declarations and east const. It keeps the indentation right for code that
// clang-format already formatted; run clang-format on the fixed files afterwards, and build: a value that narrows
// does not compile in braces and needs an explicit conversion (4.4).
#include "BraceRules.h"
#include "DeclarationRules.h"
#include "Edits.h"
#include "TokenRules.h"
#include "Tokens.h"
#include "Violation.h"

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
using namespace convention_check;

constexpr std::string_view PROJECT_DIRS[]{"include", "src", "game", "app", "demo", "tools", "config", "tests"};

std::optional<std::string> ReadFile(const fs::path& path)
{
    const std::ifstream in{path, std::ios::binary};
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

// The type facts of the project directories under the current directory, and of `extra` files.
TypeFacts CollectTypeFacts(const std::vector<fs::path>& extra)
{
    std::vector<fs::path> roots{};
    for (const std::string_view dir : PROJECT_DIRS)
    {
        std::error_code ec{};
        if (fs::is_directory(dir, ec))
            roots.emplace_back(dir);
    }
    std::vector<fs::path> files{};
    CollectFiles(roots, {}, files);
    files.insert(files.end(), extra.begin(), extra.end());
    TypeFacts facts{};
    for (const fs::path& path : files)
        if (const std::optional<std::string> src{ReadFile(path)})
            facts.Collect(Split(Tokenize(*src)).code);
    return facts;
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
    if (std::find(std::begin(PROJECT_DIRS), std::end(PROJECT_DIRS), dir) != std::end(PROJECT_DIRS))
        return Area::Other;
    return std::nullopt;
}

// Every violation of one source text, in line order.
std::vector<Violation> CheckSource(std::string_view src, Area area, const TypeFacts& facts)
{
    const SplitTokens tokens{Split(Tokenize(src))};
    std::vector<Violation> all{CheckBraces(tokens.code, tokens.comments)};
    for (const std::vector<Violation>& more : {CheckTokenRules(tokens.code, tokens.comments, area),
                                               CheckDeclarations(src, tokens.code, tokens.comments, facts)})
        all.insert(all.end(), more.begin(), more.end());
    std::stable_sort(all.begin(), all.end(), [](const Violation& a, const Violation& b) { return a.line < b.line; });
    return all;
}

// The braces, then the declarations and token rules, each until nothing fixable is left (or a few passes).
std::string FixSource(std::string src, const TypeFacts& facts)
{
    std::vector<Violation> remaining{};
    src = FixBraces(std::move(src), remaining);
    for (int pass{}; pass < 4; ++pass)
    {
        std::vector<Edit> edits{};
        const SplitTokens tokens{Split(Tokenize(src))};
        for (const std::vector<Violation>& found : {CheckDeclarations(src, tokens.code, tokens.comments, facts),
                                                    CheckTokenRules(tokens.code, tokens.comments, Area::Other)})
            for (const Violation& v : found)
                edits.insert(edits.end(), v.edits.begin(), v.edits.end());
        if (edits.empty())
            break;
        src = ApplyEdits(src, std::move(edits));
    }
    return src;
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
    const TypeFacts facts{CollectTypeFacts(files)};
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
        std::vector<Violation> violations{CheckSource(*src, area, facts)};
        if (fix && !violations.empty())
        {
            const std::string fixed{FixSource(*src, facts)};
            if (fixed != *src)
            {
                if (!WriteFile(path, fixed))
                {
                    std::fprintf(stderr, "convention_check: cannot write %s\n", path.string().c_str());
                    return 2;
                }
                std::printf("fixed %s\n", path.string().c_str());
                ++fixedFiles;
                violations = CheckSource(fixed, area, facts);
            }
        }
        Print(path, violations);
        total += violations.size();
    }
    if (fixedFiles > 0)
        std::printf("convention_check: fixed %zu file(s); run clang-format on them and build\n", fixedFiles);
    if (total > 0)
        std::printf("convention_check: %zu violation(s) of the coding conventions (docs/CONVENTIONS.md)\n", total);
    return total > 0 ? 1 : 0;
}

// Every line containing "expect-error" must be reported, and nothing else. The type facts come from the fixtures.
int RunTestExpect(const std::vector<fs::path>& files, Area area)
{
    TypeFacts facts{};
    std::vector<std::string> sources{};
    for (const fs::path& path : files)
    {
        const std::optional<std::string> src{ReadFile(path)};
        if (!src)
        {
            std::fprintf(stderr, "convention_check: cannot read %s\n", path.string().c_str());
            return 2;
        }
        facts.Collect(Split(Tokenize(*src)).code);
        sources.push_back(*src);
    }
    int failures{};
    for (std::size_t i{}; i < files.size(); ++i)
    {
        const std::string path{files[i].string()};
        std::set<int> expected{};
        for (const Token& t : Tokenize(sources[i]))
            if ((t.kind == TokenKind::Comment || t.kind == TokenKind::Preprocessor) &&
                t.text.find("expect-error") != std::string_view::npos)
                expected.insert(t.line);
        std::set<int> reported{};
        for (const Violation& v : CheckSource(sources[i], area, facts))
        {
            reported.insert(v.line);
            if (!expected.contains(v.line))
            {
                std::printf("%s:%d: unexpected: %s\n", path.c_str(), v.line, v.message.c_str());
                ++failures;
            }
        }
        for (const int line : expected)
        {
            if (!reported.contains(line))
            {
                std::printf("%s:%d: expected an error, none reported\n", path.c_str(), line);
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
    TypeFacts facts{};
    facts.Collect(Split(Tokenize(*input)).code);
    const std::string fixed{FixSource(*input, facts)};
    const std::vector<Violation> remaining{CheckSource(fixed, Area::Other, facts)};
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
