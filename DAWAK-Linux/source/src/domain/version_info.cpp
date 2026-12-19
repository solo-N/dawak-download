#include "dawak/domain/version_info.h"

namespace dawak::domain {

std::string version_string()
{
    return std::string(DAWAK_VERSION);
}

std::string source_revision()
{
    return std::string(DAWAK_SOURCE_REVISION);
}

std::string qt_baseline_tag()
{
    return std::string(DAWAK_QT_TAG);
}

} // namespace dawak::domain
