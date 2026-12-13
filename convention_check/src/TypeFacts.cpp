#include "TypeFacts.h"

#include "Structure.h"
#include "Tokens.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

void TypeFacts::Collect(const std::vector<Token>& code)
{
    const Cursor c{code, code.size()};
    for (const TypeBody& type : FindTypeBodies(code))
    {
        if (type.nameIdx == type.open)
            continue;
        const std::string_view name{code[type.nameIdx].text};
        m_TypeNames.emplace(name);
        // The base classes: the names in `: public A, B<T>` before the body.
        for (std::size_t j{type.nameIdx + 1}; j < type.open; ++j)
        {
            const bool baseName{c.IsName(j) && !c.Is(j, "public") && !c.Is(j, "protected") && !c.Is(j, "private") &&
                                !c.Is(j, "final") && (c.Is(j + 1, "<") || c.Is(j + 1, ",") || c.Is(j + 1, "{"))};
            if (baseName)
                m_Bases.emplace(code[j].text);
            if (c.Is(j, "<"))
                j = c.SkipAngles(j).value_or(type.open) - 1;
        }
        bool hasConstructor{};
        bool hasDefault{};
        for (const Member& member : SplitMembers(code, type.open + 1, type.close))
        {
            std::size_t i{member.first};
            while (c.Is(i, "explicit") || c.Is(i, "constexpr") || c.Is(i, "inline") || c.Is(i, "consteval"))
                ++i;
            if (!c.Is(i, name) || !c.Is(i + 1, "("))
                continue;
            hasConstructor = true;
            const std::size_t close{c.SkipBalanced(i + 1).value_or(code.size()) - 1};
            const bool deleted{c.Is(close + 1, "=") && c.Is(close + 2, "delete")};
            // Default-constructible when every parameter has a default (or there are none).
            bool everyDefaulted{true};
            bool segmentHasDefault{};
            for (std::size_t j{i + 2}; j <= close; ++j)
            {
                if (c.Is(j, "(") || c.Is(j, "[") || c.Is(j, "{"))
                {
                    j = c.SkipBalanced(j).value_or(close) - 1;
                    continue;
                }
                if (c.Is(j, "="))
                    segmentHasDefault = true;
                if (c.Is(j, ",") || j == close)
                {
                    if (!segmentHasDefault && !(j == close && j == i + 2))
                        everyDefaulted = false;
                    segmentHasDefault = false;
                }
            }
            if (everyDefaulted && !deleted)
                hasDefault = true;
        }
        if (hasConstructor && !hasDefault)
            m_NoDefault.emplace(name);
    }

    // enum class Name
    for (std::size_t i{}; i + 2 < code.size(); ++i)
        if (c.Is(i, "enum") && (c.Is(i + 1, "class") || c.Is(i + 1, "struct")) && c.IsName(i + 2))
            m_TypeNames.emplace(code[i + 2].text);

    // using Alias = ns::Type<...>;
    for (std::size_t i{}; i + 3 < code.size(); ++i)
    {
        if (!c.Is(i, "using") || !c.IsName(i + 1) || !c.Is(i + 2, "="))
            continue;
        std::string_view target{};
        for (std::size_t j{i + 3}; j < code.size() && !c.Is(j, ";") && !c.Is(j, "<"); ++j)
            if (c.IsName(j))
                target = code[j].text;
        if (!target.empty())
            m_Aliases.emplace(std::string{code[i + 1].text}, std::string{target});
        m_TypeNames.emplace(code[i + 1].text);
    }
}

bool TypeFacts::HasNoDefaultConstructor(std::string_view name) const
{
    std::string_view current{name};
    for (int hop{}; hop < 8 && !current.empty(); ++hop)
    {
        if (m_NoDefault.contains(current) ||
            IsWordIn(current, {"reference_wrapper", "lock_guard", "scoped_lock", "atomic_ref"}))
            return true;
        const auto alias = m_Aliases.find(current);
        if (alias == m_Aliases.end())
            return false;
        current = alias->second;
    }
    return false;
}

}  // namespace convention_check
