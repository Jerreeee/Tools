#include "ClassRules.h"

#include "Structure.h"
#include "Tokens.h"
#include "TypeFacts.h"
#include "Violation.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace convention_check
{
namespace
{

// The groups of members. 3.2 orders them in a section of a class; a struct has its data before its functions.
enum class MemberKind
{
    Metadata,  // ECS_NAME, ECS_TRAITS: always first (3.4)
    Type,
    Constant,
    Constructor,  // also the destructor and assignment operators
    Method,
    Data,
    Other,  // friend, static_assert: no place in the order
};

std::string_view Describe(MemberKind kind)
{
    switch (kind)
    {
        case MemberKind::Metadata:
            return "ECS_NAME / ECS_TRAITS";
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

// The place of a group in a section: a class has types, constants, constructors, methods, data members (3.2); a
// struct, a data container (2.3.1), has types, constants, data members, constructors, functions.
int Rank(MemberKind kind, bool isStruct)
{
    switch (kind)
    {
        case MemberKind::Metadata:
            return 0;
        case MemberKind::Type:
            return 1;
        case MemberKind::Constant:
            return 2;
        case MemberKind::Constructor:
            return isStruct ? 4 : 3;
        case MemberKind::Method:
            return isStruct ? 5 : 4;
        case MemberKind::Data:
            return isStruct ? 3 : 5;
        default:
            return 0;
    }
}

class ClassChecker final
{
public:
    ClassChecker(const std::vector<Token>& code, const TypeFacts& facts)
        : m_Code{code}, m_Facts{facts}, m_Cursor{code, code.size()}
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
    void Report(std::size_t idx, std::string message)
    {
        Violation v{};
        v.line = m_Code[idx].line;
        v.message = std::move(message);
        m_Violations.push_back(std::move(v));
    }

    // 4.10: a class that nothing derives from and that has no virtual functions is final.
    void CheckFinal(const TypeBody& type)
    {
        if (m_Code[type.keywordIdx].text != "class" || type.nameIdx == type.open)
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
            Report(type.keywordIdx, "class " + std::string{name} +
                                        " is not a base class (nothing derives from it, no virtual functions): "
                                        "mark it final (CONVENTIONS 4.10)");
    }

    MemberKind Classify(const Member& member, std::string_view className) const
    {
        std::size_t i{member.first};
        if (m_Cursor.Is(i, "template") && m_Cursor.Is(i + 1, "<"))
            i = m_Cursor.SkipAngles(i + 1).value_or(member.last);
        while (m_Cursor.Is(i, "[") && m_Cursor.Is(i + 1, "["))
            i = m_Cursor.SkipBalanced(i).value_or(member.last);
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
                if (m_Cursor.Is(j, "ECS_NAME") || m_Cursor.Is(j, "ECS_TRAITS"))
                    return MemberKind::Metadata;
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

    // 3.2: public first; then the order of Rank in every section.
    void CheckOrder(const TypeBody& type)
    {
        const std::string_view className{type.nameIdx == type.open ? std::string_view{} : m_Code[type.nameIdx].text};
        const bool isStruct{m_Code[type.keywordIdx].text != "class"};
        bool inPublic{isStruct};
        bool nonPublicHasMembers{};
        MemberKind highest{MemberKind::Metadata};
        std::vector<std::string_view> constants{};  // names of the constants so far
        std::size_t scanFrom{type.open + 1};
        for (const Member& member : SplitMembers(m_Code, type.open + 1, type.close))
        {
            for (std::size_t j{scanFrom}; j < member.first; ++j)
            {
                if (!IsLabel(j))
                    continue;
                inPublic = m_Cursor.Is(j, "public");
                highest = MemberKind::Metadata;
                if (inPublic && nonPublicHasMembers)
                    Report(j, "public section after a protected or private one: public comes first (CONVENTIONS 3.2)");
            }
            // Past the member, and past its body: labels inside a nested type belong to that type.
            scanFrom = member.hasBody ? m_Cursor.SkipBalanced(member.last).value_or(type.close) : member.last + 1;
            const MemberKind kind{Classify(member, className)};
            if (kind == MemberKind::Other)
                continue;
            nonPublicHasMembers = nonPublicHasMembers || !inPublic;
            if (kind == MemberKind::Constant || kind == MemberKind::Metadata)
                constants.push_back(ConstantName(member));
            // A type that uses one of the class's constants comes after it (`using Record = R<CHUNK_SIZE>;`).
            if (kind == MemberKind::Type && UsesAny(member, constants))
                continue;
            if (Rank(kind, isStruct) < Rank(highest, isStruct))
                Report(member.first,
                       std::string{Describe(kind)} + " after a " + std::string{Describe(highest)} +
                           (isStruct ? ": a struct has ECS_NAME / ECS_TRAITS, types, constants, data members, "
                                       "constructors, functions (CONVENTIONS 3.2)"
                                     : ": in a section of a class, types, constants, constructors, methods, data "
                                       "members (CONVENTIONS 3.2)"));
            else
                highest = kind;
        }
    }

    const std::vector<Token>& m_Code;
    const TypeFacts& m_Facts;
    Cursor m_Cursor;
    std::vector<Violation> m_Violations{};
};

}  // namespace

std::vector<Violation> CheckClasses(const std::vector<Token>& code, const TypeFacts& facts)
{
    return ClassChecker{code, facts}.Run();
}

}  // namespace convention_check
