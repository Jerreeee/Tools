#include "Edits.h"

#include "Tokens.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

std::size_t LineStart(std::string_view src, std::size_t offset)
{
    const std::size_t newline{src.rfind('\n', offset == 0 ? 0 : offset - 1)};
    return offset == 0 || newline == std::string_view::npos ? 0 : newline + 1;
}

std::size_t LineEnd(std::string_view src, std::size_t offset)
{
    const std::size_t newline{src.find('\n', offset)};
    return newline == std::string_view::npos ? src.size() : newline;
}

std::string IndentOf(std::string_view src, std::size_t offset)
{
    const std::size_t start{LineStart(src, offset)};
    std::size_t end{start};
    while (end < src.size() && IsSpace(src[end]))
        ++end;
    return std::string{src.substr(start, end - start)};
}

bool IsBlank(std::string_view text) { return std::all_of(text.begin(), text.end(), IsSpace); }

std::string ApplyEdits(std::string_view src, std::vector<Edit> edits)
{
    std::stable_sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b)
                     { return a.offset != b.offset ? a.offset < b.offset : a.order < b.order; });
    std::string out{};
    std::size_t pos{};
    for (const Edit& e : edits)
    {
        if (e.offset < pos)
            continue;  // overlaps an earlier edit; the next pass picks it up again
        out.append(src.substr(pos, e.offset - pos));
        out.append(e.text);
        pos = e.offset + e.length;
    }
    out.append(src.substr(pos));
    return out;
}

}  // namespace convention_check
