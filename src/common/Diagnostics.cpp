#include "common/Diagnostics.h"

#include <ostream>
#include <sstream>

namespace apex3 {

const char* severityName(Severity severity) {
    switch (severity) {
        case Severity::Note:    return "note";
        case Severity::Warning: return "warning";
        case Severity::Error:   return "error";
    }
    return "error";
}

void Diagnostics::report(Severity severity, const Source& source,
                         const Span& span, const std::string& message) {
    ReportedDiagnostic d;
    d.severity = severity;
    d.path = source.path();
    d.position = source.positionAt(span.start);
    d.lineText = source.lineText(d.position.line);
    d.message = message;
    items_.push_back(d);
    if (severity == Severity::Error) errorCount_ += 1;
}

void Diagnostics::print(std::ostream& out) const {
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const ReportedDiagnostic& d = items_[i];
        std::ostringstream gnum;
        gnum << d.position.line;

        out << severityName(d.severity) << ": " << d.message << "\n";
        out << " --> " << d.path << ":" << d.position.line << ":"
            << d.position.column << "\n";
        out << std::string(gnum.str().size() + 1, ' ') << "|\n";
        out << " " << gnum.str() << " | " << d.lineText << "\n";
        int caretPad = d.position.column - 1;
        if (caretPad < 0) caretPad = 0;
        out << std::string(gnum.str().size() + 1, ' ') << "| "
            << std::string(static_cast<std::size_t>(caretPad), ' ') << "^\n";
    }
}

void Diagnostics::clear() {
    items_.clear();
    errorCount_ = 0;
}

} // namespace apex3
