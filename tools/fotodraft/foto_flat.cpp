// foto-flat: opens documents as FotoDraft does and writes the picture its own compositor makes of their layers, for
// match.py, which holds it against the picture Photoshop left in the same file.
//
//   foto-flat < list        a line of the list: the document, a tab, the file for width x height x straight RGBA
//
// Says for each: OK or why not, the size, and what could not be kept, apart by tabs.
//
//   foto-flat --reference doc.psd list.json [folder]    a document made by make_reference.py's script: its layer "chart" is given
//                                              to our own filters, and each result held against the layer of that name
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Files.h"

namespace {

std::vector<uint8_t> pixelsOf(const qd::photo::Layer& l, const qd::photo::Rect& page) {
    std::vector<uint8_t> px(static_cast<size_t>(page.w) * page.h * 4);
    if (l.pixels) for (int y = 0; y < page.h; ++y) l.pixels->readRow(-l.x, y - l.y, page.w, px.data() + static_cast<size_t>(y) * page.w * 4);
    return px;
}

int reference(const char* file, const char* list, const std::string& into) {
    using namespace qd::photo;
    std::ifstream in(list);
    auto items = qd::Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    auto opened = openFile(file);
    if (!opened || !items) { std::printf("%s\n", !opened ? opened.error().message.c_str() : "the list does not read"); return 1; }
    const Rect page{0, 0, opened->state.width, opened->state.height};
    const Layer* chart = nullptr;
    for (const Layer& l : opened->state.layers) if (l.name == "chart") chart = &l;
    if (!chart) { std::printf("no layer called chart\n"); return 1; }
    const auto first = pixelsOf(*chart, page);
    for (const Layer& l : opened->state.layers) {
        for (const qd::Json& item : items->asArray()) {
            if (item.at("name").asString() != l.name) continue;
            State s;
            s.width = page.w;
            s.height = page.h;
            Document doc(std::move(s), "New");
            doc.addPixels("chart", page, first.data());
            const auto ran = run(doc, item.at("foto").at("cmd").asString(), item.at("foto").at("args"));
            if (!ran.ok()) { std::printf("%-32s would not run: %s\n", l.name.c_str(), ran.error().message.c_str()); continue; }
            const auto ours = pixelsOf(doc.state().layers.front(), page), theirs = pixelsOf(l, page);
            int most = 0;
            double sum = 0, off = 0;
            for (size_t i = 0; i < ours.size(); i += 4) {
                int d = 0;
                for (size_t k = 0; k < 4; ++k) if (k == 3 || ours[i + 3] || theirs[i + 3]) d = std::max(d, std::abs(ours[i + k] - theirs[i + k]));
                most = std::max(most, d);
                sum += d;
                off += d > 3;
            }
            if (!into.empty()) std::ofstream(into + "/" + l.name + ".rgba", std::ios::binary).write(reinterpret_cast<const char*>(ours.data()), static_cast<std::streamsize>(ours.size()));
            const double n = static_cast<double>(ours.size() / 4);
            std::printf("%-32s %6.2f%% off   mean %6.2f   most %3d\n", l.name.c_str(), 100 * off / n, sum / n, most);
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    using namespace qd::photo;
    if (argc >= 4 && std::string(argv[1]) == "--reference") return reference(argv[2], argv[3], argc > 4 ? argv[4] : "");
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
