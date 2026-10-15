#include "template/TemplateScanner.h"

#include <cctype>

namespace apex3 {

namespace {

bool isSpaceChar(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

} // namespace

bool TemplateScanner::matchCI(std::size_t pos, const char* literal) const {
    const std::string& text = source_.text();
    std::size_t i = 0;
    while (literal[i] != '\0') {
        if (pos + i >= text.size()) return false;
        char a = text[pos + i];
        char b = literal[i];
        if (std::tolower(static_cast<unsigned char>(a)) !=
            std::tolower(static_cast<unsigned char>(b))) {
            return false;
        }
        ++i;
    }
    return true;
}

std::size_t TemplateScanner::findCI(std::size_t from, const char* literal) const {
    std::size_t len = 0;
    while (literal[len] != '\0') ++len;
    const std::string& text = source_.text();
    if (len == 0 || text.size() < len) return std::string::npos;
    for (std::size_t i = from; i + len <= text.size(); ++i) {
        if (matchCI(i, literal)) return i;
    }
    return std::string::npos;
}

void TemplateScanner::flushText(std::vector<TemplateSegment>& out,
                                std::size_t start, std::size_t end) {
    if (end <= start) return;
    TemplateSegment segment;
    segment.kind = SegmentKind::Text;
    segment.content = source_.text().substr(start, end - start);
    segment.span = Span(static_cast<int>(start), static_cast<int>(end));
    out.push_back(segment);
}

std::vector<TemplateSegment> TemplateScanner::scan() {
    std::vector<TemplateSegment> segments;
    const std::string& text = source_.text();
    const std::size_t n = text.size();
    std::size_t pos = 0;
    std::size_t textStart = 0;

    while (pos < n) {
        if (text[pos] != '<') {
            ++pos;
            continue;
        }

        if (matchCI(pos, "</apex3")) {
            std::size_t tagEnd = text.find('>', pos);
            if (tagEnd == std::string::npos) tagEnd = n - 1;
            flushText(segments, textStart, pos);
            diagnostics_.report(Severity::Error, source_,
                                Span(static_cast<int>(pos), static_cast<int>(tagEnd) + 1),
                                "unexpected </apex3> without a matching <apex3>");
            pos = tagEnd + 1;
            textStart = pos;
            continue;
        }

        if (matchCI(pos, "<apex3")) {
            sawApex3Block_ = true;
            std::size_t after = pos + 6; // length of "<apex3"

            if (after < n && text[after] == '=') {
                // <apex3= expression >  (short echo)
                flushText(segments, textStart, pos);
                std::size_t contentStart = after + 1;
                std::size_t close = text.find('>', contentStart);
                if (close == std::string::npos) {
                    diagnostics_.report(Severity::Error, source_,
                                        Span(static_cast<int>(pos), static_cast<int>(n)),
                                        "unclosed <apex3= ... > echo tag");
                    pos = n;
                    textStart = n;
                    break;
                }
                TemplateSegment segment;
                segment.kind = SegmentKind::Echo;
                segment.content = text.substr(contentStart, close - contentStart);
                segment.span = Span(static_cast<int>(contentStart), static_cast<int>(close));
                segments.push_back(segment);
                pos = close + 1;
                textStart = pos;
                continue;
            }

            std::size_t gt = after;
            while (gt < n && isSpaceChar(text[gt])) ++gt;
            if (gt < n && text[gt] == '>') {
                flushText(segments, textStart, pos);
                std::size_t contentStart = gt + 1;
                std::size_t closeStart = findCI(contentStart, "</apex3");
                if (closeStart == std::string::npos) {
                    diagnostics_.report(Severity::Error, source_,
                                        Span(static_cast<int>(pos), static_cast<int>(n)),
                                        "unclosed <apex3> code block");
                    TemplateSegment segment;
                    segment.kind = SegmentKind::Code;
                    segment.content = text.substr(contentStart);
                    segment.span = Span(static_cast<int>(contentStart), static_cast<int>(n));
                    segments.push_back(segment);
                    pos = n;
                    textStart = n;
                    break;
                }
                TemplateSegment segment;
                segment.kind = SegmentKind::Code;
                segment.content = text.substr(contentStart, closeStart - contentStart);
                segment.span = Span(static_cast<int>(contentStart), static_cast<int>(closeStart));
                segments.push_back(segment);

                std::size_t closeEnd = text.find('>', closeStart);
                if (closeEnd == std::string::npos) closeEnd = n - 1;
                pos = closeEnd + 1;
                textStart = pos;
                continue;
            }

            // Something like "<apex3foo" - not a real tag; treat as text.
            ++pos;
            continue;
        }

        ++pos;
    }

    flushText(segments, textStart, n);
    return segments;
}

} // namespace apex3
