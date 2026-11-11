#pragma once
// The declaration rules: brace initialisation (CONVENTIONS 4.1, 4.1.1, 4.1.3) for data members and local variables,
// and one data member per declaration (3.4).
#include "Tokens.h"
#include "Violation.h"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

/// What the declaration rules know about the project's types, collected from every file before any is checked.
class TypeFacts
{
public:
    /// Adds the class definitions and `using` aliases of one file.
    void Collect(const std::vector<Token>& code);

    /// Whether `name` (unqualified, without template arguments) names a type that has no default constructor, or
    /// an alias of one. Names are not told apart by namespace: when any type of that name has no default
    /// constructor, the answer is yes.
    bool HasNoDefaultConstructor(std::string_view name) const;

private:
    std::set<std::string, std::less<>> m_NoDefault{};
    std::map<std::string, std::string, std::less<>> m_Aliases{};  // alias -> the type it names
};

/// The violations of the declaration rules. A violation that --fix can repair carries its edits.
std::vector<Violation> CheckDeclarations(std::string_view src, const std::vector<Token>& code,
                                         const std::vector<Token>& comments, const TypeFacts& facts);

}  // namespace convention_check
