#include "common/ErrorCodes.h"

namespace apex3 {

std::string ErrorCodes::format(const char* code, const std::string& detail) {
    return std::string("[") + code + "] " + detail;
}

} // namespace apex3
