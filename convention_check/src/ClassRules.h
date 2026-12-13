#pragma once
// The rules about class bodies: `final` (classes.final) and the order of sections and members
// (classes.friends-first, classes.public-first, classes.member-order).
#include "Config.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <vector>

namespace convention_check
{

std::vector<Violation> CheckClasses(const std::vector<Token>& code, const TypeFacts& facts, const Rules& rules);

}  // namespace convention_check
