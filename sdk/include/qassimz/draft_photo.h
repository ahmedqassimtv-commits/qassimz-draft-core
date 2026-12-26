/*
 * EffectDraft Suite - Draft Core public API: photo documents (FotoDraft, DrawDraft)
 * ----------------------------------------------------------------------------------
 * Included by draft.h. The same functions, compiled to WebAssembly, are what FotoDraft on the web runs on, so a
 * document behaves the same in both.
 *
 * A document is changed by naming a command and giving its values as JSON (qd_photo_do), which is what menus,
 * shortcuts and recorded actions hold. Only what follows the pointer - strokes, transforms, the picture on screen -
 * has functions of its own. Strings returned stay valid until the next qd_photo_* call on the same thread.
 */
#ifndef QASSIMZ_DRAFT_PHOTO_H
#define QASSIMZ_DRAFT_PHOTO_H

#include <stdint.h>

#ifndef QD_API
#  if defined(__wasm__)
#    define QD_API __attribute__((used, visibility("default")))
#  elif defined(_WIN32) && defined(QD_BUILDING_DLL)
#    define QD_API __declspec(dllexport)
#  elif defined(_WIN32)
#    define QD_API __declspec(dllimport)
#  else
#    define QD_API __attribute__((visibility("default")))
#  endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct qd_photo qd_photo;

enum qd_photo_ink {
    QD_INK_PAINT = 0, QD_INK_ERASE, QD_INK_CLONE, QD_INK_DODGE, QD_INK_BURN, QD_INK_SATURATE, QD_INK_DESATURATE,
    QD_INK_BLUR, QD_INK_SHARPEN,
    QD_INK_PATTERN,    /* a pattern, by its id in the brush's "pattern" */
    QD_INK_HISTORY,    /* the layer as it was at history.source, or when the document was opened */
    QD_INK_SMUDGE, QD_INK_MIX,
    QD_INK_HEAL,       /* as QD_INK_CLONE, and at the end it takes on the light of the place */
    QD_INK_SPOT,       /* what was painted over is made again from what is round it, at the end */
    QD_INK_REPLACE,    /* the colour changes where it is like the one under the middle of the tip */
    QD_INK_BACKDROP    /* the same is erased */
};
typedef struct qd_photo_brush {
    float size;       /* document pixels across */
    float hardness, opacity, flow;  /* 0..1 */
    float spacing;    /* of the size; 0 = automatic */
    int pressure_size, pressure_flow;
} qd_photo_brush;
typedef struct qd_photo_view {
    double zoom;      /* screen pixels per document pixel */
    double x, y;      /* the document's corner on screen */
    int width, height;
    int ants;         /* the selection's outline, moved along by this many pixels; -1 = not drawn */
    float ants_scale; /* 1 at 96 DPI */
} qd_photo_view;

/* 1 = done, 0 = not, and why: */
QD_API const char* qd_photo_last_error(void);

/* background: "#RRGGBB", or "" for a clear first layer. */
QD_API qd_photo* qd_photo_new(int width, int height, const char* background);
QD_API void qd_photo_free(qd_photo* doc);

/* Runs a command; args is a JSON object or NULL. See qd_photo_commands_json for the names. */
QD_API int qd_photo_do(qd_photo* doc, const char* command, const char* args_json);
QD_API const char* qd_photo_commands_json(void);
QD_API const char* qd_photo_adjustments_json(void);
QD_API const char* qd_photo_filters_json(void);  /* the filters of the command filter.run, their values and limits */
QD_API const char* qd_photo_patterns_json(void); /* the patterns known: [{"id","name","width","height"}], the program's own first */
QD_API const char* qd_photo_effects_json(void);  /* the layer effects there are, their values and limits */
/* Sizes, layers (top first), what is selected, the history. */
QD_API const char* qd_photo_json(qd_photo* doc);
QD_API int qd_photo_mark_saved(qd_photo* doc);
/* A copy of the document as it is now, without its history, that another thread may save while this one is worked on.
 * It shares the pixels, so it costs next to nothing. When the save worked, tell the document which history step it was
 * (historyIndex of qd_photo_json at the time). Free the copy with qd_photo_free. */
QD_API qd_photo* qd_photo_snapshot(qd_photo* doc);
QD_API int qd_photo_mark_saved_at(qd_photo* doc, int history_index);
/* The document as it was opened (or begun), to look at beside what became of it. Free it with qd_photo_free. */
QD_API qd_photo* qd_photo_opened(qd_photo* doc);
/* x, y, width, height of what a layer covers, in pixels of the picture; width 0 = nothing. */
QD_API int qd_photo_layer_bounds(qd_photo* doc, uint32_t layer, int bounds[4]);
/* How many steps are kept: 50 unless this says another number, 1 to 1000. */
QD_API int qd_photo_history_limit(qd_photo* doc, int steps);
/* Pixels an inch, without a history step: for a document that was just made. */
QD_API int qd_photo_start_resolution(qd_photo* doc, float ppi);

/* A new layer with these straight RGBA pixels (width * 4 bytes a row). One history step. */
QD_API int qd_photo_add_pixels(qd_photo* doc, const char* name, const uint8_t* rgba, int x, int y, int width, int height);

/* The same without a history step, for a picture that is then moved and sized (qd_photo_transform_begin ... end, which
 * makes the step; the command history.revert takes the picture away again). onto: a layer the picture is put on, seen
 * only where that layer is, or inside it when it is a group; 0 = above the active one. Returns the new layer, 0 = not. */
QD_API uint32_t qd_photo_place(qd_photo* doc, uint32_t onto, const char* name, const uint8_t* rgba, int x, int y, int width, int height);

/* A stroke, from pointer down to pointer up; the history gets one step called `label`. For QD_INK_CLONE the colour
 * comes from (clone_dx, clone_dy) further away. */
QD_API int qd_photo_stroke_begin(qd_photo* doc, int ink, const qd_photo_brush* brush, const char* colour, float x, float y, float pressure, float clone_dx, float clone_dy);
QD_API int qd_photo_stroke_to(qd_photo* doc, float x, float y, float pressure);
QD_API int qd_photo_stroke_end(qd_photo* doc, const char* label);

/* The same with a whole brush: brush_json holds what the Brush Settings panel can say (qd_photo_brushes_json lists the
 * program's own as examples; what is left out is as it is for a plain round brush), and the pen says how it is held.
 * NULL for the pen: a mouse. */
typedef struct qd_photo_pen {
    float pressure;   /* 0..1 */
    float tilt;       /* 0 upright .. 1 lying down */
    float leaning;    /* which way it leans, degrees against the clock */
    float turn;       /* round its own axis, degrees */
    float wheel;      /* 0..1 */
} qd_photo_pen;
QD_API int qd_photo_stroke_start(qd_photo* doc, int ink, const char* brush_json, const char* colour, float x, float y, const qd_photo_pen* pen, float clone_dx, float clone_dy);
QD_API int qd_photo_stroke_pen(qd_photo* doc, float x, float y, const qd_photo_pen* pen);
/* The pointer stands still. A brush that builds up (an airbrush) goes on painting there; call it some 30 times a second. */
QD_API int qd_photo_stroke_hold(qd_photo* doc);

/* The brushes the program comes with: [{"name", "group", "brush": {...}}]. */
QD_API const char* qd_photo_brushes_json(void);
/* The pictures brushes are tipped with that are known now: [{"id", "name", "width", "height"}]. */
QD_API const char* qd_photo_tips_json(void);
/* A stroke of a brush as the panels show it: width * height bytes, how much of each pixel it covers. */
QD_API int qd_photo_brush_preview(const char* brush_json, int width, int height, uint8_t* cover);
/* One mark of its tip, as large as fits. */
QD_API int qd_photo_brush_mark(const char* brush_json, int width, int height, uint8_t* cover);
/* What is selected, or the whole picture, becomes a tip: dark paints, white does not. Returns its id and size as JSON,
 * {"id", "width", "height"}, or "" when there is nothing to take. */
QD_API const char* qd_photo_brush_define(qd_photo* doc, const char* name);

/* Moves the selected layers through a matrix (x' = a*x + c*y + e, y' = b*x + d*y + f), always from where they were
 * at begin. end with keep = 0 puts them back. */
QD_API int qd_photo_transform_begin(qd_photo* doc);
QD_API int qd_photo_transform_to(qd_photo* doc, double a, double b, double c, double d, double e, double f);
QD_API int qd_photo_transform_end(qd_photo* doc, int keep, const char* label);
/* With something selected on one layer of pixels only that is moved. how: 0 so; 1 and it stays where it was as well;
 * 2 the selection itself and no pixel. The box is what is moved, as it was: x, y, width, height. */
QD_API int qd_photo_transform_begin_as(qd_photo* doc, int how);
QD_API int qd_photo_transform_box(const qd_photo* doc, double box[4]);
/* Moves it in ways a matrix has no place for. `bend`: {"box": [x, y, w, h], "at": [a..f], "corners": [8 numbers, in the box
 * from 0 to 1: left top, right top, right bottom, left bottom], "warp": {"style", "bend", "across", "down", "upright"} or
 * "across": [splits], "down": [splits], "mesh": [points, (3 * parts + 1) each way]}. First the warp, then the corners, then "at". */
QD_API int qd_photo_transform_bend(qd_photo* doc, const char* bend);
/* `count` places through such a bend, or with back the way they came from; x and y after one another. */
QD_API int qd_photo_bend_at(const char* bend, int back, const double* from, int count, double* to);
/* The bend with its mesh changed: {"split": "upright" | "level" | "both", "x", "y"} at a place of the box from 0 to 1;
 * {"join": "upright" | "level", "which"}; {"parts": [across, down]}, a new one that keeps the look of the old. */
QD_API const char* qd_photo_bend_mesh(const char* bend, const char* how);
/* The net the last Puppet Warp or Perspective Warp of this document went through: {"cols", "rows", "to": [x, y ...],
 * "from": [x, y of its first corner as it was, how large a cell was each way], "cells": [0 or 1 ...]}; "" when there was none. */
QD_API const char* qd_photo_net(const qd_photo* doc);

/* The graphics card helps with drawing and with the filters that take long, wherever that pays and there is one: ask for
 * the device first (qd_gpu_prepare, which returns at once). 0: the processor alone. The pixels of a saved or exported
 * picture are always put together by the processor. Not in the web module. qd_photo_card_json: {"on", "working", "flattened", "filtered", "refused"},
 * and "name", "memoryMB" and "software" of the device once there is one. */
QD_API void qd_photo_use_card(int on);
QD_API const char* qd_photo_card_json(void);

/* The picture on screen: view.width * view.height straight RGBA, clear outside the document. */
QD_API int qd_photo_draw(qd_photo* doc, const qd_photo_view* view, uint8_t* rgba);
/* The same, when rgba still holds what this document's last draw or redraw put in it: only what changed since is written,
 * so a brush costs what it touched. at (may be NULL) receives x, y, width, height of that part; width 0 = nothing. */
QD_API int qd_photo_redraw(qd_photo* doc, const qd_photo_view* view, uint8_t* rgba, int at[4]);
QD_API int qd_photo_thumbnail(qd_photo* doc, uint32_t layer, int mask, int width, int height, uint8_t* rgba);
/* A part of the flattened picture, straight RGBA. */
QD_API int qd_photo_pixels(qd_photo* doc, int x, int y, int width, int height, uint8_t* rgba);
/* What Copy takes: the selected pixels of the active layer, or with merged = 1 of the whole picture. at receives
 * x, y, width, height; call with rgba = NULL first to learn them. */
QD_API int qd_photo_copy(qd_photo* doc, int merged, int at[4], uint8_t* rgba);
/* The topmost visible layer with something at this point; 0 = none. */
QD_API uint32_t qd_photo_layer_at(qd_photo* doc, float x, float y);

#if !defined(__wasm__)
/* Files (desktop): .ftd .psd .psb and every picture the engine reads. What a format could not hold is in
 * qd_photo_notes_json, a list of sentences. */
QD_API qd_photo* qd_photo_open(const char* path_utf8);
QD_API int qd_photo_save(qd_photo* doc, const char* path_utf8, int quality);
QD_API const char* qd_photo_notes_json(qd_photo* doc);
/* Filter plug-ins made for Photoshop (.8bf; Windows). `folders`: ["..."], beside the ones where their makers put them.
 * Nothing of a file is run to list it. Each: {"path", "name", "category", "entry", "takes"}, and "why" when it cannot run. */
QD_API const char* qd_photo_plugins_json(const char* folders);
/* One of them at work on the active layer, in a process of its own (qd-8bf-host.exe, beside the program). `plugin`: one of
 * the list; `options`: {"title", "fore": [r, g, b], "back", "window": [x, y, w, h] on the screen, "silent": without its
 * window, as it was left the last time}. The document may not change until it is applied. */
typedef struct qd_photo_plugin qd_photo_plugin;
QD_API qd_photo_plugin* qd_photo_plugin_start(qd_photo* doc, const char* plugin, const char* options);
QD_API int qd_photo_plugin_again(qd_photo_plugin* run, qd_photo* doc, const char* options);  /* after it ended, in the same process */
QD_API int qd_photo_plugin_state(qd_photo_plugin* run, int* percent);  /* 0 working, 1 done, 2 cancelled, -1 failed: qd_photo_last_error */
QD_API int qd_photo_plugin_apply(qd_photo_plugin* run, qd_photo* doc);  /* once, after 1: one step, by the plug-in's name */
QD_API void qd_photo_plugin_cancel(qd_photo_plugin* run);
QD_API void qd_photo_plugin_close(qd_photo_plugin* run);  /* ends the process too */
/* The Raw window. A layer's pixels are held while its window is open; `settings` is what the command "filter.raw" takes as
 * "raw": {"values": {"exposure": 0.5, ...}, "curves", "masks", "fixes", "look", "tables", "guides", "fit", ...}. */
typedef struct qd_photo_raw qd_photo_raw;
QD_API const char* qd_photo_raw_values_json(void);  /* {"whole": [{"id", "label", "panel", "group", "min", "max", "start", "unit", "digits"}], "mask": [...], "looks": [{"group", "name"}]} */
QD_API qd_photo_raw* qd_photo_raw_open(qd_photo* doc);  /* NULL: qd_photo_last_error says why */
/* Smart objects. What one holds is a document of its own: open it, change it as any other and put it back; every copy of the
 * layer shows it, as one step. `stage`: what the windows of the filters are given is the object under that one of its filters. */
QD_API qd_photo* qd_photo_smart_open(qd_photo* doc, uint32_t layer);  /* NULL: qd_photo_last_error says why; free it as any other */
QD_API int qd_photo_smart_put(qd_photo* doc, uint32_t layer, qd_photo* inside);
QD_API int qd_photo_smart_replace(qd_photo* doc, uint32_t layer, const char* path);  /* by a file, in the same place */
QD_API int qd_photo_smart_place(qd_photo* doc, const char* path, double x, double y);  /* a file as a new one round a point, as large as it is; as with qd_photo_place, the transform after it makes the step */
QD_API void qd_photo_smart_stage(qd_photo* doc, int below);        /* -1: under all of them, as it is */
/* The Filter Gallery: `effects` is what the command "filter.gallery" takes: {"effects": [{"type", its values, "on"}], "front",
 * "back", "seed"}, the first of them on the layer and each on the one before. Draws a part of the layer as they leave it. */
QD_API int qd_photo_gallery_area(qd_photo* doc, int at[4]);  /* 0: qd_photo_last_error says why */
QD_API int qd_photo_gallery_draw(qd_photo* doc, const char* effects, int x, int y, int w, int h, uint8_t* rgba);
/* The Liquify window: the picture of a layer read through a net that every stroke bends. `stroke` is one of what the command
 * "filter.liquify" takes as "strokes": {"tool", "size", "density", "pressure", "rate", "pin", "points": [x, y, seconds, ...]}. */
typedef struct qd_photo_liquid qd_photo_liquid;
QD_API qd_photo_liquid* qd_photo_liquid_open(qd_photo* doc);  /* NULL: qd_photo_last_error says why */
QD_API void qd_photo_liquid_close(qd_photo_liquid* net);
QD_API void qd_photo_liquid_area(const qd_photo_liquid* net, int at[4]);
QD_API int qd_photo_liquid_begin(qd_photo_liquid* net, const char* stroke);  /* without points; one that is of all of it is done at once */
QD_API int qd_photo_liquid_to(qd_photo_liquid* net, double x, double y, double seconds);
QD_API int qd_photo_liquid_undo(qd_photo_liquid* net, int steps);  /* back by so many strokes, or forth when it is below nought; 0: there are none */
QD_API const char* qd_photo_liquid_strokes(qd_photo_liquid* net);  /* for the command */
QD_API int qd_photo_liquid_load(qd_photo_liquid* net, const char* strokes);  /* in place of those there are */
QD_API int qd_photo_liquid_draw(qd_photo_liquid* net, double x, double y, double scale, int w, int h, int show, int colour, uint8_t* rgba);  /* show: 1 with what is frozen, in 0xRRGGBB; 2 as it was before */
QD_API int qd_photo_liquid_net(qd_photo_liquid* net, double x, double y, double by[3]);  /* how far away what is here comes from, and how frozen it is */
/* The file of a camera: DNG, CR2, NEF, ARW, RW2, ORF, PEF. Its light is kept as the sensor saw it, so what was over white
 * and what was in the dark can be brought back; "white": {"kelvin", "tint"} among the settings is the light it was taken in. */
QD_API int qd_photo_is_raw(const char* path);                     /* by its name */
QD_API qd_photo_raw* qd_photo_raw_open_file(const char* path);    /* takes a second or more; any thread. NULL: qd_photo_last_error says why */
QD_API const char* qd_photo_raw_camera_json(const qd_photo_raw* raw);  /* {"maker", "model", "lens", "taken", "iso", "shutter", "aperture", "focal", "kelvin", "tint"}; {} for a layer */
QD_API qd_photo* qd_photo_raw_make(qd_photo_raw* raw, const char* settings, const char* name);  /* a document of what the settings make of it */
QD_API void qd_photo_raw_close(qd_photo_raw* raw);
QD_API void qd_photo_raw_area(const qd_photo_raw* raw, int at[4]);  /* x, y, w, h in the document */
/* `w` x `h` pixels of it from x, y of the document, `scale` of them to one of the document's: straight RGBA. `show`: 1 + the
 * mask to lay over it, 0, -1 for what is made sharper, -100 - n (n to 100) for small spots. `counts` (may be NULL): 768 numbers, how often red, green and blue have each value. */
QD_API int qd_photo_raw_draw(qd_photo_raw* raw, const char* settings, double x, double y, double scale, int w, int h, int show, uint8_t* rgba, uint32_t* counts);
/* What the picture says by itself: "auto" and "upright" ({"how": "auto" | "level" | "vertical" | "full" | "guided" | "off"}) give
 * `settings` back with their values in it, "neutral" ({"x", "y"}) with the balance that makes that place grey; "colour"
 * ({"x", "y"}) gives {"rgb": [0..1], "hsl": [0..1]} of the picture as `settings` make it; "under" and "over"
 * ({"points": [x, y, ...]}) points of the result in the picture as it was, and back; "place" ({"index"}) how far away
 * mended place `index` takes from, [x, y]. */
QD_API const char* qd_photo_raw_ask(qd_photo_raw* raw, const char* what, const char* settings, const char* args);
/* Where the letters of a text layer lie, in the document, turned and bent as the text is: {"frame": the block's corners,
 * "more": not all of it fits its box, "vertical", "lines": [{"begin", "end": letters counted as code points, "rtl", "base":
 * [x0, y0, x1, y1] along the baseline, "carets": the same four for the caret before each letter and after the last,
 * "cells": four corners of each letter's place}]}. */
QD_API const char* qd_photo_text_json(qd_photo* doc, uint32_t layer);
/* The styles a family has: [["Bold", 700, 0 upright or 1 italic], ...]. */
QD_API const char* qd_photo_font_styles_json(const char* family);
/* What a font has: {"glyphs": [[glyph, letter or 0, "name"]], "features": ["liga", ...]}. */
QD_API const char* qd_photo_font_json(const char* family, int weight, int italic);
/* The other shapes its font has for a letter of a text layer: [{"feature", "glyph"}], the one it has now first. */
QD_API const char* qd_photo_alternates_json(qd_photo* doc, uint32_t layer, unsigned letter);
/* One glyph, width * height bytes: how much of each pixel it covers. */
QD_API int qd_photo_glyph(const char* family, int weight, int italic, unsigned glyph, int width, int height, uint8_t* cover);
/* Photoshop's brush files (.abr). Reading gives {"brushes": [{"name", "group", "brush"}], "notes": ["..."]}, or "" when it
 * is none; the tips and patterns it holds are known from then on. Writing takes such a list. */
QD_API const char* qd_photo_brushes_read(const char* path_utf8);
QD_API int qd_photo_brushes_write(const char* path_utf8, const char* brushes_json);
#endif

#ifdef __cplusplus
}
#endif
#endif
