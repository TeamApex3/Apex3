#include "common/Mail.h"

#include "common/Fs.h"
#include "net/NetSocket.h"

#include <ctime>
#include <sstream>

namespace apex3 {
namespace mail {

namespace {

std::string replyLine(net::Handle socket, std::string& buffer) {
    for (;;) {
        std::size_t newline = buffer.find('\n');
        if (newline != std::string::npos) {
            std::string line = buffer.substr(0, newline);
            buffer.erase(0, newline + 1);
            if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
            if (line.size() >= 4 && line[3] == '-') continue; // multiline reply
            return line;
        }
        char chunk[1024];
        net::setReceiveTimeout(socket, 5000);
        int got = net::receive(socket, chunk, sizeof(chunk));
        if (got <= 0) return std::string();
        buffer.append(chunk, static_cast<std::size_t>(got));
    }
}

bool expectCode(const std::string& line, int code) {
    if (line.size() < 3) return false;
    return line[0] == static_cast<char>('0' + code / 100) &&
           line[1] == static_cast<char>('0' + (code / 10) % 10) &&
           line[2] == static_cast<char>('0' + code % 10);
}

bool smtpCommand(net::Handle socket, const std::string& command, int expected,
                 std::string& buffer, std::string& error) {
    if (!net::sendAll(socket, command.data(), command.size())) {
        error = "mail: connection lost while sending command";
        return false;
    }
    std::string line = replyLine(socket, buffer);
    if (!expectCode(line, expected)) {
        error = "mail: unexpected SMTP reply: " + line;
        return false;
    }
    return true;
}

} // namespace

Result sendMessage(const MailSettings& settings, const Message& message) {
    Result result;
    if (message.to.empty()) {
        result.error = "mail.send() requires a 'to' address";
        return result;
    }
    if (message.subject.empty()) {
        result.error = "mail.send() requires a 'subject'";
        return result;
    }
    const std::string from = message.from.empty() ? settings.from : message.from;
    if (from.empty()) {
        result.error = "mail.send() requires a 'from' address";
        return result;
    }

    if (settings.host.empty()) {
        if (settings.file.empty()) {
            result.error = "mail.send() is not configured (set <mail host> or <mail file>)";
            return result;
        }
        std::ostringstream out;
        out << "From: " << from << "\nTo: " << message.to
            << "\nSubject: " << message.subject << "\n\n" << message.body << "\n";
        if (!fs::appendFileBytes(settings.file, out.str())) {
            result.error = "mail.send() could not write the spool file";
            return result;
        }
        result.ok = true;
        return result;
    }

    std::string error;
    net::Handle socket = net::connectTcp(settings.host, settings.port, error);
    if (socket == net::kInvalid) {
        result.error = "mail.send() could not connect: " + error;
        return result;
    }

    std::string buffer;
    std::string line = replyLine(socket, buffer);
    if (!expectCode(line, 220)) {
        result.error = "mail.send() got no SMTP greeting";
        net::closeHandle(socket);
        return result;
    }

    bool ok = smtpCommand(socket, "EHLO apex3.local\r\n", 250, buffer, error) &&
              smtpCommand(socket, "MAIL FROM:<" + from + ">\r\n", 250, buffer, error) &&
              smtpCommand(socket, "RCPT TO:<" + message.to + ">\r\n", 250, buffer, error) &&
              smtpCommand(socket, "DATA\r\n", 354, buffer, error);
    if (ok) {
        std::string data = "From: " + from + "\r\nTo: " + message.to +
                           "\r\nSubject: " + message.subject + "\r\n\r\n" +
                           message.body + "\r\n.\r\n";
        ok = smtpCommand(socket, data, 250, buffer, error);
    }
    if (ok) smtpCommand(socket, "QUIT\r\n", 221, buffer, error);
    net::closeHandle(socket);

    result.ok = ok;
    if (!ok) result.error = error.empty() ? "mail.send() failed" : error;
    return result;
}

} // namespace mail
} // namespace apex3
