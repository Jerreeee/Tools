#include "FunctionRules.h"

#include "Structure.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

class FunctionChecker final
{
public:
    FunctionChecker(const std::vector<Token>& code, const TypeFacts& facts)
        : m_Code{code}, m_Facts{facts}, m_Cursor{code, code.size()}, m_Types{FindTypeBodies(code)}
    {}

    std::vector<Violation> Run()
    {
        for (std::size_t i{}; i + 1 < m_Code.size(); ++i)
        {
            if (m_Cursor.IsName(i) && m_Cursor.Is(i + 1, "("))
                CheckName(i);
            if (m_Cursor.Is(i, "noexcept"))
                CheckNoexcept(i);
        }
        return m_Violations;
    }

private:
    void Report(std::size_t idx, std::string message)
    {
        Violation v{};
        v.line = m_Code[idx].line;
        v.message = std::move(message);
        m_Violations.push_back(std::move(v));
    }

    // The first token of the qualified name that ends at `idx` (`World::TryGet`, `Query<Ts...>::Each`).
    std::size_t QualifiedStart(std::size_t idx) const
    {
        std::size_t start{idx};
        while (start >= 2 && m_Cursor.Is(start - 1, "::"))
        {
            std::size_t before{start - 2};
            if (m_Cursor.Is(before, ">"))
            {
                int depth{};
                for (; before > 0; --before)
                {
                    if (m_Cursor.Is(before, ">"))
                        ++depth;
                    else if (m_Cursor.Is(before, "<") && --depth == 0)
                        break;
                }
                if (before == 0)
                    break;
                --before;
            }
            if (!m_Cursor.IsName(before))
                break;
            start = before;
        }
        return start;
    }

    // Whether the name at `idx` (followed by `(`) is declared there: walking back over the return type (names,
    // `::`, template arguments, `*`, `&`, specifiers) reaches the start of a statement. In a call something else
    // comes first: `.`, `->`, `(`, `=`, an operator, or a keyword such as return.
    bool IsDeclaration(std::size_t idx) const
    {
        const std::size_t start{QualifiedStart(idx)};
        std::size_t j{start};
        bool typeSeen{};
        while (j > 0)
        {
            const std::size_t prev{j - 1};
            if (m_Cursor.Is(prev, ">"))
            {
                int depth{};
                std::size_t open{prev};
                for (; open > 0; --open)
                {
                    if (m_Cursor.Is(open, ">"))
                        ++depth;
                    else if (m_Cursor.Is(open, "<") && --depth == 0)
                        break;
                }
                j = open;
                typeSeen = true;
                continue;
            }
            const bool word{m_Cursor.IsIdent(prev) &&
                            !IsWordIn(m_Code[prev].text, {"return", "co_return", "co_yield", "throw", "else", "case",
                                                          "new", "delete", "sizeof", "alignof", "and", "or", "not"})};
            if (word || m_Cursor.Is(prev, "::") || m_Cursor.Is(prev, "*") || m_Cursor.Is(prev, "&"))
            {
                typeSeen = typeSeen || word;
                j = prev;
                continue;
            }
            break;
        }
        const bool statementStart{j == 0 || m_Cursor.Is(j - 1, ";") || m_Cursor.Is(j - 1, "{") ||
                                  m_Cursor.Is(j - 1, "}") || m_Cursor.Is(j - 1, ":") ||
                                  m_Code[j - 1].kind == TokenKind::Preprocessor};
        return typeSeen && statementStart && j < start;
    }

    // The return type is a pointer, std::optional or a smart pointer, or an Optional... index: a lookup can
    // return nothing.
    bool ReturnsMaybeNothing(std::size_t idx) const
    {
        const std::size_t prev{QualifiedStart(idx) - 1};
        if (m_Cursor.Is(prev, "*"))
            return true;
        if (m_Cursor.Is(prev, ">"))
        {
            int depth{};
            std::size_t open{prev};
            for (; open > 0; --open)
            {
                if (m_Cursor.Is(open, ">"))
                    ++depth;
                else if (m_Cursor.Is(open, "<") && --depth == 0)
                    break;
            }
            const std::string_view type{open > 0 ? m_Code[open - 1].text : std::string_view{}};
            return type == "optional" || type == "unique_ptr" || type == "shared_ptr";
        }
        if (m_Cursor.Is(prev, "auto"))
            return TrailingReturnMaybeNothing(idx);
        return m_Code[prev].text.starts_with("Optional");  // OptionalColumnIdx, OptionalSlot
    }

    // `auto TryX(...) -> T*`: the token before the body or `;`.
    bool TrailingReturnMaybeNothing(std::size_t idx) const
    {
        std::size_t j{m_Cursor.SkipBalanced(idx + 1).value_or(m_Code.size())};
        while (j < m_Code.size() && !m_Cursor.Is(j, "->") && !m_Cursor.Is(j, "{") && !m_Cursor.Is(j, ";"))
            ++j;
        if (!m_Cursor.Is(j, "->"))
            return false;
        while (j < m_Code.size() && !m_Cursor.Is(j, "{") && !m_Cursor.Is(j, ";"))
            ++j;
        return m_Cursor.Is(j - 1, "*") || m_Cursor.Is(j - 1, ">") || m_Code[j - 1].text.starts_with("Optional");
    }

    // 2.2: a Try name promises a result that can be nothing; a Get prefix is only for a name that equals a type.
    void CheckName(std::size_t idx)
    {
        const std::string_view name{m_Code[idx].text};
        const bool isTry{name.size() > 3 && name.starts_with("Try") && name[3] >= 'A' && name[3] <= 'Z'};
        const bool isGet{name.size() > 3 && name.starts_with("Get") && name[3] >= 'A' && name[3] <= 'Z'};
        if ((!isTry && !isGet) || !IsDeclaration(idx))
            return;
        if (isTry && !ReturnsMaybeNothing(idx))
            Report(idx, std::string{name} +
                            ": a Try name is a lookup that can find nothing, so it returns a pointer, std::optional "
                            "or an OptionalXxxIdx; an action that can fail keeps its verb (CONVENTIONS 2.2)");
        if (isGet && !m_Facts.IsTypeName(name.substr(3)))
            Report(idx, std::string{name} + ": accessors have no Get prefix unless the name equals a type (" +
                            std::string{name.substr(3)} + " is none): write " + std::string{name.substr(3)} +
                            "() (CONVENTIONS 2.2)");
    }

    // The name of the type whose body contains `idx`, innermost first, or nothing.
    std::string_view EnclosingType(std::size_t idx) const
    {
        std::string_view name{};
        std::size_t innermost{};
        for (const TypeBody& type : m_Types)
        {
            if (type.open < idx && idx < type.close && type.open >= innermost && type.nameIdx != type.open)
            {
                innermost = type.open;
                name = m_Code[type.nameIdx].text;
            }
        }
        return name;
    }

    // 4.5: noexcept only where it has an effect: move constructors, move assignment, swap, and std::hash.
    void CheckNoexcept(std::size_t idx)
    {
        std::size_t close{idx};
        while (close > 0 &&
               (m_Cursor.Is(close - 1, "const") || m_Cursor.Is(close - 1, "&") || m_Cursor.Is(close - 1, "volatile")))
            --close;
        if (close == 0 || !m_Cursor.Is(close - 1, ")"))
            return;  // the noexcept operator, not a specifier
        close -= 1;
        int depth{};
        std::size_t open{close};
        for (; open > 0; --open)
        {
            if (m_Cursor.Is(open, ")"))
                ++depth;
            else if (m_Cursor.Is(open, "(") && --depth == 0)
                break;
        }
        if (open == 0)
            return;
        bool rvalueParam{};
        for (std::size_t j{open + 1}; j + 1 < close; ++j)
            rvalueParam = rvalueParam || (m_Cursor.Is(j, "&") && m_Cursor.Is(j + 1, "&"));
        const std::size_t name{open - 1};
        const std::string_view text{m_Code[name].text};
        const bool isSwap{text == "swap"};
        const bool moveAssign{text == "=" && name > 0 && m_Cursor.Is(name - 1, "operator") && rvalueParam};
        const bool constructor{m_Cursor.IsName(name) &&
                               (text == EnclosingType(name) ||
                                (name >= 2 && m_Cursor.Is(name - 1, "::") && m_Code[name - 2].text == text))};
        const bool moveConstructor{constructor && rvalueParam};
        const bool hashCall{text == ")" && name > 0 && m_Cursor.Is(name - 1, "(") && name > 1 &&
                            m_Cursor.Is(name - 2, "operator") && EnclosingType(name) == "hash"};
        if (!isSwap && !moveAssign && !moveConstructor && !hashCall)
            Report(idx, "noexcept only where it has an effect: move constructors, move assignment, swap and "
                        "std::hash (CONVENTIONS 4.5)");
    }

    const std::vector<Token>& m_Code;
    const TypeFacts& m_Facts;
    Cursor m_Cursor;
    std::vector<TypeBody> m_Types{};
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckFunctions(const std::vector<Token>& code, const TypeFacts& facts)
{
    return FunctionChecker{code, facts}.Run();
}

}  // namespace convention_check
