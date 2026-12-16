#pragma once
// What every rule reports.
#include "Edits.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

struct Violation
{
    int line{};
    std::string_view rule{};  // the rule's id ("enums.enum-class")
    std::string message{};  // without the rule's suffix (Rules::Suffix)
    std::vector<Edit> edits{};  // what --fix changes, for the rules other than the braces; empty: not fixable
    bool warning{};  // a size the configuration allows for now (size-allowances): reported, does not fail the check
    // The fields below are only used by the brace rules, which --fix repairs in passes of its own.
    bool addBraces{};  // else: remove them
    std::size_t keywordIdx{};
    std::size_t bodyFirstIdx{};
    std::size_t bodyLastIdx{};
    int depth{};  // control-flow nesting, orders the closing braces --fix inserts at the same place
};

}  // namespace convention_check
