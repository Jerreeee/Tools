#pragma once
// What the rules know about the project's types, collected from every file before any is checked. Names are
// unqualified and without template arguments, and not told apart by namespace.
#include "Tokens.h"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

class TypeFacts final
{
public:
    /// Adds the class, struct, union and enum definitions and the `using` aliases of one file.
    void Collect(const std::vector<Token>& code);

    /// Whether `name` names a type that has no default constructor, or an alias of one. When any type of that
    /// name has no default constructor, the answer is yes.
    bool HasNoDefaultConstructor(std::string_view name) const;

    /// Whether `name` is a type, enum or alias defined in the project.
    bool IsTypeName(std::string_view name) const { return m_TypeNames.contains(name); }

    /// Whether some class or struct in the project derives from `name`.
    bool IsBaseClass(std::string_view name) const { return m_Bases.contains(name); }

private:
    std::set<std::string, std::less<>> m_NoDefault{};
    std::map<std::string, std::string, std::less<>> m_Aliases{};  // alias -> the type it names
    std::set<std::string, std::less<>> m_TypeNames{};
    std::set<std::string, std::less<>> m_Bases{};
};

}  // namespace convention_check
