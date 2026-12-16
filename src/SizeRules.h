#pragma once
// The size rules: how long a function body is and how deeply it nests (sizes.function), how many member functions
// and data members a class has (sizes.class), how many lines a file has (sizes.file). Code over a limit is an error,
// unless the configuration's `size-allowances` lists it: then it is a warning, or nothing while an approved
// allowance holds.
#include "Config.h"
#include "Tokens.h"
#include "Violation.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

/// One measure of a file, function or class that is over its limit.
struct SizeFinding
{
    SizeKind kind{};
    std::string name{};  // the function ("Ship::Build") or class ("Ship::Deck"); empty for the file
    std::string_view measure{};  // lines, nesting, functions or data
    int value{};
    int limit{};
    int line{};
    std::string_view rule{};  // sizes.file, sizes.function or sizes.class
};

/// The measures of `src` (its tokens without comments: `code`) that are over the limits the rules set.
std::vector<SizeFinding> MeasureSizes(std::string_view src, const std::vector<Token>& code, bool header,
                                      const Rules& rules);

/// The findings as errors or warnings, by the allowances for the file at `path` (relative to the root).
std::vector<Violation> CheckSizes(const std::vector<SizeFinding>& findings, std::string_view path,
                                  std::span<const SizeAllowance> allowances);

/// The `size-allowances` entries that allow the findings of the file at `path` at their sizes today, one line of YAML
/// each (one per file, function or class; overloads of a name share theirs, at the largest size).
std::vector<std::string> AllowanceEntries(const std::vector<SizeFinding>& findings, std::string_view path);

}  // namespace convention_check
