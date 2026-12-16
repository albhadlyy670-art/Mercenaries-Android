// Runs the real disc importer on a synthetic ISO (tests/make_test_iso.py) and checks that the level
// files land in real S0..S3 sub-folders (not in files with a backslash in their name).
#include <cstdio>
#include <filesystem>
#include "../src/discimport.hpp"
namespace fs = std::filesystem;
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    fs::remove_all(argv[2]);
    const auto r = cb2import::importDisc(argv[1], argv[2]);
    std::printf("import: %s %s\n", r.ok ? "ok" : "FAILED", r.error.c_str());
    bool good = r.ok && fs::is_directory(fs::path(argv[2]) / "S1") && fs::exists(fs::path(argv[2]) / "S1" / "S1000001.NSF") && fs::exists(fs::path(argv[2]) / "SCUS_941.54");
    int stray = 0;
    for (auto& e : fs::directory_iterator(argv[2])) if (e.path().filename().string().find('\\') != std::string::npos) ++stray;
    std::printf("%s: sub-folders correct, %d file(s) with a backslash in the name\n", good && !stray ? "PASS" : "FAIL", stray);
    return good && !stray ? 0 : 1;
}
