#pragma once
// The rules decided by token patterns: attributes, enum class, literals, casts, preprocessor use, comments,
// ownership and more (the list is in CONVENTIONS 3.8).
#include "Tokens.h"
#include "Violation.h"

#include <vector>

namespace convention_check
{

std::vector<Violation> CheckTokenRules(const std::vector<Token>& code, const std::vector<Token>& comments, Area area);

}  // namespace convention_check
