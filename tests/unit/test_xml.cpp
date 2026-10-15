#include "test_framework.h"

#include "common/Xml.h"

using namespace apex3;

APX_TEST(xml_basic_structure) {
    const char* doc =
        "<?xml version=\"1.0\"?>\n"
        "<apex3>\n"
        "  <server host=\"127.0.0.1\" port=\"8080\"/>\n"
        "  <errors mode=\"report\">true</errors>\n"
        "</apex3>\n";
    XmlNode root;
    std::string error;
    APX_CHECK(XmlParser::parse(doc, root, error));
    APX_CHECK_EQ(root.name, std::string("apex3"));

    const XmlNode* server = root.child("server");
    APX_CHECK(server != 0);
    APX_CHECK_EQ(server->attr("host"), std::string("127.0.0.1"));
    APX_CHECK_EQ(server->attr("port"), std::string("8080"));
    APX_CHECK_EQ(server->attr("missing", "fallback"), std::string("fallback"));

    const XmlNode* errors = root.find("errors");
    APX_CHECK(errors != 0);
    APX_CHECK_EQ(errors->text, std::string("true"));
}

APX_TEST(xml_entities_and_comments) {
    const char* doc = "<root a=\"1 &amp; 2\"><!-- ignore --><child>x&lt;y</child></root>";
    XmlNode root;
    std::string error;
    APX_CHECK(XmlParser::parse(doc, root, error));
    APX_CHECK_EQ(root.attr("a"), std::string("1 & 2"));
    const XmlNode* child = root.child("child");
    APX_CHECK(child != 0);
    APX_CHECK_EQ(child->text, std::string("x<y"));
}

APX_TEST(xml_mismatched_tag_fails) {
    const char* doc = "<root><a></b></root>";
    XmlNode root;
    std::string error;
    APX_CHECK(!XmlParser::parse(doc, root, error));
    APX_CHECK(!error.empty());
}
