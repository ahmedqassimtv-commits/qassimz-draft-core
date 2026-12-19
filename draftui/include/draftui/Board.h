#pragma once
// DraftUI - a design board drawn natively. tools/draftui/extract_boards.py lays every FilmDraft Pro 2027 board out in
// Chrome and writes what it painted as boxes, text and pictures (draftui/boards/<Name>.json + assets/*.png). A Board
// is that list; drawBoard paints it on a Canvas at any zoom, boxes and text natively (ZT Nature), pictures from
// their 2x PNGs, so the screen is the board in the file. Live parts (the program frame, the timeline) are drawn by
// the program over the items it hides through `skip`.
#include <functional>
#include <string>
#include <vector>

#include "draftui/Canvas.h"

namespace draftui {

struct BoardItem {
    enum class Kind { Box, Text, Image } kind = Kind::Box;
    Rect r;
    float opacity = 1;
    // box
    Color fill{0};
    float radius = 0;
    float ringWidth = 0;
    Color ring{0};
    float border[4] = {0, 0, 0, 0};  // top, right, bottom, left
    Color borderColor{0};
    // text
    std::string text;
    float size = 12;
    int weight = 400;
    Color color{0};
    bool mono = false;
    int lines = 1;
    Align align = Align::Leading;
    // image (path relative to the board's folder)
    std::string src;
};

struct Board {
    std::string name, folder;
    float w = 0, h = 0;
    std::vector<BoardItem> items;
    // The first text item whose text is `s` (to find live regions and hit targets by their label), or nullptr.
    const BoardItem* findText(std::string_view s) const;
};

// Reads <folder>/<name>.json. Uses qd::Json (the program or test links its implementation).
qd::Result<Board> loadBoard(const std::string& folder, const std::string& name);

// Paints the board with its top-left at (x, y) in design px, every size multiplied by `zoom`.
// `colors` recolours boxes and text for a theme (ThemeTokens::boardColors); empty = the board's own colours.
void drawBoard(Canvas& canvas, const Board& board, float x, float y, float zoom,
               const std::function<bool(const BoardItem&)>& skip = {},
               const std::function<Color(Color)>& colors = {});

// "#RRGGBBAA" -> Color (0 when it does not parse).
Color parseColor(std::string_view hex);

}  // namespace draftui
