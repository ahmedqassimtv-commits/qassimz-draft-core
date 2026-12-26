// foto-flat: opens documents as FotoDraft does and writes the picture its own compositor makes of their layers, for
// match.py, which holds it against the picture Photoshop left in the same file.
//
//   foto-flat < list        a line of the list: the document, a tab, the file for width x height x straight RGBA
//
// Says for each: OK or why not, the size, and what could not be kept, apart by tabs.
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>

#include "qd/photo/Files.h"

int main() {
    using namespace qd::photo;
    for (std::string line; std::getline(std::cin, line);) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::string said;
        try {
            auto opened = openFile(line.substr(0, tab));
            if (!opened) said = opened.error().message;
            else {
                Document doc(std::move(opened->state), "Open");
                doc.setTextPainter(engineText());
                const auto px = doc.flat({0, 0, doc.width(), doc.height()});
                std::ofstream(line.substr(tab + 1), std::ios::binary).write(reinterpret_cast<const char*>(px.data()), static_cast<std::streamsize>(px.size()));
                said = "OK\t" + std::to_string(doc.width()) + "\t" + std::to_string(doc.height());
                for (const std::string& n : opened->notes) said += "\t" + n;
            }
        } catch (const std::exception& e) { said = e.what(); }
        std::printf("MATCH\t%s\t%s\n", line.substr(0, tab).c_str(), said.c_str());
        std::fflush(stdout);
    }
}
