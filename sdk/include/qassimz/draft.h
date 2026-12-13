/*
 * Qassimz Draft - Draft Core engine public API (C ABI)
 * ----------------------------------------------------
 * This header + the QassimzDraftCore shared library (.dll / .dylib / .so) is everything
 * an app (Effect Draft Pro, Motion Draft Pro, Foto Draft, Sound Draft, the hub, plug-ins...) needs. The engine source
 * is never shipped. A C ABI is used on purpose: it is stable across compilers and
 * versions, and can be called from C++, Swift, C#, Rust or Python.
 *
 * Conventions
 *   - Functions returning int: 1 = success, 0 = failure (see qd_last_error()).
 *   - Times are in seconds (double). Internally the engine uses exact rationals.
 *   - Ids (qd_id) are stable across save/load.
 *   - Image buffers are 8-bit RGBA, straight alpha, sRGB.
 */
#ifndef QASSIMZ_DRAFT_H
#define QASSIMZ_DRAFT_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(QD_BUILDING_DLL)
#    define QD_API __declspec(dllexport)
#  else
#    define QD_API __declspec(dllimport)
#  endif
#else
#  define QD_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t qd_id;
typedef struct qd_project qd_project;
typedef struct qd_playback qd_playback;

enum qd_track_type { QD_TRACK_VIDEO = 0, QD_TRACK_AUDIO = 1 };
enum qd_doc_kind { QD_DOC_MOVIE = 0, QD_DOC_MOTION = 1, QD_DOC_PHOTO = 2, QD_DOC_GENERIC = 3, QD_DOC_SOUND = 4 };
enum qd_hit_part {
    QD_HIT_NONE = 0, QD_HIT_RULER, QD_HIT_TRACK_HEADER, QD_HIT_CLIP_BODY,
    QD_HIT_CLIP_LEFT_EDGE, QD_HIT_CLIP_RIGHT_EDGE, QD_HIT_EMPTY
};

typedef struct qd_media_info {
    double duration;
    int has_video, width, height;
    double fps;
    int has_audio, sample_rate, channels;
    char video_codec[32];
    char audio_codec[32];
} qd_media_info;

typedef struct qd_timeline_view {
    int width, height;
    double view_start;        /* seconds at left edge */
    double pixels_per_second; /* zoom */
    double playhead;
    qd_id selected_clip;
} qd_timeline_view;

typedef struct qd_timeline_hit {
    int part;      /* qd_hit_part */
    qd_id track;
    qd_id clip;
    double time;
} qd_timeline_hit;

typedef void (*qd_progress_fn)(double progress, void* user);

/* ---- engine */
QD_API const char* qd_version(void);
QD_API const char* qd_last_error(void);
/* JSON array describing every effect/generator node type (for the Effects panel). */
QD_API const char* qd_node_types_json(void);

/* ---- media */
QD_API int qd_media_probe(const char* path, qd_media_info* out);

/* ---- projects & native documents (.qdmovie .qdmotion .qdphoto .qdraft) */
QD_API qd_project* qd_project_new(const char* name);
QD_API qd_project* qd_project_open(const char* path);
QD_API int qd_project_save(qd_project* p, const char* path, int doc_kind, int collect_media);
QD_API void qd_project_free(qd_project* p);

/* ---- sequences / tracks */
QD_API qd_id qd_sequence_add(qd_project* p, const char* name, int width, int height, int fps_num, int fps_den);
QD_API qd_id qd_sequence_at(qd_project* p, int index);
QD_API double qd_sequence_duration(qd_project* p, qd_id seq);
QD_API qd_id qd_track_add(qd_project* p, qd_id seq, int track_type);

/* ---- clips (every call is undoable) */
QD_API qd_id qd_clip_add_media(qd_project* p, qd_id seq, qd_id track, const char* path,
                               double start, double source_in, double duration /* <=0: whole file */);
QD_API qd_id qd_clip_add_generator(qd_project* p, qd_id seq, qd_id track, const char* graph_json,
                                   double start, double duration, const char* name);
QD_API int qd_clip_remove(qd_project* p, qd_id seq, qd_id clip);
QD_API int qd_clip_move(qd_project* p, qd_id seq, qd_id clip, double new_start, qd_id new_track /* 0 = same */);
QD_API int qd_clip_trim(qd_project* p, qd_id seq, qd_id clip, double new_start, double new_duration);
QD_API qd_id qd_clip_split(qd_project* p, qd_id seq, qd_id clip, double at_time);
/* prop: "position" | "scale" | "anchor" (x,y) | "rotation" | "opacity" (x).
   time < 0 sets the static value, otherwise adds/replaces a keyframe at clip-local time. */
QD_API int qd_clip_set_motion(qd_project* p, qd_id seq, qd_id clip, const char* prop, double x, double y,
                              double time, int ease /* 0 linear, 1 ease in-out, 2 hold */);
QD_API int qd_clip_set_blend(qd_project* p, qd_id seq, qd_id clip, const char* blend_mode);
QD_API int qd_clip_set_volume(qd_project* p, qd_id seq, qd_id clip, double db, double time);
QD_API int qd_clip_set_transition(qd_project* p, qd_id seq, qd_id clip, const char* type, double duration);

/* ---- effects */
QD_API qd_id qd_effect_add(qd_project* p, qd_id seq, qd_id clip, const char* effect_type);
QD_API int qd_effect_remove(qd_project* p, qd_id seq, qd_id clip, qd_id effect);
QD_API int qd_effect_set(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* param,
                         const double* values, int count /* 1 float, 2 vec2, 4 color */, double time);

QD_API int qd_effect_set_string(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* param, const char* value);

/* ---- real-time playback (program monitor). Video renders ahead on its own thread; audio is mixed
   ahead and pulled by your audio device callback, which then drives the clock. Free before the project. */
QD_API qd_playback* qd_playback_create(qd_project* p, qd_id seq, float quality);
QD_API void qd_playback_free(qd_playback* pb);
QD_API void qd_playback_play(qd_playback* pb, double rate);   /* 1, 2, 4, -1, -2 ... (J/K/L) */
QD_API void qd_playback_pause(qd_playback* pb);
QD_API void qd_playback_seek(qd_playback* pb, double seconds);
QD_API void qd_playback_step(qd_playback* pb, int frames);
QD_API void qd_playback_set_range(qd_playback* pb, double in, double out); /* negative = no in/out point */
QD_API void qd_playback_set_loop(qd_playback* pb, int loop);
QD_API void qd_playback_set_quality(qd_playback* pb, float quality);       /* 1, 0.5, 0.25 */
QD_API void qd_playback_set_latency(qd_playback* pb, double seconds);
QD_API int qd_playback_is_playing(qd_playback* pb);
QD_API double qd_playback_position(qd_playback* pb);
/* Current frame as RGBA8 (never blocks). rgba may be NULL to query the size. Returns the frame index or -1. */
QD_API long long qd_playback_frame(qd_playback* pb, uint8_t* rgba, int stride, int* w, int* h);
QD_API size_t qd_playback_pull_audio(qd_playback* pb, float* interleaved, size_t frames);
QD_API const char* qd_playback_stats_json(qd_playback* pb);

/* ---- proxies */
QD_API int qd_proxy_create(qd_project* p, const char* media_path, const char* out_dir, int height, qd_progress_fn progress, void* user);
QD_API void qd_proxy_enable(qd_project* p, int on);
/* Automatic proxies (the performance profile decides which media need one): makes them in the background,
 * one at a time, in `out_dir`, and switches proxies on when the first is ready. Reuses proxies already on
 * disk. Call again after imports. Returns how many files were queued, or -1 on error. Export always reads
 * the original media. */
QD_API int qd_proxies_auto(qd_project* p, const char* out_dir);
/* [{"source": "...", "proxy": "...", "progress": 0.4, "state": "queued|working|done|failed", "error": "",
 *   "manual": false}] */
QD_API const char* qd_proxies_status_json(qd_project* p);
/* Proxy presets (Premiere's ingest presets): [{"id": "h264-720", "name": "H.264 720p", "codec": "h264",
 * "height": 720}, ...]. Codecs: "h264" (.mp4, smallest, GPU encoder when there is one), "prores" (ProRes Proxy
 * .mov) and "dnxhr" (DNxHR LB .mov): all-intra, bigger, the lightest to scrub. */
QD_API const char* qd_proxy_presets_json(void);
/* Settings of the project's proxy service. preset_id: one of qd_proxy_presets_json, or "auto" (H.264 at the
 * size the performance profile picks). automatic: 1 = make proxies for heavy media by themselves (as
 * qd_proxies_auto), 0 = only when asked with qd_proxies_create. Applies to jobs that have not started.
 * Returns 1, or 0 for an unknown preset. */
QD_API int qd_proxies_configure(qd_project* p, const char* out_dir, const char* preset_id, int automatic);
/* {"directory": "...", "preset": "h264-720", "codec": "h264", "height": 720, "automatic": true,
 *  "enabled": true} - enabled = proxies are being used for playback (qd_proxy_enable). */
QD_API const char* qd_proxies_settings_json(qd_project* p);
/* Premiere's "Create Proxies" for selected media: queues each video file in the background with the current
 * preset, whatever its size; a file that has a proxy gets a new one. Returns how many were queued. */
QD_API int qd_proxies_create(qd_project* p, const char* const* media_paths, int count);
/* Stops the running proxy job (its partial file is removed) and drops the queued ones. */
QD_API void qd_proxies_cancel(qd_project* p);
/* Premiere's "Attach Proxies": use a file made elsewhere as the proxy of `media`. Checked first: the same
 * frame rate, the same length (within a frame), the same picture shape, audio if the original has it.
 * Returns 1, or 0 with the reason in qd_last_error(). */
QD_API int qd_proxy_attach(qd_project* p, const char* media_path, const char* proxy_path);
QD_API void qd_proxy_detach(qd_project* p, const char* media_path);
/* The proxy attached to `media`, or "" when none. */
QD_API const char* qd_proxy_for(qd_project* p, const char* media_path);

/* ---- interchange: Premiere XML (.xml), FCPXML (.fcpxml), EDL (.edl), OpenTimelineIO (.otio), .prproj (import) */
QD_API qd_project* qd_project_import(const char* path);
QD_API const char* qd_import_report_json(void); /* report of the last qd_project_import: counts + warnings */
QD_API int qd_sequence_export_interchange(qd_project* p, qd_id seq, const char* path);

/* ---- stills: render one frame to .png/.jpg/.tif/.webp/.exr/.psd (bit_depth 8 or 16 for png/tif) */
QD_API int qd_frame_export_image(qd_project* p, qd_id seq, double time, const char* path, int bit_depth);

/* ---- text & colour */
QD_API const char* qd_fonts_json(void);        /* installed font families */
QD_API const char* qd_color_spaces_json(void); /* [{id,name}] for the Color Space Transform effect */

/* ---- history */
QD_API int qd_undo(qd_project* p);
QD_API int qd_redo(qd_project* p);
QD_API const char* qd_undo_name(qd_project* p);

/* ---- rendering (program monitor + timeline panel) */
/* Pass rgba = NULL to query the size. quality: 1 full, 0.5 half, 0.25 quarter. */
QD_API int qd_render_frame(qd_project* p, qd_id seq, double time, float quality,
                           uint8_t* rgba, int stride, int* out_w, int* out_h);
QD_API int qd_render_timeline(qd_project* p, qd_id seq, const qd_timeline_view* view, uint8_t* rgba, int stride);
QD_API int qd_timeline_hit_test(qd_project* p, qd_id seq, const qd_timeline_view* view, int x, int y,
                                qd_timeline_hit* out);

/* ---- export */
QD_API int qd_export(qd_project* p, qd_id seq, const char* path, int crf, qd_progress_fn progress, void* user);
/* codec: "h264", "hevc", "av1" (best encoder here, GPU first unless hardware = 0) or an exact FFmpeg
 * encoder name. allow_gpl = 0 for closed commercial builds (never libx264/libx265).
 * encoder_out (optional, >= 32 bytes): the encoder that was used. */
QD_API int qd_export_ex(qd_project* p, qd_id seq, const char* path, const char* codec, int crf, int hardware,
                        int allow_gpl, char* encoder_out, int encoder_out_size, qd_progress_fn progress, void* user);

/* ---- hardware acceleration */
/* 1 = Auto (default): per kind of stream, whichever of the CPU and the GPU decoder measured faster on this
 * machine (see qd_decode_calibration_json); 2 = always try the GPU; 0 = always the CPU. Applies to files
 * opened afterwards. */
QD_API void qd_set_hardware_decoding(int mode);
/* Auto's per-machine decode choices: [{"key": "hevc 2160p 10-bit 4:2:0 d3d11va", "gpu": false, "cpuFps": 33,
 * "gpuFps": 11}]. Each kind of stream is measured once (CPU vs GPU decoder) and remembered for this machine. */
QD_API const char* qd_decode_calibration_json(void);
/* Forget them: the next files of each kind are measured again (after a driver update, say). */
QD_API void qd_decode_calibration_reset(void);
/* {"decode": ["d3d11va", ...], "encode": ["h264_amf", ...]} - what works on this machine. */
QD_API const char* qd_hardware_info_json(void);
/* {"machine": {...cores, RAM, GPU, codecs}, "profile": {...}} - the adaptive settings Draft Core picked for
 * this computer: tier, playback resolution budget, parallel frames, frame cache, automatic proxies. */
QD_API const char* qd_performance_profile_json(void);

/* ---- interop: Adobe Photoshop */
/* Opens a .psd/.psb and composites its layers. rgba = NULL to query size. */
QD_API int qd_psd_render(const char* path, uint8_t* rgba, int stride, int* out_w, int* out_h, int* out_layers);
/* JSON description of the PSD layers (name, bounds, opacity, blend, visible). Valid until next call. */
QD_API const char* qd_psd_layers_json(const char* path);

/* ---- GPU (Vulkan: NVIDIA / AMD / Intel / Apple via MoltenVK) */
/* JSON array of adapters: [{index,name,vendor,api,discrete,software,memoryMB}] */
QD_API const char* qd_gpu_list_json(void);
QD_API int qd_gpu_select(int index /* -1 = best */);
/* backend: 0 = auto, 1 = CPU only, 2 = GPU only */
QD_API int qd_render_set_backend(qd_project* p, int backend);
QD_API const char* qd_render_backend_name(qd_project* p);

/* ---- audio effects (clip or track; pass clip = 0 to target the track) */
QD_API qd_id qd_audio_effect_add(qd_project* p, qd_id seq, qd_id track, qd_id clip, const char* type);
QD_API int qd_audio_effect_set(qd_project* p, qd_id seq, qd_id track, qd_id clip, qd_id effect,
                               const char* param, double value, double time);

/* ---- Draft Link: live clip from another Qassimz Draft document (.qdmotion in .qdmovie...) */
QD_API qd_id qd_clip_add_linked(qd_project* p, qd_id seq, qd_id track, const char* document_path,
                                qd_id linked_sequence /* 0 = first */, double start);

/* ---- Nested sequences and speed */
/* Place another sequence of the same project as one clip. Refuses a sequence that would contain itself. */
QD_API qd_id qd_clip_add_nested(qd_project* p, qd_id seq, qd_id track, qd_id nested_sequence, double start);
/* Premiere's "Nest": moves the clips into a new sequence and puts one nested clip in their place.
 * Returns the nested clip id; its sequence is listed by qd_sequence_at like any other. */
QD_API qd_id qd_clips_nest(qd_project* p, qd_id seq, const qd_id* clips, int count, const char* name /* NULL = auto */);
/* Speed/Duration. percent: 100 = normal, 50 = half speed (twice as long), 200 = double speed (0.01% steps).
 * The source range is kept, so the clip's duration changes. ripple: shift later clips on the track. */
QD_API int qd_clip_set_speed(qd_project* p, qd_id seq, qd_id clip, double percent, int reverse, int maintain_pitch,
                             int ripple);

/* Time remapping: n speed keys at clip-local times (seconds), speed in percent (100 = normal, 0 = freeze,
 * negative = backwards); ramp[i] != 0 ramps linearly to key i+1. n = 0 removes time remapping. */
QD_API int qd_clip_set_time_remap(qd_project* p, qd_id seq, qd_id clip, const double* times, const double* speed_percent,
                                  const int* ramp, int n);
/* Freeze the frame at timeline time `at` for `length` seconds (the clip gets longer). */
QD_API int qd_clip_insert_frame_hold(qd_project* p, qd_id seq, qd_id clip, double at, double length, int ripple);
/* 0 = frame sampling, 1 = frame blending, 2 = optical flow (in-betweens for slow motion / frame-rate changes). */
QD_API int qd_clip_set_frame_interpolation(qd_project* p, qd_id seq, qd_id clip, int mode);

/* ---- Scopes and loudness */
/* Engine-drawn scope of the frame at `time`: kind = "waveform", "parade", "rgb", "vectorscope" or "histogram".
 * rgba: width x height (the vectorscope is square: min(width, height)), straight alpha. */
QD_API int qd_render_scope(qd_project* p, qd_id seq, double time, const char* kind, int width, int height,
                           uint8_t* rgba, int stride);
typedef struct qd_loudness {
    double integrated;      /* LUFS (BS.1770-4 gated) */
    double range;           /* LU (EBU Tech 3342) */
    double true_peak;       /* dBTP */
    double sample_peak;     /* dBFS */
    double max_momentary;   /* LUFS */
    double max_short_term;  /* LUFS */
    double seconds;
} qd_loudness;
/* Loudness of the mix over [start, end); end <= start measures to the end of the sequence. */
QD_API int qd_sequence_measure_loudness(qd_project* p, qd_id seq, double start, double end, qd_loudness* out);

/* ---- JSON bridge for HTML interfaces (home screen, splash, web panels, the hub)
 * request:  {"id": 7, "method": "timeline.get", "params": {...}}
 * response: {"id": 7, "result": {...}}  or  {"id": 7, "error": "..."}
 * permissions: comma separated grants from the panel manifest ("project.read,project.write,...").
 * p may be NULL for methods that need no project (engine.*, effects.*, workspace.*, hub.*).
 * The returned string is valid until the next call on the same thread. */
QD_API const char* qd_bridge_call(qd_project* p, const char* request_json, const char* permissions);

/* ---- hub (installer / updater logic) */
QD_API const char* qd_hub_plan(const char* installed_json, const char* feed_json, const char* channel,
                               const char* wanted_csv);
QD_API int qd_sha256_file(const char* path, char out_hex[65]);

#ifdef __cplusplus
}
#endif
#endif /* QASSIMZ_DRAFT_H */
