#pragma once
// The brace rules: which control-flow bodies have braces (braces.if, braces.loop, braces.do).
#include "Config.h"
#include "Tokens.h"
#include "Violation.h"

#include <string>
#include <vector>

namespace convention_check
{

std::vector<Violation> CheckBraces(const std::vector<Token>& code, const std::vector<Token>& comments,
                                   const Rules& rules);

/// Adds and removes braces until the brace rules that `rules` turns on hold, indenting new bodies by
/// `indentWidth` spaces. Returns the fixed text and the brace violations left (normally none).
std::string FixBraces(std::string src, const Rules& rules, int indentWidth, std::vector<Violation>& remaining);

}  // namespace convention_check
