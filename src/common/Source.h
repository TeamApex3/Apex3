#ifndef APEX3_COMMON_SOURCE_H
#define APEX3_COMMON_SOURCE_H

#include <cstddef>
#include <string>
#include <vector>

namespace apex3 {

struct Position {
    int line = 1;
    int column = 1;
    int offset = 0;
};

struct Span {
    int start = 0;
    int end = 0;

    Span() {}
    Span(int s, int e) : start(s), end(e) {}

    static Span merge(const Span& a, const Span& b) {
        int s = a.start < b.start ? a.start : b.start;
        int e = a.end > b.end ? a.end : b.end;
        return Span(s, e);
    }
};

class Source {
public:
    Source() {}
    Source(std::string path, std::string text);

    const std::string& path() const { return path_; }
    const std::string& text() const { return text_; }
    std::size_t size() const { return text_.size(); }

    Position positionAt(int offset) const;
    std::string lineText(int line) const;
    int lineCount() const { return static_cast<int>(lineStarts_.size()); }

private:
    void computeLineStarts();

    std::string path_;
    std::string text_;
    std::vector<int> lineStarts_;
};

} // namespace apex3

#endif // APEX3_COMMON_SOURCE_H
