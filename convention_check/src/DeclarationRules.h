#pragma once
// The declaration rules: brace initialisation (CONVENTIONS 4.1, 4.1.1, 4.1.3) for data members and local variables,
// and one data member per declaration (3.4).
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <string_view>
#include <vector>

namespace convention_check
{

/// The violations of the declaration rules. A violation that --fix can repair carries its edits.
std::vector<Violation> CheckDeclarations(std::string_view src, const std::vector<Token>& code,
                                         const std::vector<Token>& comments, const TypeFacts& facts);

}  // namespace convention_check
