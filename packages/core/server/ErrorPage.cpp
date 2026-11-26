#include "server/ErrorPage.h"

#include <chrono>
#include <sstream>

#include "apex3/apex3.h"
#include "common/Platform.h"

namespace apex3 {
namespace server {

namespace {

const char* kStyle =
    ":root {\n"
    "      --accent: #ff751f;\n"
    "      --accent-soft: #fff0e6;\n"
    "      --border: #d8d8d8;\n"
    "      --bg: #ffffff;\n"
    "      --panel: #f8f8f8;\n"
    "      --text: #222;\n"
    "      --muted: #666;\n"
    "    }\n"
    "\n"
    "    * {\n"
    "      box-sizing: border-box;\n"
    "    }\n"
    "\n"
    "    body {\n"
    "      margin: 0;\n"
    "      padding: clamp(8px, 1.5vw, 24px);\n"
    "      background: var(--bg);\n"
    "      color: var(--text);\n"
    "      font-family: Arial, Helvetica, sans-serif;\n"
    "    }\n"
    "\n"
    "    .box {\n"
    "      width: 100%;\n"
    "      max-width: none;\n"
    "      margin: 0 auto;\n"
    "      border: 1px solid var(--border);\n"
    "      background: #fff;\n"
    "      box-shadow: 0 2px 10px rgba(0, 0, 0, 0.06);\n"
    "      overflow: hidden;\n"
    "    }\n"
    "\n"
    "    .header {\n"
    "      background: var(--accent);\n"
    "      color: #fff;\n"
    "      padding: 15px 20px;\n"
    "      font-size: 18px;\n"
    "      font-weight: 700;\n"
    "      letter-spacing: 0.2px;\n"
    "    }\n"
    "\n"
    "    .content {\n"
    "      padding: clamp(14px, 2vw, 24px);\n"
    "      background: linear-gradient(180deg, #fff 0%, var(--panel) 100%);\n"
    "    }\n"
    "\n"
    "    .type {\n"
    "      display: inline-block;\n"
    "      font-size: 12px;\n"
    "      font-weight: 700;\n"
    "      letter-spacing: 0.08em;\n"
    "      text-transform: uppercase;\n"
    "      color: var(--accent);\n"
    "      background: var(--accent-soft);\n"
    "      border: 1px solid #ffd7bf;\n"
    "      padding: 6px 10px;\n"
    "      border-radius: 4px;\n"
    "      margin-bottom: 12px;\n"
    "    }\n"
    "\n"
    "    h1 {\n"
    "      margin: 0 0 14px;\n"
    "      font-size: 20px;\n"
    "      line-height: 1.5;\n"
    "      font-weight: 700;\n"
    "      overflow-wrap: anywhere;\n"
    "    }\n"
    "\n"
    "    .label {\n"
    "      margin-top: 20px;\n"
    "      margin-bottom: 8px;\n"
    "      font-size: 14px;\n"
    "      font-weight: 700;\n"
    "      color: #444;\n"
    "    }\n"
    "\n"
    "    .code {\n"
    "      background: #fff;\n"
    "      border: 1px solid #d9d9d9;\n"
    "      border-left: 4px solid var(--accent);\n"
    "      padding: 14px 16px;\n"
    "      font-family: Consolas, Monaco, \"Courier New\", monospace;\n"
    "      font-size: 14px;\n"
    "      line-height: 1.8;\n"
    "      overflow-x: auto;\n"
    "      white-space: pre;\n"
    "      border-radius: 3px;\n"
    "      color: #333;\n"
    "    }\n"
    "\n"
    "    .info {\n"
    "      margin-top: 18px;\n"
    "      padding: 14px 16px;\n"
    "      background: #fff;\n"
    "      border: 1px solid #e3e3e3;\n"
    "      border-radius: 3px;\n"
    "      font-size: 14px;\n"
    "      color: #444;\n"
    "      line-height: 1.8;\n"
    "      overflow-wrap: anywhere;\n"
    "    }\n"
    "\n"
    "    .info b {\n"
    "      color: #000;\n"
    "    }\n"
    "\n"
    "    .actions {\n"
    "      margin-top: 18px;\n"
    "      display: flex;\n"
    "      gap: 10px;\n"
    "      flex-wrap: wrap;\n"
    "    }\n"
    "\n"
    "    a.btn {\n"
    "      display: inline-block;\n"
    "      padding: 10px 15px;\n"
    "      background: #efefef;\n"
    "      border: 1px solid #cfcfcf;\n"
    "      color: #222;\n"
    "      text-decoration: none;\n"
    "      font-size: 14px;\n"
    "      border-radius: 3px;\n"
    "      transition: background 0.15s ease;\n"
    "    }\n"
    "\n"
    "    a.btn:hover {\n"
    "      background: #e3e3e3;\n"
    "    }\n"
    "\n"
    "    a.btn.primary {\n"
    "      background: var(--accent);\n"
    "      border-color: var(--accent);\n"
    "      color: #fff;\n"
    "    }\n"
    "\n"
    "    a.btn.primary:hover {\n"
    "      background: #e86510;\n"
    "      border-color: #e86510;\n"
    "    }\n"
    "\n"
    "    .footer {\n"
    "      margin-top: 22px;\n"
    "      padding-top: 14px;\n"
    "      border-top: 1px solid #ddd;\n"
    "      font-size: 13px;\n"
    "      color: var(--muted);\n"
    "      line-height: 1.6;\n"
    "    }\n"
    "\n"
    "    @media (max-width: 600px) {\n"
    "      body {\n"
    "        padding: 8px;\n"
    "      }\n"
    "\n"
    "      .header {\n"
    "        padding: 13px 14px;\n"
    "        font-size: 16px;\n"
    "      }\n"
    "\n"
    "      .content {\n"
    "        padding: 14px;\n"
    "      }\n"
    "\n"
    "      h1 {\n"
    "        font-size: 17px;\n"
    "      }\n"
    "\n"
    "      .code {\n"
    "        padding: 12px;\n"
    "        font-size: 12px;\n"
    "      }\n"
    "\n"
    "      a.btn {\n"
    "        padding: 9px 12px;\n"
    "      }\n"
    "    }\n";

std::string upperAscii(const std::string& text) {
    std::string out = text;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'a' && out[i] <= 'z') {
            out[i] = static_cast<char>(out[i] - 32);
        }
    }
    return out;
}

std::string pageStart(const std::string& title, const std::string& headerText) {
    std::ostringstream html;
    html << "<!DOCTYPE html>\n"
         << "<html lang=\"en\">\n"
         << "<head>\n"
         << "  <meta charset=\"UTF-8\">\n"
         << "  <meta name=\"viewport\" content=\"width=device-width, "
            "initial-scale=1.0\">\n"
         << "  <title>" << htmlEscape(title) << "</title>\n"
         << "\n"
         << "  <style>\n"
         << kStyle
         << "  </style>\n"
         << "</head>\n"
         << "\n"
         << "<body>\n"
         << "  <div class=\"box\">\n"
         << "    <div class=\"header\">" << htmlEscape(headerText) << "</div>\n";
    return html.str();
}

std::string pageEnd() {
    std::ostringstream html;
    html << "  </div>\n"
         << "</body>\n"
         << "</html>";
    return html.str();
}

} // namespace

std::string htmlEscape(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::vector<InfoRow> collectInfoRows(const std::string& engine, bool hasRequest,
                                     const std::string& method,
                                     const std::string& path,
                                     long long errorCount) {
    static const std::chrono::steady_clock::time_point start =
        std::chrono::steady_clock::now();
    long long uptime = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::steady_clock::now() - start)
                           .count();
    std::vector<InfoRow> rows;
    rows.push_back(InfoRow{"version", APEX3_VERSION_STRING});
    rows.push_back(InfoRow{"engine", engine});
    rows.push_back(InfoRow{"platform", platform::name()});
    rows.push_back(InfoRow{"uptime", std::to_string(uptime)});
    rows.push_back(InfoRow{"request", hasRequest ? method + " " + path : ""});
    rows.push_back(InfoRow{"errors", std::to_string(errorCount)});
    return rows;
}

std::string renderInfoPage(const std::vector<InfoRow>& rows) {
    std::ostringstream html;
    html << pageStart("Apex3 - Runtime Info", "Apex3 Runtime Info");
    html << "\n"
         << "    <div class=\"content\">\n"
         << "      <div class=\"type\">Server Info</div>\n"
         << "      <h1>Apex3 is running</h1>\n"
         << "      <div class=\"info\">\n";
    for (std::size_t i = 0; i < rows.size(); ++i) {
        html << "        <div><b>" << htmlEscape(rows[i].key)
             << ":</b> " << htmlEscape(rows[i].value) << "</div>\n";
    }
    html << "      </div>\n"
         << "      <div class=\"footer\">Apex3 " << APEX3_VERSION_STRING
         << " &bull; live runtime</div>\n"
         << "    </div>\n";
    html << pageEnd();
    return html.str();
}

std::string renderErrorPage(const ErrorPageInput& in) {
    std::string kind = in.kind.empty() ? std::string("Runtime Error") : in.kind;
    std::ostringstream html;
    html << pageStart("Apex3 - " + kind, "Apex3 " + kind);
    html << "\n"
         << "    <div class=\"content\">\n";
    std::string badge = upperAscii(kind);
    if (in.errorCount > 1) {
        badge += " &bull; " + std::to_string(in.errorCount) + " ERRORS";
    }
    html << "      <div class=\"type\">" << badge << "</div>\n"
         << "      <h1>" << htmlEscape(in.message) << "</h1>\n";
    if (!in.file.empty() && !in.lineText.empty()) {
        html << "      <div class=\"label\">Source</div>\n"
             << "      <div class=\"code\">"
             << in.line << " | " << htmlEscape(in.lineText) << "\n"
             << "  | ";
        int pad = in.column - 1;
        if (pad < 0) pad = 0;
        for (int i = 0; i < pad; ++i) html << " ";
        html << "^\n"
             << "      </div>\n";
    }
    html << "      <div class=\"info\">\n"
         << "        <div><b>File:</b> " << htmlEscape(in.file) << "</div>\n";
    if (in.line > 0) {
        html << "        <div><b>Position:</b> " << in.line << ":"
             << in.column << "</div>\n";
    }
    if (!in.engine.empty()) {
        html << "        <div><b>Engine:</b> " << htmlEscape(in.engine)
             << "</div>\n";
    }
    if (!in.request.empty()) {
        html << "        <div><b>Request:</b> " << htmlEscape(in.request)
             << "</div>\n";
    }
    html << "        <div><b>Version:</b> " << APEX3_VERSION_STRING
         << "</div>\n"
         << "      </div>\n"
         << "      <div class=\"actions\">\n"
         << "        <a class=\"btn primary\" href=\"#\" data-apex3-action=\"reload\">"
            "Reload</a>\n"
         << "        <a class=\"btn\" href=\"#\" data-apex3-action=\"back\">Back</a>\n"
         << "      </div>\n"
         << "      <div class=\"footer\">Apex3 " << APEX3_VERSION_STRING;
    if (!in.engine.empty()) {
        html << " &bull; " << htmlEscape(in.engine);
    }
    html << " &bull; status " << in.status << "</div>\n"
         << "    </div>\n";
    // Keep all error-page behaviour in one Apex3-owned script. There are no
    // `javascript:` URLs, so a nonce-based CSP can stay strict.
    html << "    <script data-apex3>(function(){"
            "var links=document.querySelectorAll('[data-apex3-action]');"
            "for(var i=0;i<links.length;i++){links[i].addEventListener('click',"
            "function(e){e.preventDefault();"
            "if(this.getAttribute('data-apex3-action')==='back')"
            "history.back();else location.reload();});}"
         << (in.autoRefresh
                 ? "setTimeout(function(){location.reload()},2000);"
                 : "")
         << "})();</script>\n";
    html << pageEnd();
    return html.str();
}

} // namespace server
} // namespace apex3
