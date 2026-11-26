#ifndef APEX3_COMMON_MAIL_H
#define APEX3_COMMON_MAIL_H

#include "config/Config.h"

#include <string>

namespace apex3 {
namespace mail {

struct Message {
    std::string to;
    std::string subject;
    std::string body;
    std::string from;
};

struct Result {
    bool ok = false;
    std::string error;
};

// Uses the configured SMTP relay when `host` is set; otherwise appends a
// readable RFC-822-ish message to `file` when configured (dev spool).
Result sendMessage(const MailSettings& settings, const Message& message);

} // namespace mail
} // namespace apex3

#endif
