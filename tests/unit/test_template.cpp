#include "test_framework.h"

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "template/TemplateScanner.h"

using namespace apex3;

namespace {

std::vector<TemplateSegment> scanText(const std::string& text, Diagnostics& diagnostics) {
    Source source("mem.apex3", text);
    TemplateScanner scanner(source, diagnostics);
    return scanner.scan();
}

} // namespace

APX_TEST(template_text_only) {
    Diagnostics diagnostics;
    std::vector<TemplateSegment> segments = scanText("<h1>Merhaba</h1>", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(segments.size(), static_cast<std::size_t>(1));
    APX_CHECK(segments[0].kind == SegmentKind::Text);
    APX_CHECK_EQ(segments[0].content, std::string("<h1>Merhaba</h1>"));
}

APX_TEST(template_code_block) {
    Diagnostics diagnostics;
    std::vector<TemplateSegment> segments = scanText("a<apex3>io.write();</apex3>b", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(segments.size(), static_cast<std::size_t>(3));
    APX_CHECK(segments[0].kind == SegmentKind::Text);
    APX_CHECK_EQ(segments[0].content, std::string("a"));
    APX_CHECK(segments[1].kind == SegmentKind::Code);
    APX_CHECK_EQ(segments[1].content, std::string("io.write();"));
    APX_CHECK(segments[2].kind == SegmentKind::Text);
    APX_CHECK_EQ(segments[2].content, std::string("b"));
}

APX_TEST(template_echo_block) {
    Diagnostics diagnostics;
    std::vector<TemplateSegment> segments = scanText("x<apex3= user.name >y", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(segments.size(), static_cast<std::size_t>(3));
    APX_CHECK(segments[1].kind == SegmentKind::Echo);
    APX_CHECK_EQ(segments[1].content, std::string(" user.name "));
}

APX_TEST(template_case_insensitive_tags) {
    Diagnostics diagnostics;
    std::vector<TemplateSegment> segments = scanText("<APEX3>a()</APEX3>", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(segments.size(), static_cast<std::size_t>(1));
    APX_CHECK(segments[0].kind == SegmentKind::Code);
    APX_CHECK_EQ(segments[0].content, std::string("a()"));
}

APX_TEST(template_unclosed_block_reports_error) {
    Diagnostics diagnostics;
    std::vector<TemplateSegment> segments = scanText("<apex3> let x = 1;", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(diagnostics.errorCount(), static_cast<std::size_t>(1));
    APX_CHECK(segments.back().kind == SegmentKind::Code);
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (segments[i].kind == SegmentKind::Text) {
            APX_CHECK(segments[i].content.find("<apex3") == std::string::npos);
        }
    }
}

APX_TEST(template_stray_close_reports_error) {
    Diagnostics diagnostics;
    std::vector<TemplateSegment> segments = scanText("hello</apex3>world", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(diagnostics.errorCount(), static_cast<std::size_t>(1));
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (segments[i].kind == SegmentKind::Text) {
            APX_CHECK(segments[i].content.find("apex3") == std::string::npos);
        }
    }
    APX_CHECK_EQ(segments.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(segments[0].content, std::string("hello"));
    APX_CHECK_EQ(segments[1].content, std::string("world"));
}
