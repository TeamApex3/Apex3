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
    // Namespace tables must name the real calls, not canonicalized globals.
    APX_CHECK(language.find("db.") == std::string::npos);

    std::string security;
    APX_CHECK(embedded::readDoc("security", security));
    APX_CHECK(security.find("csrf.token()") != std::string::npos);
    APX_CHECK(security.find("ws-token") != std::string::npos);

    // Herkese-acik baslik da dokuman gibi gomulur.
    std::string header;
    APX_CHECK(embedded::readDoc("header", header));
    APX_CHECK(header.find("#ifndef") != std::string::npos);

    // Kaynak adlari da dogrudan taninir.
    std::string byName;
    APX_CHECK(embedded::readDoc("doc_roadmap", byName));
    APX_CHECK(byName.size() > 200);
    APX_CHECK(byName.find("Single-File Binary") != std::string::npos);

    // The full API reference is shipped inside the binary as `help api-reference`.
    std::string apiRef;
    APX_CHECK(embedded::readDoc("api-reference", apiRef));
    APX_CHECK(apiRef.find("373 benzersiz adres") != std::string::npos);
    APX_CHECK(apiRef.find("`req.query`") != std::string::npos);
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

    std::string security;
    APX_CHECK(embedded::readExample("security", security));
    APX_CHECK(security.find("csrf.verify") != std::string::npos);

    std::string modern;
    APX_CHECK(embedded::readExample("modern-api", modern));
    APX_CHECK(modern.find("sessions.regenerate") != std::string::npos);
    APX_CHECK(modern.find("req.json()") != std::string::npos);

    std::string routes;
    APX_CHECK(embedded::readExample("routes", routes));
    APX_CHECK(routes.find("route.fallback(") != std::string::npos);

    std::string procedural;
    APX_CHECK(embedded::readExample("procedural", procedural));
    APX_CHECK(procedural.find("typeof add5") != std::string::npos);

    std::string extended;
    APX_CHECK(embedded::readExample("extended-api", extended));
    APX_CHECK(extended.find("rate.limit(") != std::string::npos);
    APX_CHECK(extended.find("ws.broadcast(") != std::string::npos);
    APX_CHECK(extended.find("cron.every(") != std::string::npos);

    std::string controlFlow;
    APX_CHECK(embedded::readExample("control-flow", controlFlow));
    APX_CHECK(controlFlow.find("for..of") != std::string::npos);
    APX_CHECK(controlFlow.find("switch") != std::string::npos);

    // Bir dokuman ornek olarak istenemez.
    std::string text;
    APX_CHECK(!embedded::readExample("language", text));

    APX_CHECK_EQ(embedded::topicName("doc_language"), std::string("language"));
    APX_CHECK_EQ(embedded::topicName("example_parts_greeter"),
                 std::string("parts/greeter"));
}
