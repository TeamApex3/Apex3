#include "test_framework.h"

#include "common/Source.h"

using namespace apex3;

APX_TEST(source_positions) {
    Source source("mem.apex3", "line1\nline2\nline3");
    APX_CHECK_EQ(source.lineCount(), 3);

    Position p0 = source.positionAt(0);
    APX_CHECK_EQ(p0.line, 1);
    APX_CHECK_EQ(p0.column, 1);

    Position p1 = source.positionAt(6); // start of "line2"
    APX_CHECK_EQ(p1.line, 2);
    APX_CHECK_EQ(p1.column, 1);

    Position p2 = source.positionAt(8); // 'n' of "line2"
    APX_CHECK_EQ(p2.line, 2);
    APX_CHECK_EQ(p2.column, 3);
}

APX_TEST(source_line_text) {
    Source source("mem.apex3", "first\r\nsecond\nthird");
    APX_CHECK_EQ(source.lineText(1), std::string("first"));
    APX_CHECK_EQ(source.lineText(2), std::string("second"));
    APX_CHECK_EQ(source.lineText(3), std::string("third"));
}

APX_TEST(source_offset_clamping) {
    Source source("mem.apex3", "abc");
    Position far = source.positionAt(9999);
    APX_CHECK_EQ(far.line, 1);
    APX_CHECK_EQ(far.column, 4);
}
