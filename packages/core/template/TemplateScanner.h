#ifndef APEX3_TEMPLATE_TEMPLATE_SCANNER_H
#define APEX3_TEMPLATE_TEMPLATE_SCANNER_H

#include <string>
#include <vector>

#include "common/Diagnostics.h"
#include "common/Source.h"

namespace apex3 {

enum class SegmentKind { Text, Code, Echo };

// A piece of an Apex3 template. `Text` is literal HTML that is forwarded to the
// client. `Code` and `Echo` are server-side only: their raw source must never
// reach the client.
struct TemplateSegment {
    SegmentKind kind = SegmentKind::Text;
    std::string content;
    Span span;
};

// Splits an Apex3 template into literal HTML and server-side code blocks.
//
//   <apex3> ... </apex3>   -> SegmentKind::Code
//   <apex3= expr >        -> SegmentKind::Echo
//
// Structural problems (stray closing tags, unclosed blocks) are reported as
// diagnostics; the scanner never throws.
class TemplateScanner {
public:
    TemplateScanner(const Source& source, Diagnostics& diagnostics)
        : source_(source), diagnostics_(diagnostics) {}

    std::vector<TemplateSegment> scan();
    bool sawApex3Block() const { return sawApex3Block_; }

private:
    void flushText(std::vector<TemplateSegment>& out, std::size_t start, std::size_t end);
    bool matchCI(std::size_t pos, const char* literal) const;
    std::size_t findCI(std::size_t from, const char* literal) const;

    const Source& source_;
    Diagnostics& diagnostics_;
    bool sawApex3Block_ = false;
};

} // namespace apex3

#endif // APEX3_TEMPLATE_TEMPLATE_SCANNER_H
