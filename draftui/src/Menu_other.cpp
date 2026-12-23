// DraftUI - popup menus are Windows windows; elsewhere nothing opens.
#include "draftui/Menu.h"

namespace draftui {
std::string popupMenu(const std::vector<MenuItem>&, int, int, const PopupOptions&) { return {}; }

// No window procedure here, so nothing to guard; the reporter is still accepted, so a platform that gains a popup has
// somewhere to send its failures and the program installs it once for every build.
void setMenuErrorReporter(std::function<void(const std::string&)>) {}
}  // namespace draftui
