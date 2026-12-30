#include "rp/language.h"

#include <atomic>

namespace rp {
namespace {
std::atomic<Language> current{Language::English};
}
void setLanguage(Language l) { current = l; }
Language language() { return current; }
}  // namespace rp
