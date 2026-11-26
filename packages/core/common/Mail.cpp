#include "common/Mail.h"

#include "common/Fs.h"
#include "net/NetSocket.h"

#include <ctime>
#include <sstream>

#ifdef APEX3_WITH_TLS
#include <openssl/err.h>
#include <openssl/ssl.h>
#endif

namespace apex3 {
namespace mail {

namespace {

// RFC 5322 headers are line oriented. A script-supplied CR/LF (or any other
// control character) could otherwise inject extra recipients or headers.
bool safeHeaderValue(const std::string& value) {
    for (std::size_t i = 0; i < value.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        if (c < 0x20 || c == 0x7F) return false;
    }
    return true;
}

std::string smtpBody(const std::string& body) {
    std::string out;
    bool lineStart = true;
    for (std::size_t i = 0; i < body.size(); ++i) {
        char c = body[i];
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < body.size() && body[i + 1] == '\n') ++i;
            out += "\r\n";
            lineStart = true;
            continue;
        }
        // A line starting with '.' is the SMTP end-of-data marker.
        if (lineStart && c == '.') out += '.';
        out += c;
        lineStart = false;
    }
    return out;
}

std::string base64Encode(const std::string& input) {
    static const char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < input.size(); i += 3) {
        const unsigned char a = static_cast<unsigned char>(input[i]);
        const unsigned char b = i + 1 < input.size()
                                    ? static_cast<unsigned char>(input[i + 1]) : 0;
        const unsigned char c = i + 2 < input.size()
                                    ? static_cast<unsigned char>(input[i + 2]) : 0;
        out += kAlphabet[a >> 2];
        out += kAlphabet[((a & 0x03) << 4) | (b >> 4)];
        out += i + 1 < input.size() ? kAlphabet[((b & 0x0F) << 2) | (c >> 6)] : '=';
        out += i + 2 < input.size() ? kAlphabet[c & 0x3F] : '=';
    }
    return out;
}

bool tlsDisabled(const std::string& tls) {
    return tls == "off" || tls == "none" || tls == "false" || tls == "0";
}

struct Transport {
    net::Handle socket;
#ifdef APEX3_WITH_TLS
    SSL_CTX* ctx = NULL;
    SSL* ssl = NULL;
#endif

    explicit Transport(net::Handle handle) : socket(handle) {}
    ~Transport() { close(); }

    bool secure() const {
#ifdef APEX3_WITH_TLS
        return ssl != NULL;
#else
        return false;
#endif
    }

    bool write(const std::string& data) {
#ifdef APEX3_WITH_TLS
        if (ssl) {
            std::size_t sent = 0;
            while (sent < data.size()) {
                int n = SSL_write(ssl, data.data() + sent,
                                  static_cast<int>(data.size() - sent));
                if (n <= 0) return false;
                sent += static_cast<std::size_t>(n);
            }
            return true;
        }
#endif
        return net::sendAll(socket, data.data(), data.size());
    }

    int read(char* buffer, int capacity) {
#ifdef APEX3_WITH_TLS
        if (ssl) return static_cast<int>(SSL_read(ssl, buffer, capacity));
#endif
        return net::receive(socket, buffer, capacity);
    }

    void close() {
#ifdef APEX3_WITH_TLS
        if (ssl) {
            SSL_shutdown(ssl);
            SSL_free(ssl);
            ssl = NULL;
        }
        if (ctx) {
            SSL_CTX_free(ctx);
            ctx = NULL;
        }
#endif
        if (socket != net::kInvalid) {
            net::closeHandle(socket);
            socket = net::kInvalid;
        }
    }
};

std::string replyLine(Transport& transport, std::string& buffer) {
    for (;;) {
        std::size_t newline = buffer.find('\n');
        if (newline != std::string::npos) {
            std::string line = buffer.substr(0, newline);
            buffer.erase(0, newline + 1);
            if (!line.empty() && line[line.size() - 1] == '\r')
                line.erase(line.size() - 1);
            if (line.size() >= 4 && line[3] == '-') continue; // multiline reply
            return line;
        }
        char chunk[1024];
        int got = transport.read(chunk, sizeof(chunk));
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

bool smtpCommand(Transport& transport, const std::string& command, int expected,
                 std::string& buffer, std::string& error) {
    if (!transport.write(command)) {
        error = "mail: connection lost while sending command";
        return false;
    }
    std::string line = replyLine(transport, buffer);
    if (!expectCode(line, expected)) {
        error = "mail: unexpected SMTP reply: " + line;
        return false;
    }
    return true;
}

bool upgradeToTls(Transport& transport, const std::string& host,
                  std::string& error) {
#ifdef APEX3_WITH_TLS
    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) {
        error = "mail: TLS context creation failed";
        return false;
    }
    SSL_CTX_set_default_verify_paths(ctx);
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    SSL* ssl = SSL_new(ctx);
    if (!ssl || SSL_set_fd(ssl, static_cast<int>(transport.socket)) != 1 ||
        SSL_set_tlsext_host_name(ssl, host.c_str()) != 1 ||
        SSL_connect(ssl) != 1) {
        char errBuf[256];
        ERR_error_string_n(ERR_get_error(), errBuf, sizeof(errBuf));
        if (ssl) SSL_free(ssl);
        SSL_CTX_free(ctx);
        error = std::string("mail: TLS handshake failed: ") + errBuf;
        return false;
    }
    transport.ctx = ctx;
    transport.ssl = ssl;
    return true;
#else
    (void)transport; (void)host;
    error = "mail: TLS support is disabled in this build";
    return false;
#endif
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
    if (!safeHeaderValue(message.to) || !safeHeaderValue(message.subject) ||
        !safeHeaderValue(from)) {
        result.error = "mail.send() header contains an invalid control character";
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

    if (!settings.user.empty() && tlsDisabled(settings.tls)) {
        result.error = "mail.send() refuses SMTP AUTH without STARTTLS";
        return result;
    }

    std::string error;
    net::Handle socket = net::connectTcp(settings.host, settings.port, error);
    if (socket == net::kInvalid) {
        result.error = "mail.send() could not connect: " + error;
        return result;
    }
    Transport transport(socket);
    net::setReceiveTimeout(socket, settings.timeout > 0 ? settings.timeout : 5000);

    std::string buffer;
    std::string line = replyLine(transport, buffer);
    if (!expectCode(line, 220)) {
        result.error = "mail.send() got no SMTP greeting";
        return result;
    }
    if (!smtpCommand(transport, "EHLO apex3.local\r\n", 250, buffer, error)) {
        result.error = error;
        return result;
    }
    if (!tlsDisabled(settings.tls)) {
        if (!smtpCommand(transport, "STARTTLS\r\n", 220, buffer, error) ||
            !upgradeToTls(transport, settings.host, error) ||
            !smtpCommand(transport, "EHLO apex3.local\r\n", 250, buffer, error)) {
            result.error = error;
            return result;
        }
    }
    if (!settings.user.empty()) {
        if (!transport.secure()) {
            result.error = "mail.send() refuses SMTP AUTH without STARTTLS";
            return result;
        }
        const std::string credentials =
            std::string("\0", 1) + settings.user + std::string("\0", 1) +
            settings.password;
        const std::string command =
            "AUTH PLAIN " + base64Encode(credentials) + "\r\n";
        if (!smtpCommand(transport, command, 235, buffer, error)) {
            result.error = error;
            return result;
        }
    }

    bool ok = smtpCommand(transport, "MAIL FROM:<" + from + ">\r\n", 250, buffer, error) &&
              smtpCommand(transport, "RCPT TO:<" + message.to + ">\r\n", 250, buffer, error) &&
              smtpCommand(transport, "DATA\r\n", 354, buffer, error);
    if (ok) {
        std::string data = "From: " + from + "\r\nTo: " + message.to +
                           "\r\nSubject: " + message.subject + "\r\n\r\n" +
                           smtpBody(message.body) + "\r\n.\r\n";
        ok = smtpCommand(transport, data, 250, buffer, error);
    }
    if (ok) smtpCommand(transport, "QUIT\r\n", 221, buffer, error);

    result.ok = ok;
    if (!ok) result.error = error.empty() ? "mail.send() failed" : error;
    return result;
}

} // namespace mail
} // namespace apex3
