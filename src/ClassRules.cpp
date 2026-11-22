#include "ClassRules.h"

#include "Config.h"
#include "Structure.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

// The groups of members, in the names of classes.member-order.
enum class MemberKind
{
    First,  // a constant named in `first`: always leads
    Type,
    Constant,
    Constructor,  // also the destructor and assignment operators
    Method,
    Data,
    Other,  // friend, static_assert: no place in the order
};

constexpr std::pair<std::string_view, MemberKind> GROUPS[]{{"types", MemberKind::Type},
                                                           {"constants", MemberKind::Constant},
                                                           {"constructors", MemberKind::Constructor},
                                                           {"methods", MemberKind::Method},
                                                           {"data", MemberKind::Data}};

std::string_view Describe(MemberKind kind)
{
    switch (kind)
    {
        case MemberKind::Type:
            return "type";
        case MemberKind::Constant:
            return "constant";
        case MemberKind::Constructor:
            return "constructor";
        case MemberKind::Method:
            return "method";
        case MemberKind::Data:
            return "data member";
        default:
            return "member";
    }
}

class ClassChecker final
{
public:
    ClassChecker(const std::vector<Token>& code, const TypeFacts& facts, const Rules& rules)
        : m_Code{code},
          m_Facts{facts},
          m_Rules{rules},
          m_Cursor{code, code.size()},
          m_First{rules.List("classes.member-order", "first")},
          m_ClassOrder{rules.List("classes.member-order", "class")},
          m_StructOrder{rules.List("classes.member-order", "struct")}
    {}

    std::vector<Violation> Run()
    {
        for (const TypeBody& type : FindTypeBodies(m_Code))
        {
            if (m_Code[type.keywordIdx].text == "union")
                continue;
            CheckFinal(type);
            CheckOrder(type);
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

    // A type that nothing derives from and that has no virtual functions is final, for the `keywords` (by default
    // class).
    void CheckFinal(const TypeBody& type)
    {
        std::vector<std::string> keywords{m_Rules.List("classes.final", "keywords")};
        if (keywords.empty())
            keywords = {"class"};
        const std::string_view keyword{m_Code[type.keywordIdx].text};
        if (std::find(keywords.begin(), keywords.end(), keyword) == keywords.end() || type.nameIdx == type.open)
            return;
        for (std::size_t j{type.nameIdx}; j < type.open; ++j)
            if (m_Cursor.Is(j, "final"))
                return;
        int depth{};
        for (std::size_t j{type.open + 1}; j < type.close; ++j)
        {
            if (m_Cursor.Is(j, "{"))
                ++depth;
            else if (m_Cursor.Is(j, "}"))
                --depth;
            else if (depth == 0 && m_Cursor.Is(j, "virtual"))
                return;  // designed as a base class
        }
        const std::string_view name{m_Code[type.nameIdx].text};
        if (!m_Facts.IsBaseClass(name))
            Report("classes.final", type.keywordIdx,
                   std::string{keyword} + " " + std::string{name} +
                       " is not a base class (nothing derives from it, no virtual functions): mark it final");
    }

    // The place of a group in a section: 0 for `first`, then its position in the configured order.
    int Rank(MemberKind kind, bool isStruct) const
    {
        if (kind == MemberKind::First)
            return 0;
        const std::vector<std::string>& order{isStruct ? m_StructOrder : m_ClassOrder};
        for (std::size_t i{}; i < order.size(); ++i)
            for (const auto& [name, group] : GROUPS)
                if (order[i] == name && group == kind)
                    return int(i) + 1;
        return 0;
    }

    std::string DescribeFirst() const
    {
        std::string out{};
        for (const std::string& name : m_First)
            out += (out.empty() ? "" : " / ") + name;
        return out;
    }

    // "a struct has ECS_NAME / ECS_TRAITS, types, constants, data members, constructors, methods"
    std::string DescribeOrder(bool isStruct) const
    {
        std::string out{m_First.empty() ? "" : DescribeFirst() + ", "};
        const std::vector<std::string>& order{isStruct ? m_StructOrder : m_ClassOrder};
        for (std::size_t i{}; i < order.size(); ++i)
            out += (i == 0 ? "" : ", ") + (order[i] == "data" ? std::string{"data members"} : order[i]);
        return (isStruct ? "a struct has " : "in a section of a class, ") + out;
    }

    // The first token of a member's declaration, past `template <...>` and attributes.
    std::size_t DeclarationStart(const Member& member) const
    {
        std::size_t i{member.first};
        if (m_Cursor.Is(i, "template") && m_Cursor.Is(i + 1, "<"))
            i = m_Cursor.SkipAngles(i + 1).value_or(member.last);
        while (m_Cursor.Is(i, "[") && m_Cursor.Is(i + 1, "["))
            i = m_Cursor.SkipBalanced(i).value_or(member.last);
        return i;
    }

    // A friend declaration that grants another class or function access: not a hidden friend, which the type
    // defines itself (`friend bool operator==(A, A) = default;`, `friend Vec2 operator+(Vec2 a, Vec2 b) { ... }`).
    bool IsAccessFriend(const Member& member) const
    {
        if (!m_Cursor.Is(DeclarationStart(member), "friend") || member.hasBody)
            return false;
        const bool isDefinition{member.last >= 2 && m_Cursor.Is(member.last - 2, "=") &&
                                (m_Cursor.Is(member.last - 1, "default") || m_Cursor.Is(member.last - 1, "delete"))};
        return !isDefinition;
    }

    MemberKind Classify(const Member& member, std::string_view className) const
    {
        std::size_t i{DeclarationStart(member)};
        if (m_Cursor.Is(i, "friend") || m_Cursor.Is(i, "static_assert"))
            return MemberKind::Other;
        if (m_Cursor.Is(i, "class") || m_Cursor.Is(i, "struct") || m_Cursor.Is(i, "union") || m_Cursor.Is(i, "enum") ||
            m_Cursor.Is(i, "typedef"))
            return MemberKind::Type;
        if (m_Cursor.Is(i, "using"))
            return m_Cursor.Is(i + 2, "=") ? MemberKind::Type : MemberKind::Constructor;  // using Base::Base;
        bool isStatic{};
        bool isConst{};
        for (; m_Cursor.IsIdent(i) && IsSpecifierWord(m_Code[i].text); ++i)
        {
            isStatic = isStatic || m_Cursor.Is(i, "static");
            isConst = isConst || m_Cursor.Is(i, "const") || m_Cursor.Is(i, "constexpr");
        }
        while (m_Cursor.Is(i, "explicit") || m_Cursor.Is(i, "virtual") || m_Cursor.Is(i, "consteval"))
            ++i;
        if (m_Cursor.Is(i, "~") || (m_Cursor.Is(i, className) && m_Cursor.Is(i + 1, "(")))
            return MemberKind::Constructor;
        // A function has a `(` at the top level before any initialiser; angle brackets hide the `(` of
        // std::function<void(int)>.
        int angles{};
        for (std::size_t j{i}; j <= member.last; ++j)
        {
            if (m_Cursor.Is(j, "operator"))  // operator=, operator==, ...: a function whose name contains `=`
                return m_Cursor.Is(j + 1, "=") && m_Cursor.Is(j + 2, "(") ? MemberKind::Constructor
                                                                          : MemberKind::Method;
            if (m_Cursor.Is(j, "<"))
                ++angles;
            else if (m_Cursor.Is(j, ">"))
                --angles;
            else if (angles == 0 && (m_Cursor.Is(j, "{") || m_Cursor.Is(j, "=") || m_Cursor.Is(j, ";")))
                break;
            else if (angles == 0 && m_Cursor.Is(j, "("))  // `void (*emit)(...)` is a data member: a pointer
                return m_Cursor.Is(j + 1, "*") || m_Cursor.Is(j + 1, "&") ? MemberKind::Data : MemberKind::Method;
        }
        if (isStatic && isConst)
        {
            for (std::size_t j{i}; j <= member.last; ++j)
                if (m_Cursor.IsIdent(j) && std::find(m_First.begin(), m_First.end(), m_Code[j].text) != m_First.end())
                    return MemberKind::First;
            return MemberKind::Constant;
        }
        return MemberKind::Data;
    }

    // The name a constant member declares: the last name before its initialiser.
    std::string_view ConstantName(const Member& member) const
    {
        std::string_view name{};
        for (std::size_t j{member.first}; j <= member.last; ++j)
        {
            if (m_Cursor.Is(j, "{") || m_Cursor.Is(j, "=") || m_Cursor.Is(j, "["))
                break;
            if (m_Cursor.IsName(j))
                name = m_Code[j].text;
        }
        return name;
    }

    bool UsesAny(const Member& member, const std::vector<std::string_view>& names) const
    {
        for (std::size_t j{member.first}; j <= member.last; ++j)
            for (const std::string_view name : names)
                if (m_Cursor.IsIdent(j) && m_Code[j].text == name)
                    return true;
        return false;
    }

    bool IsLabel(std::size_t idx) const
    {
        return (m_Cursor.Is(idx, "public") || m_Cursor.Is(idx, "protected") || m_Cursor.Is(idx, "private")) &&
               m_Cursor.Is(idx + 1, ":");
    }

    // Friends that grant access first, in a private section (classes.friends-first); then public first
    // (classes.public-first); then the configured order in every section (classes.member-order).
    void CheckOrder(const TypeBody& type)
    {
        const std::string_view className{type.nameIdx == type.open ? std::string_view{} : m_Code[type.nameIdx].text};
        const bool isStruct{m_Code[type.keywordIdx].text != "class"};
        bool inPublic{isStruct};
        bool inPrivate{!isStruct};
        bool hasOtherMembers{};  // a member before which no friend that grants access may come
        bool nonPublicHasMembers{};
        MemberKind highest{MemberKind::First};
        std::vector<std::string_view> constants{};  // names of the constants so far
        std::size_t scanFrom{type.open + 1};
        for (const Member& member : SplitMembers(m_Code, type.open + 1, type.close))
        {
            for (std::size_t j{scanFrom}; j < member.first; ++j)
            {
                if (!IsLabel(j))
                    continue;
                inPublic = m_Cursor.Is(j, "public");
                inPrivate = m_Cursor.Is(j, "private");
                highest = MemberKind::First;
                if (inPublic && nonPublicHasMembers)
                    Report("classes.public-first", j,
                           "public section after a protected or private one: public comes "
                           "first");
            }
            // Past the member, and past its body: labels inside a nested type belong to that type.
            scanFrom = member.hasBody ? m_Cursor.SkipBalanced(member.last).value_or(type.close) : member.last + 1;
            if (IsAccessFriend(member))
            {
                if (hasOtherMembers)
                    Report("classes.friends-first", member.first,
                           "friend declaration after other members: the friends that grant access open the type, in "
                           "a private section of their own");
                else if (!inPrivate)
                    Report("classes.friends-first", member.first,
                           "friend declaration outside a private section: the friends that grant access open the "
                           "type, in a private section of their own");
                continue;
            }
            hasOtherMembers = true;
            const MemberKind kind{Classify(member, className)};
            if (kind == MemberKind::Other)
                continue;
            nonPublicHasMembers = nonPublicHasMembers || !inPublic;
            if (kind == MemberKind::Constant || kind == MemberKind::First)
                constants.push_back(ConstantName(member));
            // A type that uses one of the class's constants comes after it (`using Record = R<CHUNK_SIZE>;`).
            if (kind == MemberKind::Type && UsesAny(member, constants))
                continue;
            if (Rank(kind, isStruct) < Rank(highest, isStruct))
                Report("classes.member-order", member.first,
                       std::string{kind == MemberKind::First ? DescribeFirst() : Describe(kind)} + " after a " +
                           std::string{highest == MemberKind::First ? DescribeFirst() : Describe(highest)} + ": " +
                           DescribeOrder(isStruct));
            else
                highest = kind;
        }
    }

    const std::vector<Token>& m_Code;
    const TypeFacts& m_Facts;
    const Rules& m_Rules;
    Cursor m_Cursor;
    std::vector<std::string> m_First{};
    std::vector<std::string> m_ClassOrder{};
    std::vector<std::string> m_StructOrder{};
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckClasses(const std::vector<Token>& code, const TypeFacts& facts, const Rules& rules)
{
    return ClassChecker{code, facts, rules}.Run();
}

}  // namespace convention_check
