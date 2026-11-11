#pragma once
// The brace rules of CONVENTIONS 3.1, 3.1.1 and 3.1.2: which control-flow bodies have braces.
#include "Tokens.h"
#include "Violation.h"

#include <string>
#include <vector>

namespace convention_check
{

std::vector<Violation> CheckBraces(const std::vector<Token>& code, const std::vector<Token>& comments);

/// Adds and removes braces until the brace rules hold. Returns the fixed text and the brace violations left
/// (normally none).
std::string FixBraces(std::string src, std::vector<Violation>& remaining);

}  // namespace convention_check
