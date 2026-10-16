#include "test_framework.h"

#include "common/Embedded.h"

#include <string>
#include <vector>

using namespace apex3;

APX_TEST(embedded_docs_are_compiled_in) {
    std::vector<std::string> docs = embedded::docs();
    APX_CHECK(!docs.empty());

    std::string language;
    APX_CHECK(embedded::readDoc("language", language));
    APX_CHECK(language.size() > 200);
    APX_CHECK(language.find("apex3") != std::string::npos);

    std::string database;
    APX_CHECK(embedded::readDoc("database", database));
    APX_CHECK(database.find("db") != std::string::npos);

    // Herkese-acik baslik da dokuman gibi gomulur.
    std::string header;
    APX_CHECK(embedded::readDoc("header", header));
    APX_CHECK(header.find("#ifndef") != std::string::npos);

    // Kaynak adlari da dogrudan taninir.
    std::string byName;
    APX_CHECK(embedded::readDoc("doc_roadmap", byName));
    APX_CHECK(byName.size() > 200);
}

APX_TEST(embedded_unknown_topics_are_rejected) {
    std::string text;
    APX_CHECK(!embedded::readDoc("yok-boyle-bir-konu", text));
    APX_CHECK(!embedded::readDoc(std::string(), text));
    APX_CHECK(!embedded::readExample("yok-boyle-bir-ornek", text));
    APX_CHECK(!embedded::readExample(std::string(), text));
}

APX_TEST(embedded_examples_resolve_by_file_name) {
    std::vector<std::string> examples = embedded::examples();
    APX_CHECK(examples.size() >= 5);

    std::string hello;
    APX_CHECK(embedded::readExample("hello", hello));
    APX_CHECK(!hello.empty());

    // "hello", "hello.apex3" ve "example_hello" ayni dosyaya gider.
    std::string byFile;
    APX_CHECK(embedded::readExample("hello.apex3", byFile));
    APX_CHECK_EQ(byFile, hello);

    std::string byPath;
    APX_CHECK(embedded::readExample("parts/greeter", byPath));
    APX_CHECK(!byPath.empty());

    // Bir dokuman ornek olarak istenemez.
    std::string text;
    APX_CHECK(!embedded::readExample("language", text));

    APX_CHECK_EQ(embedded::topicName("doc_language"), std::string("language"));
    APX_CHECK_EQ(embedded::topicName("example_parts_greeter"),
                 std::string("parts/greeter"));
}
