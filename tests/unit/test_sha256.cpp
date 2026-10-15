#include "test_framework.h"

#include "common/Sha256.h"

using namespace apex3;

APX_TEST(sha256_known_vectors) {
    APX_CHECK_EQ(sha256Hex(""),
                 std::string("e3b0c44298fc1c149afbf4c8996fb924"
                             "27ae41e4649b934ca495991b7852b855"));
    APX_CHECK_EQ(sha256Hex("abc"),
                 std::string("ba7816bf8f01cfea414140de5dae2223"
                             "b00361a396177a9cb410ff61f20015ad"));
}
