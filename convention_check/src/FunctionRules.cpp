#include "FunctionRules.h"

#include "Config.h"
#include "Patterns.h"
#include "Structure.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <algorithm>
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
    FunctionChecker(const std::vector<Token>& code, const TypeFacts& facts, const Rules& rules)
        : m_Code{code}, m_Facts{facts}, m_Rules{rules}, m_Cursor{code, code.size()}, m_Types{FindTypeBodies(code)}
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
    void Report(std::string_view rule, std::size_t idx, std::string message)
    {
        if (!m_Rules.On(rule))
            return;
        Violation v{};
        v.line = m_Code[idx].line;
        v.rule = rule;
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

    // The type names (patterns) a Try function may return besides a pointer: `maybe-types`, by default
    // std::optional and the smart pointers.
    std::vector<std::string> MaybeTypes() const
    {
        std::vector<std::string> types{m_Rules.List("functions.try", "maybe-types")};
        if (types.empty())
            types = {"optional", "unique_ptr", "shared_ptr"};
        return types;
    }

    bool IsMaybeType(std::string_view name) const
    {
        const std::vector<std::string> types{MaybeTypes()};
        return std::any_of(types.begin(), types.end(),
                           [&](const std::string& pattern) { return MatchesGlob(pattern, name); });
    }

    // The return type is a pointer or one of the maybe types (a template's name before its `<`, or a plain type
    // name): a lookup can return nothing.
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
            return open > 0 && IsMaybeType(m_Code[open - 1].text);
        }
        if (m_Cursor.Is(prev, "auto"))
            return TrailingReturnMaybeNothing(idx);
        return IsMaybeType(m_Code[prev].text);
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
        return m_Cursor.Is(j - 1, "*") || m_Cursor.Is(j - 1, ">") || IsMaybeType(m_Code[j - 1].text);
    }

    // Whether `name` is `prefix` followed by a capital letter (TryFind with prefix Try).
    static bool HasPrefix(std::string_view name, std::string_view prefix)
    {
        return !prefix.empty() && name.size() > prefix.size() && name.starts_with(prefix) &&
               name[prefix.size()] >= 'A' && name[prefix.size()] <= 'Z';
    }

    // A Try name promises a result that can be nothing; a Get prefix is only for a name that equals a type.
    void CheckName(std::size_t idx)
    {
        const std::string_view name{m_Code[idx].text};
        const std::string tryPrefix{m_Rules.On("functions.try") ? m_Rules.Text("functions.try", "prefix", "Try")
                                                                : std::string{}};
        const std::string getPrefix{m_Rules.On("functions.get") ? m_Rules.Text("functions.get", "prefix", "Get")
                                                                : std::string{}};
        const bool isTry{HasPrefix(name, tryPrefix)};
        const bool isGet{HasPrefix(name, getPrefix)};
        if ((!isTry && !isGet) || !IsDeclaration(idx))
            return;
        if (isTry && !ReturnsMaybeNothing(idx))
        {
            std::string types{};
            for (const std::string& type : MaybeTypes())
                types += ", " + type;
            Report("functions.try", idx,
                   std::string{name} + ": a " + tryPrefix +
                       " name is a lookup that can find nothing, so it returns a pointer" + types +
                       "; an action that can fail keeps its verb");
        }
        const std::string_view rest{isGet ? name.substr(getPrefix.size()) : std::string_view{}};
        if (isGet && !m_Facts.IsTypeName(rest))
            Report("functions.get", idx,
                   std::string{name} + ": accessors have no " + getPrefix + " prefix unless the name equals a type (" +
                       std::string{rest} + " is none): write " + std::string{rest} + "()");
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

    // noexcept only on the `allowed` functions: the kinds move-constructor, move-assignment, destructor and hash (the
    // call operator of a type named hash), and plain function names (swap); by default the moves, swap and hash.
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
        const bool moveAssign{text == "=" && name > 0 && m_Cursor.Is(name - 1, "operator") && rvalueParam};
        const bool destructor{m_Cursor.IsName(name) && name > 0 && m_Cursor.Is(name - 1, "~")};
        const bool constructor{!destructor && m_Cursor.IsName(name) &&
                               (text == EnclosingType(name) ||
                                (name >= 2 && m_Cursor.Is(name - 1, "::") && m_Code[name - 2].text == text))};
        const bool moveConstructor{constructor && rvalueParam};
        const bool hashCall{text == ")" && name > 0 && m_Cursor.Is(name - 1, "(") && name > 1 &&
                            m_Cursor.Is(name - 2, "operator") && EnclosingType(name) == "hash"};
        std::vector<std::string> allowed{m_Rules.List("functions.noexcept", "allowed")};
        if (allowed.empty())
            allowed = {"move-constructor", "move-assignment", "swap", "hash"};
        std::string list{};
        for (const std::string& entry : allowed)
        {
            const bool ok{(entry == "move-constructor" && moveConstructor) ||
                          (entry == "move-assignment" && moveAssign) || (entry == "destructor" && destructor) ||
                          (entry == "hash" && hashCall) || (!destructor && m_Cursor.IsName(name) && entry == text)};
            if (ok)
                return;
            list += (list.empty() ? "" : ", ") + entry;
        }
        Report("functions.noexcept", idx, "noexcept only where it has an effect: " + list);
    }

    const std::vector<Token>& m_Code;
    const TypeFacts& m_Facts;
    const Rules& m_Rules;
    Cursor m_Cursor;
    std::vector<TypeBody> m_Types{};
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckFunctions(const std::vector<Token>& code, const TypeFacts& facts, const Rules& rules)
{
    return FunctionChecker{code, facts, rules}.Run();
}

}  // namespace convention_check
