// DraftUI boards: a drawing list made by tools/draftui/extract_boards.py loads with every field, and (Windows) draws
// its boxes, rings and text where the board has them.
#include <functional>
#include <string>

#include "draftui/Board.h"

using namespace draftui;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define DBTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define DBCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

DBTEST(draftui_board_loads_its_drawing_list) {
    DBCHECK(parseColor("#f0a34aff") == rgb(0xF0A34A));
    DBCHECK(parseColor("#ffffff14") == rgba(0xFFFFFF14));
    DBCHECK(parseColor("nope").rgba == 0);
    auto b = loadBoard(QD_SOURCE_DIR "/tests/media/draftui", "Sample");
    DBCHECK(b.ok());
    if (!b) return;
    DBCHECK(b->w == 200 && b->h == 100 && b->items.size() == 5);
    const BoardItem& pill = b->items[1];
    DBCHECK(pill.kind == BoardItem::Kind::Box && pill.radius == 12 && pill.fill == rgb(0xF0A34A));
    const BoardItem& field = b->items[2];
    DBCHECK(field.ringWidth == 1.5f && field.ring == rgb(0xF0A34A) && field.border[2] == 1);
    const BoardItem* t = b->findText("Export");
    DBCHECK(t && t->weight == 600 && t->align == Align::Center && t->color == rgb(0x1C1206));
    DBCHECK(b->items[4].lines == 2 && b->items[4].opacity == 0.5f);
    DBCHECK(!loadBoard(QD_SOURCE_DIR "/tests/media/draftui", "Missing").ok());
}

#ifdef _WIN32
DBTEST(draftui_board_draws_where_the_board_says) {
    auto b = loadBoard(QD_SOURCE_DIR "/tests/media/draftui", "Sample");
    auto made = Canvas::create(400, 200, Scale(2.0f));
    DBCHECK(b.ok() && made.ok());
    if (!b || !made) return;
    Canvas& c = **made;
    DBCHECK(c.loadFonts(QD_DRAFTUI_FONTS).ok());
    c.begin();
    c.clear(rgb(0x000000));
    drawBoard(c, *b, 0, 0, 1.0f);
    DBCHECK(c.end().ok());
    DBCHECK(c.pixel(3, 3) == rgb(0x1E1E1E));       // the board's background
    DBCHECK(c.pixel(40, 44) == rgb(0xF0A34A));     // inside the amber pill (design 20, 22 at 200 %)
    DBCHECK(c.pixel(201, 44) == rgb(0xF0A34A));    // the field's amber ring, left edge
    DBCHECK(c.pixel(260, 44) == rgb(0x111111));    // the field's inside
    int text = 0;
    for (int y = 100; y < 164; ++y)
        for (int x = 20; x < 260; ++x)
            if (c.pixel(x, y).r() > 0x40) ++text;
    DBCHECK(text > 100);  // the wrapped grey text was drawn
}
#endif
