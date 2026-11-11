#pragma once
// What every rule reports, and which rules apply to a file.
#include "Edits.h"

#include <cstddef>
#include <string>
#include <vector>

namespace convention_check
{

struct Violation
{
    int line{};
    std::string message{};
    std::vector<Edit> edits{};  // what --fix changes, for the rules other than the braces; empty: not fixable
    // The fields below are only used by the brace rules, which --fix repairs in passes of its own.
    bool addBraces{};  // else: remove them
    std::size_t keywordIdx{};
    std::size_t bodyFirstIdx{};
    std::size_t bodyLastIdx{};
    int depth{};  // control-flow nesting, orders the closing braces --fix inserts at the same place
};

// Which rules apply to a file, from its first directory.
enum class Area
{
    Engine,  // include/, src/
    Tests,  // tests/: may use platform code and its own macros
    Other,
};

}  // namespace convention_check
