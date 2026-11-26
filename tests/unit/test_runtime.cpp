#include "test_framework.h"

#include <cstring>
#include <string>

#include "apex3/apex3.h"

APX_TEST(runtime_c_api_version_and_lifecycle) {
    APX_CHECK_EQ(std::string(apex3_version()), std::string(APEX3_VERSION_STRING));
    apex3_engine* engine = apex3_create();
    APX_CHECK(engine != NULL);
    apex3_destroy(engine);
    apex3_destroy(NULL); // documented no-op
}

APX_TEST(runtime_c_api_execute_returns_output) {
    apex3_engine* engine = apex3_create();
    APX_CHECK(engine != NULL);
    if (!engine) return;

    apex3_result result;
    apex3_result_init(&result);
    APX_CHECK_EQ(apex3_execute(engine, "io.write('C-API'); io.write(2);", &result), 1);
    APX_CHECK(result.ok == 1);
    APX_CHECK(result.output != NULL);
    if (result.output) APX_CHECK_EQ(std::string(result.output), std::string("C-API2"));
    APX_CHECK(result.error == NULL);
    apex3_result_free(&result);
    APX_CHECK(result.output == NULL);
    APX_CHECK(result.error == NULL);
    apex3_result_free(&result); // repeated free is safe
    apex3_destroy(engine);
}

APX_TEST(runtime_c_api_execute_reports_script_errors) {
    apex3_engine* engine = apex3_create();
    APX_CHECK(engine != NULL);
    if (!engine) return;

    apex3_result result;
    APX_CHECK_EQ(apex3_execute(engine, "io.write(noSuchFunction());", &result), 0);
    APX_CHECK(result.ok == 0);
    APX_CHECK(result.error != NULL);
    if (result.error) APX_CHECK(std::string(result.error).find("noSuchFunction") != std::string::npos);
    apex3_result_free(&result);
    apex3_destroy(engine);
}

APX_TEST(runtime_c_api_rejects_invalid_arguments) {
    apex3_engine* engine = apex3_create();
    APX_CHECK(engine != NULL);
    if (!engine) return;

    apex3_result result;
    APX_CHECK_EQ(apex3_execute(NULL, "io.write('x');", &result), 0);
    APX_CHECK(result.error != NULL);
    if (result.error)
        APX_CHECK(std::string(result.error).find("requires an engine") != std::string::npos);
    apex3_result_free(&result);

    APX_CHECK_EQ(apex3_execute(engine, NULL, &result), 0);
    APX_CHECK(result.error != NULL);
    apex3_result_free(&result);

    APX_CHECK_EQ(apex3_execute(engine, "io.write('x');", NULL), 0);
    apex3_result_init(NULL);
    apex3_result_free(NULL);
    apex3_destroy(engine);
}
