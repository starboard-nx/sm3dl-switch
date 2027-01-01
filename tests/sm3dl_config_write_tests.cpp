// Host tests for the crash-safe SD-card writes of the seed list and the
// graphics config migration (no game data needed).

#include "sm3dl_atomic_file.h"
#include "sm3dl_extra_fragment_states.h"
#include "sm3dl_graphics_defaults.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <unistd.h>

namespace {

int gFailures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++gFailures;                                                     \
        }                                                                    \
    } while (0)

namespace fs = std::filesystem;

std::string ReadAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void WriteRaw(const fs::path& p, std::string_view s) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(s.data(), static_cast<std::streamsize>(s.size()));
}

bool HasTmpFiles(const fs::path& dir) {
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() == ".tmp") {
            return true;
        }
    }
    return false;
}

fs::path FreshDir(const char* name) {
    const fs::path dir = fs::temp_directory_path() /
                         ("sm3dl_cfgw_" + std::to_string(static_cast<long>(getpid())) + "_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

void TestAtomicWrite() {
    const fs::path dir = FreshDir("atomic");
    const fs::path f = dir / "value";
    CHECK(Sm3dlSwitch::Sm3dlWriteFileAtomic(f, "first\n"));
    CHECK(ReadAll(f) == "first\n");
    CHECK(Sm3dlSwitch::Sm3dlWriteFileAtomic(f, "second, longer\n"));
    CHECK(ReadAll(f) == "second, longer\n");
    CHECK(Sm3dlSwitch::Sm3dlWriteFileAtomic(f, ""));
    CHECK(fs::exists(f) && fs::file_size(f) == 0U);
    CHECK(!HasTmpFiles(dir));
    CHECK(!Sm3dlSwitch::Sm3dlWriteFileAtomic(dir / "missing_dir" / "x", "y"));
    fs::remove_all(dir);
}

void TestExtraStatesSeed() {
    const std::string full(Sm3dlSwitch::kSm3dlExtraFragmentStatesText);
    const fs::path dir = FreshDir("seed");
    const fs::path f = dir / "extra_fragment_states.txt";

    CHECK(Sm3dlSwitch::Sm3dlSeedExtraFragmentStatesInDir(dir.string().c_str()));
    CHECK(ReadAll(f) == full);
    CHECK(!Sm3dlSwitch::Sm3dlSeedExtraFragmentStatesInDir(dir.string().c_str()));
    CHECK(ReadAll(f) == full);

    // Managed banner but a body cut short by a power loss: repaired.
    WriteRaw(f, full.substr(0, full.size() / 2));
    CHECK(Sm3dlSwitch::Sm3dlSeedExtraFragmentStatesInDir(dir.string().c_str()));
    CHECK(ReadAll(f) == full);

    // Only the banner, no newline (stream hits EOF on the first getline).
    WriteRaw(f, Sm3dlSwitch::kSm3dlExtraFragmentStatesBanner);
    CHECK(Sm3dlSwitch::Sm3dlSeedExtraFragmentStatesInDir(dir.string().c_str()));
    CHECK(ReadAll(f) == full);

    // Older managed revision: upgraded.
    WriteRaw(f, "# sm3dl-extra-fragment-states v0\nold 080=1\n");
    CHECK(Sm3dlSwitch::Sm3dlSeedExtraFragmentStatesInDir(dir.string().c_str()));
    CHECK(ReadAll(f) == full);

    // User-authored list without the banner: kept verbatim.
    WriteRaw(f, "my_state 080=11001\n");
    CHECK(!Sm3dlSwitch::Sm3dlSeedExtraFragmentStatesInDir(dir.string().c_str()));
    CHECK(ReadAll(f) == "my_state 080=11001\n");

    CHECK(!HasTmpFiles(dir));
    fs::remove_all(dir);
}

void TestGraphicsMigration() {
    const fs::path dir = FreshDir("cfg");
    WriteRaw(dir / "post_tune", std::string(Sm3dlSwitch::kSm3dlLegacyPostTuneV1) + "\n");
    WriteRaw(dir / "deko3d_aniso", "4\n");
    CHECK(Sm3dlSwitch::Sm3dlMigrateGraphicsDefaultsInDir(dir.string().c_str()));
    CHECK(ReadAll(dir / "post_tune") == Sm3dlSwitch::kSm3dlDefaultPostTune);
    CHECK(ReadAll(dir / "deko3d_aniso") == "8\n");
    CHECK(ReadAll(dir / "fxaa") == "2\n");
    CHECK(ReadAll(dir / "dynamic_resolution") == "2.5\n");
    CHECK(fs::exists(dir / std::string(Sm3dlSwitch::kSm3dlWave18SmaaMigrationMarker)));
    CHECK(!HasTmpFiles(dir));
    // Markers present: a second run changes nothing, user edits survive.
    WriteRaw(dir / "post_tune", "look=warm\n");
    CHECK(!Sm3dlSwitch::Sm3dlMigrateGraphicsDefaultsInDir(dir.string().c_str()));
    CHECK(ReadAll(dir / "post_tune") == "look=warm\n");
    fs::remove_all(dir);
}

} // namespace

int main() {
    TestAtomicWrite();
    TestExtraStatesSeed();
    TestGraphicsMigration();
    if (gFailures != 0) {
        std::fprintf(stderr, "sm3dl_config_write_tests: %d failure(s)\n", gFailures);
        return 1;
    }
    std::printf("sm3dl_config_write_tests: all passed\n");
    return 0;
}
