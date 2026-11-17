#pragma once
// The declaration rules: brace initialisation for data members and local variables (init.*), one data member per
// declaration and the naming of data members (members.*).
#include "Config.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <string_view>
#include <vector>

namespace convention_check
{

/// The violations of the declaration rules that `rules` turns on. A violation that --fix can repair carries its
/// edits.
std::vector<Violation> CheckDeclarations(std::string_view src, const std::vector<Token>& code,
                                         const std::vector<Token>& comments, const TypeFacts& facts,
                                         const Rules& rules);

}  // namespace convention_check
