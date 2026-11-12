#pragma once
// The rules about function declarations: what a `Try` or `Get` name promises (CONVENTIONS 2.2) and where
// `noexcept` belongs (4.5).
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <vector>

namespace convention_check
{

std::vector<Violation> CheckFunctions(const std::vector<Token>& code, const TypeFacts& facts);

}  // namespace convention_check
