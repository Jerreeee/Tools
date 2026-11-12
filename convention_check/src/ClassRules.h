#pragma once
// The rules about class bodies: `final` (CONVENTIONS 4.10) and the order of sections and members (3.2).
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <vector>

namespace convention_check
{

std::vector<Violation> CheckClasses(const std::vector<Token>& code, const TypeFacts& facts);

}  // namespace convention_check
