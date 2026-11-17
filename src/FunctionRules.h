#pragma once
// The rules about function declarations: what a `Try` or `Get` name promises (functions.try, functions.get) and
// where `noexcept` belongs (functions.noexcept).
#include "Config.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <vector>

namespace convention_check
{

std::vector<Violation> CheckFunctions(const std::vector<Token>& code, const TypeFacts& facts, const Rules& rules);

}  // namespace convention_check
