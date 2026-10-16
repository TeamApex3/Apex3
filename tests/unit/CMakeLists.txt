add_executable(apex3_tests
    test_framework.cpp
    test_runner.cpp
    test_source.cpp
    test_xml.cpp
    test_config.cpp
    test_template.cpp
    test_fs.cpp
    test_sha256.cpp
    test_manifest.cpp
    test_registry.cpp
    test_lockfile.cpp
    test_archive.cpp
    test_lexer.cpp
    test_parser.cpp
    test_template_parser.cpp
    test_interp.cpp
    test_vm.cpp
    test_server.cpp
    test_errorpage.cpp
    test_db.cpp
    test_hmac.cpp
    test_embedded.cpp
    test_selfextract.cpp
)

target_link_libraries(apex3_tests PRIVATE apex3core)
target_include_directories(apex3_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
apex3_copy_runtime(apex3_tests)
# The unit tests link the same embedded docs/examples as the CLI, so the
# resource loader itself is covered.
apex3_embed_assets(apex3_tests)

add_test(NAME unit COMMAND apex3_tests)
