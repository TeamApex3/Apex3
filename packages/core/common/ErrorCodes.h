#ifndef APEX3_COMMON_ERRORCODES_H
#define APEX3_COMMON_ERRORCODES_H

#include <string>

namespace apex3 {

struct ErrorCodes {
    static std::string format(const char* code, const std::string& detail);
};

} // namespace apex3

#endif // APEX3_COMMON_ERRORCODES_H
