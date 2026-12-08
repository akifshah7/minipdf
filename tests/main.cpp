#include <cstdio>
#include <cstring>
#include <unistd.h>

#include "check.h"
#include "helpers.h"

namespace testing {

namespace {
int failuresInCase = 0;
}

std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}

void fail(const char* file, int line, const std::string& message) {
    ++failuresInCase;
    std::printf("    %s:%d: %s\n", file, line, message.c_str());
}

}  // namespace testing

std::string tempPath(const std::string& name) {
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    std::string dir = n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string("./x");
    dir.erase(dir.find_last_of('/'));
    return dir + "/" + name;
}

// Runs every test, or only those whose name contains the argument.
int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : "";
    int ran = 0, failed = 0;
    for (const testing::Case& c : testing::cases()) {
        if (!std::strstr(c.name, filter)) continue;
        testing::failuresInCase = 0;
        c.run();
        ++ran;
        if (testing::failuresInCase > 0) {
            ++failed;
            std::printf("FAILED %s\n", c.name);
        }
    }
    std::printf("%d tests, %d failed\n", ran, failed);
    return failed == 0 && ran > 0 ? 0 : 1;
}
