// DraftUI - popup menus are Windows windows; elsewhere nothing opens.
#include "draftui/Menu.h"

namespace draftui {
std::string popupMenu(const std::vector<MenuItem>&, int, int, const PopupOptions&) { return {}; }
}  // namespace draftui
