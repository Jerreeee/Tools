#pragma once
// The rules decided by token patterns: attributes, enum class, literals, casts, preprocessor use, comments,
// ownership and more.
#include "Config.h"
#include "Tokens.h"
#include "Violation.h"

#include <vector>

namespace convention_check
{

/// The violations of the token rules that `rules` turns on. A violation that --fix can repair carries its edits.
std::vector<Violation> CheckTokenRules(const std::vector<Token>& code, const std::vector<Token>& comments,
                                       const Rules& rules);

}  // namespace convention_check
