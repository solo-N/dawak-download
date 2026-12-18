// The domain library's first test. It also proves the test runner can fail: the
// deliberately broken copy of this file on the proof branch adds a failing
// check, and CI must go red.

#include "dawak/domain/version_info.h"
#include "harness.h"

#include <string>

int main()
{
    const std::string version = dawak::domain::version_string();
    const std::string baseline = dawak::domain::qt_baseline_tag();

    dawaktest::check(!version.empty(), "version_string() is not empty");
    dawaktest::check(version == std::string(DAWAK_VERSION), "version_string() matches the configured version");
    dawaktest::check(!baseline.empty(), "qt_baseline_tag() is not empty");
    dawaktest::check(baseline == std::string(DAWAK_QT_TAG), "qt_baseline_tag() matches the locked tag");
    dawaktest::check(baseline.rfind("v5.15.", 0) == 0, "the locked baseline is a 5.15 tag");

    return dawaktest::result("domain.version");
}
