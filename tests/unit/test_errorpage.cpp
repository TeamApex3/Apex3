#include "test_framework.h"

#include <string>
#include <vector>

#include "server/ErrorPage.h"

using namespace apex3;
using namespace apex3::server;

APX_TEST(errorpage_html_escape) {
    APX_CHECK_EQ(htmlEscape("<script>&\"'"), std::string("&lt;script&gt;&amp;&quot;&#39;"));
    APX_CHECK_EQ(htmlEscape("plain text"), std::string("plain text"));
}

APX_TEST(errorpage_info_page_structure) {
    std::vector<InfoRow> rows;
    rows.push_back({"version", "0.1.0"});
    rows.push_back({"engine", "vm"});

    std::string html = renderInfoPage(rows);

    APX_CHECK(html.find("<!DOCTYPE html>") == 0);
    APX_CHECK(html.find("Apex3 Runtime Info") != std::string::npos);
    APX_CHECK(html.find("0.1.0") != std::string::npos);
    APX_CHECK(html.find("vm") != std::string::npos);
    APX_CHECK(html.find("</html>") != std::string::npos);
}

APX_TEST(errorpage_error_page_structure) {
    ErrorPageInput in;
    in.status = 500;
    in.kind = "Runtime Error";
    in.message = "undefined variable 'x'";
    in.file = "test.apex3";
    in.line = 1;
    in.column = 10;
    in.lineText = "<apex3= x >";
    in.engine = "bytecode VM";
    in.request = "GET /";
    in.errorCount = 3;
    in.autoRefresh = true;

    std::string html = renderErrorPage(in);

    APX_CHECK(html.find("<!DOCTYPE html>") == 0);
    APX_CHECK(html.find("Runtime Error") != std::string::npos);
    APX_CHECK(html.find("undefined variable") != std::string::npos);
    APX_CHECK(html.find("test.apex3") != std::string::npos);
    APX_CHECK(html.find("3") != std::string::npos);
    APX_CHECK(html.find("location.reload") != std::string::npos); // Reload button
    APX_CHECK(html.find("setTimeout") != std::string::npos);      // auto refresh
    APX_CHECK(html.find("GET /") != std::string::npos);
    APX_CHECK(html.find("bytecode VM") != std::string::npos);
    APX_CHECK(html.find("</html>") != std::string::npos);
}

APX_TEST(errorpage_error_page_no_refresh) {
    ErrorPageInput in;
    in.status = 404;
    in.kind = "Not Found";
    in.message = "Not found: /x";
    in.autoRefresh = false;

    std::string html = renderErrorPage(in);

    APX_CHECK(html.find("Not Found") != std::string::npos);
    APX_CHECK(html.find("Not found: /x") != std::string::npos);
    APX_CHECK(html.find("setTimeout") == std::string::npos); // no auto refresh
}
