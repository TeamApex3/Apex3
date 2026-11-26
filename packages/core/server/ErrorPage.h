#ifndef APEX3_SERVER_ERRORPAGE_H
#define APEX3_SERVER_ERRORPAGE_H

#include <cstddef>
#include <string>
#include <vector>

namespace apex3 {
namespace server {

std::string htmlEscape(const std::string& value);

struct InfoRow {
    std::string key;
    std::string value;
};

std::vector<InfoRow> collectInfoRows(const std::string& engine, bool hasRequest,
                                     const std::string& method,
                                     const std::string& path,
                                     long long errorCount);

std::string renderInfoPage(const std::vector<InfoRow>& rows);

struct ErrorPageInput {
    int status = 500;
    std::string kind;
    std::string message;
    std::string file;
    int line = 0;
    int column = 0;
    std::string lineText;
    std::string engine;
    std::string request;
    std::size_t errorCount = 1;
    bool autoRefresh = false;
};

std::string renderErrorPage(const ErrorPageInput& in);

} // namespace server
} // namespace apex3

#endif // APEX3_SERVER_ERRORPAGE_H
