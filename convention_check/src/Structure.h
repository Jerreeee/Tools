#pragma once
// The structure of C++ code as far as the rules need it, without types: keywords, a bounded token cursor, the
// bodies of classes and namespaces, their members, and where function and lambda bodies start.
#include "Tokens.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

namespace convention_check
{

bool IsWordIn(std::string_view word, std::initializer_list<std::string_view> words);

// Words that start a statement which is never a variable declaration.
bool IsStopWord(std::string_view word);

bool IsSpecifierWord(std::string_view word);

bool IsBuiltinWord(std::string_view word);

// Standard aliases of arithmetic types: {} and {0} mean the same for them.
bool IsStdScalar(std::string_view word);

bool IsKeyword(std::string_view word);

bool IsZeroLiteral(std::string_view text);

class Cursor final
{
public:
    Cursor(const std::vector<Token>& code, std::size_t end) : m_Code{code}, m_End{std::min(end, code.size())} {}

    bool Is(std::size_t idx, std::string_view text) const;

    bool IsIdent(std::size_t idx) const { return idx < m_End && m_Code[idx].kind == TokenKind::Identifier; }

    bool IsName(std::size_t idx) const { return IsIdent(idx) && !IsKeyword(m_Code[idx].text); }

    std::string_view Text(std::size_t idx) const { return idx < m_End ? m_Code[idx].text : std::string_view{}; }

    // At an opening bracket: the index after its matching closer, or nothing when it is not closed before the end.
    std::optional<std::size_t> SkipBalanced(std::size_t idx) const;

    // At a `<`: the index after its matching `>`, or nothing when there is none before a `;` or the end.
    std::optional<std::size_t> SkipAngles(std::size_t idx) const;

private:
    const std::vector<Token>& m_Code;
    std::size_t m_End{};
};

struct TypeBody
{
    std::size_t nameIdx{};  // == open when the type has no name
    std::size_t open{};
    std::size_t close{};
    std::size_t keywordIdx{};  // class, struct or union (namespaces: unused)
};

// One member of a type body: a declaration up to its `;`, or a function, constructor or nested type with a body.
struct Member
{
    std::size_t first{};
    std::size_t last{};  // the `;`, or the `{` of the body
    bool hasBody{};
};

// The class, struct and union definitions of a file (enums have no members to check).
std::vector<TypeBody> FindTypeBodies(const std::vector<Token>& code);

// The bodies of `namespace name {`, `namespace a::b {`, `inline namespace` and anonymous namespaces.
std::vector<TypeBody> FindNamespaceBodies(const std::vector<Token>& code);

// The members of the tokens [first, end): a type body, a namespace body or the file.
std::vector<Member> SplitMembers(const std::vector<Token>& code, std::size_t first, std::size_t end);

// Whether the `{` at `idx` opens the body of a function or lambda (or a block of one): after `)`, after a lambda's
// `]`, after a constructor's initialiser list, after a trailing specifier or a trailing return type.
bool IsCodeBody(const std::vector<Token>& code, std::size_t idx);

// The first token of the qualified name that ends at `idx` (`World::TryGet`, `Query<Ts...>::Each`).
std::size_t QualifiedStart(const std::vector<Token>& code, std::size_t idx);

// Whether the name at `idx` (followed by `(`) is a function declared there with a return type: walking back over
// the return type (names, `::`, template arguments, `*`, `&`, specifiers) reaches the start of a statement. In a
// call something else comes first: `.`, `->`, `(`, `=`, an operator, or a keyword such as return.
bool IsFunctionDeclaration(const std::vector<Token>& code, std::size_t idx);

}  // namespace convention_check
