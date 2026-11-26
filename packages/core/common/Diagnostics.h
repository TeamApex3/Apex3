#ifndef APEX3_COMMON_DIAGNOSTICS_H
#define APEX3_COMMON_DIAGNOSTICS_H

#include <iosfwd>
#include <string>
#include <vector>

#include "common/Source.h"

namespace apex3 {

enum class Severity { Note, Warning, Error };

const char* severityName(Severity severity);

struct ReportedDiagnostic {
    Severity severity = Severity::Error;
    std::string path;
    Position position;
    std::string lineText;
    std::string message;
};

// Collects diagnostics with source locations. Used by the live runtime to
// report problems without ever terminating the host process.
class Diagnostics {
public:
    void report(Severity severity, const Source& source, const Span& span,
                const std::string& message);

    void report(const Source& source, const Span& span, const std::string& message) {
        report(Severity::Error, source, span, message);
    }

    void print(std::ostream& out) const;

    bool hasErrors() const { return errorCount_ > 0; }
    std::size_t errorCount() const { return errorCount_; }
    std::size_t count() const { return items_.size(); }
    const std::vector<ReportedDiagnostic>& items() const { return items_; }
    void clear();

private:
    std::vector<ReportedDiagnostic> items_;
    std::size_t errorCount_ = 0;
};

} // namespace apex3

#endif // APEX3_COMMON_DIAGNOSTICS_H
