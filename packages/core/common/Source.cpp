#include "common/Source.h"

#include <algorithm>

namespace apex3 {

Source::Source(std::string path, std::string text)
    : path_(std::move(path)), text_(std::move(text)) {
    computeLineStarts();
}

void Source::computeLineStarts() {
    lineStarts_.clear();
    lineStarts_.push_back(0);
    for (std::size_t i = 0; i < text_.size(); ++i) {
        if (text_[i] == '\n') {
            lineStarts_.push_back(static_cast<int>(i) + 1);
        }
    }
}

Position Source::positionAt(int offset) const {
    Position p;
    if (offset < 0) offset = 0;
    if (offset > static_cast<int>(text_.size())) {
        offset = static_cast<int>(text_.size());
    }
    p.offset = offset;

    // Binary search for the last line start <= offset.
    std::vector<int>::const_iterator it =
        std::upper_bound(lineStarts_.begin(), lineStarts_.end(), offset);
    std::size_t index = static_cast<std::size_t>(it - lineStarts_.begin());
    if (index > 0) index -= 1;

    p.line = static_cast<int>(index) + 1;
    p.column = offset - lineStarts_[index] + 1;
    return p;
}

std::string Source::lineText(int line) const {
    if (line < 1 || line > lineCount()) return std::string();
    int start = lineStarts_[static_cast<std::size_t>(line - 1)];
    int end;
    if (line < lineCount()) {
        end = lineStarts_[static_cast<std::size_t>(line)];
        // Trim the preceding '\n' and an optional '\r'.
        if (end > start && text_[static_cast<std::size_t>(end - 1)] == '\n') end -= 1;
        if (end > start && text_[static_cast<std::size_t>(end - 1)] == '\r') end -= 1;
    } else {
        end = static_cast<int>(text_.size());
    }
    if (end < start) end = start;
    return text_.substr(static_cast<std::size_t>(start),
                        static_cast<std::size_t>(end - start));
}

} // namespace apex3
