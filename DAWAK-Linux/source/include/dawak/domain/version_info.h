// Domain layer: no Qt, no Windows headers, no I/O.
//
// This is the shared library both executables link. It exists now so the shape
// of the project is right before there is anything to put in it.
#pragma once

#include <string>

namespace dawak::domain {

// The version this build was configured with.
std::string version_string();

// The commit this build was configured from, or "unknown" when it was
// configured outside a git checkout.
std::string source_revision();

// The Qt baseline named by build-inputs.lock. Recorded here, not read from Qt,
// because the domain does not depend on Qt.
std::string qt_baseline_tag();

} // namespace dawak::domain
