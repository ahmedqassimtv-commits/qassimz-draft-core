#pragma once
// FotoDraft - interface.json: the menus, tools and shortcuts the desktop program and the web page share.
#include <map>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"

namespace foto {

struct Row {
    std::string label, key;      // key as written: "Ctrl+Shift+N"
    std::string command, ui;     // an engine command, or something the interface does
    qd::Json args;
    std::string needs, later;    // why it may be off now, or that it is not made yet
    std::string check, dynamic;
    bool separator = false;
    bool hidden = false;         // the person took it out of the menu; its keys still work
    std::string tint;            // the colour the person gave it
    std::vector<Row> items;
};
struct Menu {
    std::string title;
    std::vector<Row> items;
};
struct Tool {
    std::string id, label, key, icon, later;
};
struct Spec {
    std::vector<Menu> menus;
    std::vector<std::vector<Tool>> tools;  // groups; an empty one is a divider
    std::vector<Tool> extra;               // taken off the strip by the person; they still have their letters
    std::map<std::string, std::string> needs;

    static qd::Result<Spec> load(const std::string& path, bool arabic = false);
    const Tool* tool(const std::string& id) const;
};

enum Mods : unsigned { ModShift = 1, ModCtrl = 2, ModAlt = 4 };
// A shortcut as a virtual key and modifiers; {0, 0} when it is not one.
struct Shortcut {
    int key = 0;
    unsigned mods = 0;
    friend bool operator==(const Shortcut&, const Shortcut&) = default;
};
Shortcut shortcut(const std::string& written);
std::string written(const Shortcut& s);  // the other way; "" when it has no name here

}  // namespace foto
