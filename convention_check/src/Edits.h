#pragma once
// Text edits for --fix, and line helpers.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace convention_check
{

struct Edit
{
    std::size_t offset{};
    std::size_t length{};  // characters removed at offset
    std::string text{};  // inserted at offset
    int order{};  // among edits at the same offset: lower first
};

std::size_t LineStart(std::string_view src, std::size_t offset);
std::size_t LineEnd(std::string_view src, std::size_t offset);  // the offset of the line's '\n' (or the end)
std::string IndentOf(std::string_view src, std::size_t offset);  // the leading whitespace of offset's line
bool IsBlank(std::string_view text);

/// Applies the edits in offset order (then `order`). An edit that overlaps an earlier one is dropped; the fixers
/// run again on a fresh parse to pick it up.
std::string ApplyEdits(std::string_view src, std::vector<Edit> edits);

}  // namespace convention_check
