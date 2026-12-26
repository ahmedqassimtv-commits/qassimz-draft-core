/*
 * EffectDraft Suite - Draft Core engine public API (C ABI)
 * ----------------------------------------------------
 * This header + the EffectDraftCore shared library (.dll / .dylib / .so) is everything
 * an app (FilmDraft Pro 2027, MotionDraft Pro, FotoDraft, AudioDraft, EffectDraft Suite, plug-ins...) needs. The engine source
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

/* Photo documents: qd_photo_* */
#include "draft_photo.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t qd_id;
typedef struct qd_project qd_project;
typedef struct qd_playback qd_playback;
typedef struct qd_audio_output qd_audio_output;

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

/* ---- the interface's own documents (preferences, theme, recent list, workspaces, shortcut sets, the account
   record). Writes the whole file in one step - a temp file beside the target, flushed to disk, then replaced - so a
   crash, a power cut or a full disk leaves the old file or the new one and never half of either. Returns 1, or 0
   with qd_last_error() naming the path and the reason. The interface owns these files, so it uses this instead of
   writing them itself. */
QD_API int qd_file_write_atomic(const char* path, const char* data, int size);

/* ---- crash recovery (unsaved work survives a crash, a kill or a power cut)
   Projects are saved crash-safely (temp file + flush + one-step replace). While a project has unsaved edits the
   app calls qd_recovery_snapshot (debounced after each edit) with a key that is stable while the project is open
   (its path, or a unique id when untitled). Saving or discarding calls qd_recovery_done. A session that ends any
   other way leaves its snapshots for the next launch: qd_recovery_pending_json lists them. */
QD_API int qd_recovery_open(const char* directory);   /* once per process; 1 ok */
/* Closes the folder opened by qd_recovery_open (the app is closing); records not done stay for the next launch,
 * and another folder may be opened after. */
QD_API void qd_recovery_close(void);
QD_API int qd_recovery_snapshot(qd_project* p, const char* key, const char* project_path /* "" untitled */);
QD_API int qd_recovery_done(const char* key);         /* saved, or changes discarded */
/* [{"key","project","name","time"}] left by an earlier session, newest first ("[]" when none). */
QD_API const char* qd_recovery_pending_json(void);
QD_API qd_project* qd_recovery_restore(const char* key); /* the record stays open until qd_recovery_done */

/* ---- crash reports (Windows): an unhandled crash anywhere in the process writes a minidump and a text report
   (stack, memory, recent log lines) into `directory`, keeping the newest `keep` pairs. Prepared up front so the
   crash path itself allocates nothing. Returns 0 with qd_last_error() on other platforms. */
QD_API int qd_crash_reports_enable(const char* directory, const char* file_prefix, int keep);
QD_API void qd_crash_reports_disable(void);

/* ---- isolated media decoding (Windows): untrusted files are opened first in a separate worker process that
   runs in an AppContainer, is verified against the digest this build pinned before every launch, loads only its
   pinned codec libraries and receives nothing but the one file and an output buffer. A file that crashes or hangs
   the worker fails that request only; the worker is restarted and the program keeps running. */
enum qd_sandbox_verdict {
    QD_SANDBOX_OK = 0,          /* decoded: png holds the first frame */
    QD_SANDBOX_UNSUPPORTED = 1, /* read safely, not a kind of file the worker decodes yet */
    QD_SANDBOX_REJECTED = 2,    /* refused: not a local regular file, a link, too large, malformed answer */
    QD_SANDBOX_CRASHED = 3,     /* the worker died or hung on this file: treat the file as dangerous */
    QD_SANDBOX_UNAVAILABLE = 4  /* no isolated worker (not Windows, not started, failed verification) */
};
typedef struct qd_sandbox_frame {
    int verdict;                /* qd_sandbox_verdict */
    const char* reason;         /* the worker's or the supervisor's words; "" when ok */
    int width, height;
    const unsigned char* png;   /* PNG bytes; valid until the next qd_sandbox_first_frame on this thread */
    int png_size;
} qd_sandbox_frame;
/* ---- Sign-in (docs/ACCOUNT_API.md). FilmDraft Pro 2027 is free; a signed-in account opens it. ----
 * qd_account_device_id: this computer's id as the account server sees it (a hash of the machine's id, 64 hex).
 * qd_account_session_json: checks a session the server sent (its JSON and base64 Ed25519 signature): signed by
 *   the account server, for this computer. Returns {"ok":true,"user","email","name","issued","banned"} or
 *   {"ok":false,"error"}. Until the server's key is in the build every session is refused.
 * qd_account_gate: what the app may do with the session it holds (issued 0 = none): 0 open, 1 sign in, 2 check in
 *   with the server (more than 7 days from the server's issue time to the latest time this computer's clock has
 *   shown, `high_water`, which the app keeps: a clock set back neither locks nor adds days), 3 banned. */
QD_API int qd_account_device_id(char* out, int capacity);
QD_API const char* qd_account_session_json(const char* payload, const char* signature_base64);
QD_API int qd_account_gate(long long issued, int session_banned, long long now, long long high_water, long long last_seen,
                           int device_banned);
QD_API int qd_sandbox_start(const char* state_directory); /* once per process; 1 = worker verified and running */
QD_API const char* qd_sandbox_status_json(void);         /* {"running","state","restarts","pid","last_error"} */
QD_API int qd_sandbox_first_frame(const char* path, qd_sandbox_frame* out); /* returns the verdict */
QD_API void qd_sandbox_stop(void);

/* ---- plugins (stage 7). Video effect plugins built against the qcore plugin ABI become effect nodes
   "plugin.<id>". Call qd_plugins_scan at start-up, before any rendering. Plugins run in this process:
   load only plugins you trust. Adobe effect modules (.aex/.prm) are described, never loaded. */
/* The opening screen's line: told is called with the name of every effect (qd_node_types_json, qd_effects_scan), plug-in
 * (qd_plugins_scan) and font (qd_fonts_json) as this thread loads it. NULL stops it. It must not load anything itself. */
QD_API void qd_on_loading(void (*told)(const char* name, void* user), void* user);
QD_API int qd_plugins_scan(const char* directory);           /* 1 = scanned (refused files are listed, not errors) */
QD_API const char* qd_plugins_status_json(void);             /* {"plugins":[...],"refused":[{"path","reason"}]} */
QD_API const char* qd_adobe_effect_json(const char* path);   /* static description, or NULL (see qd_last_error) */
/* Adobe After Effects effects (.aex), Windows, personal-use build with the After Effects SDK: each runs in
   qd-aex-host.exe beside the program and becomes an effect node "aex.<name>". */
QD_API int qd_adobe_effects_scan(const char* directory);     /* 1 = scanned; per-plugin problems are in the status */
QD_API int qd_adobe_effects_scan_installed(void);          /* every installed plug-ins folder (qd_plugin_folders_json) */
QD_API const char* qd_plugin_folders_json(void);            /* ["folder", ...] that exist on this machine, in scan order */
QD_API const char* qd_adobe_effects_status_json(void);       /* {"effects":[{path,name,nodeType,error,missingSuites...}]} */

/* ---- installed effects. An effect is a folder: <effects>/<id>/effect.json beside the module the manifest names.
   Copying the folder in is the install, deleting it is the uninstall. Call qd_effects_scan at start-up, before any
   rendering. The user's folder is read first and the program's own second: an id the user installed wins over the
   same id shipped. A folder that does not read is refused and listed, never fatal. */
QD_API int qd_effects_scan(const char* user_directory, const char* shipped_directory); /* accepted count, or -1 */
QD_API const char* qd_effects_json(void);   /* {"effects":[{id,name,version,category,folder}],"refused":[{path,reason}]} */

/* ---- sequences / tracks */
QD_API qd_id qd_sequence_add(qd_project* p, const char* name, int width, int height, int fps_num, int fps_den);
QD_API qd_id qd_sequence_at(qd_project* p, int index);
/* Sequence Settings: the frame, its rate and the sound's rate of a sequence, read and changed. Clips keep their times.
 * scale_motion 1: positions keep their place in the frame in proportion. One undo step. Any pointer may be NULL. */
QD_API int qd_sequence_format(qd_project* p, qd_id seq, int* width, int* height, int* fps_num, int* fps_den, int* sample_rate);
/* Two habits of a sequence's sound, saved with it. set: 1 or 0, an undo step of its own unless `quietly`
 * (a sequence that was just made); -1 only asks. Returns what it is, or
 * -1 with qd_last_error(). which 0, soft cuts: a clip comes in and goes out over 3 ms where nothing else fades it and the sound
 * beside it is not simply going on, so a cut does not click. which 1, automation follows: what the mixer wrote over a clip
 * moves with the clip. */
QD_API int qd_sequence_sound_habit(qd_project* p, qd_id seq, int which, int set, int quietly);
QD_API int qd_sequence_set_format(qd_project* p, qd_id seq, int width, int height, int fps_num, int fps_den, int sample_rate,
                                  int scale_motion);
/* The sequence to open a project on: the one the file recorded, else the first sequence that holds a clip, else
 * the first. A file written before this was recorded has no such record, so it opens on its work instead of on the
 * empty default sequence. 0 when the project has no sequence at all. */
QD_API qd_id qd_project_active_sequence(qd_project* p);
/* Record `seq` as the sequence the next save should open on. 1, or 0 with qd_last_error() for an id not in p. */
QD_API int qd_project_set_active_sequence(qd_project* p, qd_id seq);
QD_API double qd_sequence_duration(qd_project* p, qd_id seq);
/* The sequence's tracks, top to bottom per kind: [{"id","kind":"video"|"audio","name","muted","locked"}] */
QD_API const char* qd_sequence_tracks_json(qd_project* p, qd_id seq);
QD_API qd_id qd_track_add(qd_project* p, qd_id seq, int track_type);
/* Track switches: prop = "muted" (video eye / audio mute), "solo", "locked", "syncLocked"; and "automation" of a strip of
 * the mixer (see qd_mixer_json). Returns 1 or 0. */
QD_API int qd_track_set(qd_project* p, qd_id seq, qd_id track, const char* prop, int value);
/* Removes an empty track. A track that still holds clips is refused ("track is not empty") rather than removed with
 * them: move or delete the clips first. Undoable, and undo puts the track back where it was. */
QD_API int qd_track_remove(qd_project* p, qd_id seq, qd_id track);
/* ---- Audio Track Mixer. A strip is an audio track, a submix (tracks and other submixes play into it) or the mix, in
 * which everything ends; `track` below is the id of any of them. Every change is one undo step. */
/* "volume" (dB, -96..15) or "pan" (-1 left .. 1 right). Of a level with keyframes, all of them move by the same amount. */
QD_API int qd_track_set_level(qd_project* p, qd_id seq, qd_id track, const char* prop, double value);
/* A hand on a level while it plays: heard at once, over its keyframes, and not part of the project. hold 0 lets go. */
QD_API int qd_track_hold_level(qd_project* p, qd_id seq, qd_id track, const char* prop, double value, int hold);
/* Automation: the keyframes of a level in [from, to] seconds become `count` pairs of time and value (as many of them as
 * the curve needs); outside of it nothing changes. count 0 clears them there. */
QD_API int qd_track_write_levels(qd_project* p, qd_id seq, qd_id track, const char* prop, double from, double to,
                                 const double* points, int count);
QD_API qd_id qd_submix_add(qd_project* p, qd_id seq, const char* name /* NULL: "Submix 1"... */);
QD_API int qd_submix_remove(qd_project* p, qd_id seq, qd_id submix); /* what played into it plays into the mix */
QD_API int qd_track_set_output(qd_project* p, qd_id seq, qd_id track, qd_id submix /* 0: the mix */);
/* Send number index (0..4): a copy of the strip's sound to a submix; the number after the last adds one, submix 0
 * removes it. */
QD_API int qd_track_set_send(qd_project* p, qd_id seq, qd_id track, int index, qd_id submix, double volume_db, double pan,
                             int muted, int pre_fader);
/* The strips from left to right, with their levels at `time`: [{"id","kind":"track"|"submix"|"mix","name","label","muted",
 * "solo","volumeDb","pan","stillVolumeDb","stillPan" (without keyframes),"volumeAnimated","panAnimated","automation":0 off,1 read,2 latch,3 touch,4 write,"output",
 * "sends":[{"to","volumeDb","pan","muted","preFader"}],"effects":[as clip.get's audioEffects]}] */
QD_API const char* qd_mixer_json(qd_project* p, qd_id seq, double time);

/* ---- clips (every call is undoable) */
QD_API qd_id qd_clip_add_media(qd_project* p, qd_id seq, qd_id track, const char* path,
                               double start, double source_in, double duration /* <=0: whole file */);
/* What a generator clip is made of, as qd_clip_add_generator takes it, and another in its place (one undo step). */
QD_API const char* qd_clip_generator_json(qd_project* p, qd_id seq, qd_id clip);
QD_API int qd_clip_set_generator(qd_project* p, qd_id seq, qd_id clip, const char* graph_json);
QD_API qd_id qd_clip_add_generator(qd_project* p, qd_id seq, qd_id track, const char* graph_json,
                                   double start, double duration, const char* name);
/* A copy of a clip onto another sequence's track: the same clip, its source, its effects and its speed. duration
   <= 0 keeps the source clip's own length. 0 with lastError() when the source clip or the track is not there. */
QD_API qd_id qd_clip_add_copy(qd_project* p, qd_id from_seq, qd_id clip, qd_id to_seq, qd_id track, double start,
                              double duration);
/* Adjustment layer: an empty clip whose effects apply to the composite of the video tracks below it, inside its own
   time range. Add effects to it with qd_effect_add as on any clip. 0 with lastError() on a non-video track, an
   overlap, or a duration <= 0. */
QD_API qd_id qd_clip_add_adjustment(qd_project* p, qd_id seq, qd_id track, double start, double duration,
                                    const char* name);
QD_API int qd_clip_remove(qd_project* p, qd_id seq, qd_id clip);
QD_API int qd_clip_move(qd_project* p, qd_id seq, qd_id clip, double new_start, qd_id new_track /* 0 = same */);
/* A move that is allowed to land on top of what is already there, as dragging a clip onto its neighbour does in
 * Premiere: the parts of the target track's clips that the moved clip's span covers are trimmed away (a clip the move
 * lands inside becomes two pieces), a clip the move covers completely is removed, the clip moves to new_start, and the
 * whole thing is one undo step. new_track is a track id, and 0 means the track the clip is already on - the same rule
 * qd_clip_move uses. No other track is touched, and the timeline invariant still holds when it returns: this operation
 * satisfies it rather than being exempted from it. 1 on success; 0 with qd_last_error otherwise. */
QD_API int qd_clip_move_overwrite(qd_project* p, qd_id seq, qd_id clip, double new_start,
                                  qd_id new_track /* 0 = same */);
/* Several clips to new places as one edit and one undo step. They leave their places first, so clips that travel together
 * never cover each other; what they land on is overwritten; clips linked to them come along by the same amount. tracks:
 * NULL, or a track id for each (0 = its own). copy: the clips stay and copies are put there. Returns how many clips now
 * stand in new places and writes their ids to out_ids (may be NULL); 0 with qd_last_error otherwise. */
QD_API int qd_clips_place(qd_project* p, qd_id seq, const qd_id* clips, const double* starts, const qd_id* tracks, int count,
                          int copy, qd_id* out_ids, int max_ids);
/* The same, saying how they leave and land. how: 1 a copy is placed and the clips stay; 2 insert - what is there from the
 * first new start on makes room (a clip across it is cut) instead of being covered; 4 the hole they leave closes, on
 * their tracks and on the sync-locked tracks that have nothing in it; 8 with 2 and 4, only the tracks the clips leave and
 * land on move, so two clips can change places without anything else moving. Starts are given for the timeline as it is
 * before the hole closes. */
QD_API int qd_clips_place_how(qd_project* p, qd_id seq, const qd_id* clips, const double* starts, const qd_id* tracks, int count,
                              int how, qd_id* out_ids, int max_ids);
/* Several clips, with what is linked to them, removed as one undo step. 1 on success. */
QD_API int qd_clips_remove(qd_project* p, qd_id seq, const qd_id* clips, int count);
/* The clipboard. copy: the clips with everything they carry as JSON (valid until the next call), usable after they are
 * removed and in another sequence of the project. paste: at `at` seconds, the lowest video row on video_track and the first
 * audio row on audio_track (0 = the rows they came from), tracks added where more are needed; insert 1 makes room, 0
 * overwrites. One undo step. Returns how many clips were placed (ids in out_ids), 0 with qd_last_error otherwise. */
QD_API const char* qd_clips_copy_json(qd_project* p, qd_id seq, const qd_id* clips, int count);
QD_API int qd_clips_paste(qd_project* p, qd_id seq, const char* clips_json, double at, qd_id video_track, qd_id audio_track, int insert,
                          qd_id* out_ids, int max_ids);
/* Clips that are picked up together (timeline.get: "group"); on = 0 takes the clips' whole groups apart. */
QD_API int qd_clips_group(qd_project* p, qd_id seq, const qd_id* clips, int count, int on);
/* The colour of clips, and of a track: 1..16, or 0 for none of its own. One undo step. timeline.get reports "label" of
   both where there is one. */
QD_API int qd_clips_set_label(qd_project* p, qd_id seq, const qd_id* clips, int count, int label);
/* Clip > Adjustment Layer: pictures used as adjustment layers (their effects work on what is below, their own picture is
 * not shown), or as themselves again. One undo step. timeline.get and clip.get say "adjustsAs" for a clip so used. */
QD_API int qd_clips_set_adjust(qd_project* p, qd_id seq, const qd_id* clips, int count, int on);
QD_API int qd_track_rename(qd_project* p, qd_id seq, qd_id track, const char* name);
QD_API int qd_track_set_label(qd_project* p, qd_id seq, qd_id track, int label);
QD_API int qd_clip_rename(qd_project* p, qd_id seq, qd_id clip, const char* name);
/* Tracks with the clips on them, as one undo step; one track of each kind always stays. */
QD_API int qd_tracks_remove(qd_project* p, qd_id seq, const qd_id* tracks, int count);
QD_API int qd_clip_trim(qd_project* p, qd_id seq, qd_id clip, double new_start, double new_duration);
QD_API qd_id qd_clip_split(qd_project* p, qd_id seq, qd_id clip, double at_time);
/* prop: "position" | "scale" | "anchor" (x,y) | "rotation" | "opacity" (x) |
   "cropLeft" | "cropTop" | "cropRight" | "cropBottom" (x, percent of the source).
   time < 0 sets the static value, otherwise adds/replaces a keyframe at clip-local time. */
QD_API int qd_clip_set_motion(qd_project* p, qd_id seq, qd_id clip, const char* prop, double x, double y,
                              double time, int ease /* 0 linear, 1 ease in-out, 2 hold */);
QD_API int qd_clip_set_blend(qd_project* p, qd_id seq, qd_id clip, const char* blend_mode);
/* One point of a clip's volume (dB) or opacity (0..1) over time, in seconds from the clip's start. kind is the way to the
   next point: 0 straight, 1 the curve (0,0) (x1,y1) (x2,y2) (1,1) - all four 0 for the usual slow start and end -, 4 none
   until the next point, 5 slow start, 6 slow end. */
typedef struct { double time, value; int kind; float x1, y1, x2, y2; } qd_curve_point;
/* All the points of prop ("volume" or "opacity") at once, as one undo step; count 0 removes them and the first one's
   value stays. timeline.get reports them as "volumeCurve" and "opacityCurve": [[time, value, kind, x1, y1, x2, y2]]. */
QD_API int qd_clip_set_curve(qd_project* p, qd_id seq, qd_id clip, const char* prop, const qd_curve_point* points, int count);
/* time < 0: the value without points; otherwise a point at that time, which keeps its kind if it was there. */
QD_API int qd_clip_set_volume(qd_project* p, qd_id seq, qd_id clip, double db, double time);
/* Audio Clip Mixer: the clip's pan (-1 left .. 1 right) and whether it plays (0 = disabled / muted). Undoable. */
QD_API int qd_clip_set_pan(qd_project* p, qd_id seq, qd_id clip, double pan);
/* Audio Channels: 0 as recorded, 1 the left channel on both sides, 2 the right on both, 3 the two swapped, 4 both mixed
 * into one. clip.get reports "channels". Undoable. */
QD_API int qd_clip_set_channels(qd_project* p, qd_id seq, qd_id clip, int channels);
/* What a clip is said to be (Essential Sound): 0 dialogue, 1 music, 2 a sound effect, 3 ambience, -1 nothing yet. clip.get
 * reports "soundKind". Undoable. */
QD_API int qd_clip_set_sound_kind(qd_project* p, qd_id seq, qd_id clip, int kind);
QD_API int qd_clip_set_enabled(qd_project* p, qd_id seq, qd_id clip, int enabled);
/* Multi-camera: the angles are video tracks over the same time. Switch to the angle on `active` at `at`
 * (seconds): every angle track is cut there and, until the next cut on any angle track, only that angle's
 * clips are enabled. One undo step. Returns 1, or 0 (qd_last_error). */
QD_API int qd_sequence_switch_angle(qd_project* p, qd_id seq, const qd_id* angle_tracks, int count, qd_id active, double at);
/* The same without a cut: the whole shot under `at`, from the edit before it to the one after, shows that angle. */
QD_API int qd_sequence_set_angle(qd_project* p, qd_id seq, const qd_id* angle_tracks, int count, qd_id active, double at);
/* How long a clip takes to come up from nothing and to go back to it, in seconds: opacity for a picture, level for a
 * sound. 0 is no fade; below 0 leaves that end as it is. Undoable. */
QD_API int qd_clip_set_fades(qd_project* p, qd_id seq, qd_id clip, double fade_in, double fade_out);
/* Synchronize: clips[0] is the reference; the others move to line up with it by 0 clip start, 1 clip end,
 * 2 first clip marker, 3 sound (audio cross-correlation, clips at normal speed). Linked clips move along.
 * One undo step. Returns 1, or 0 (qd_last_error). */
QD_API int qd_clips_synchronize(qd_project* p, qd_id seq, const qd_id* clips, int count, int by);
/* By sound in two steps, for recordings of any length and level. qd_clips_listen finds where each clip belongs beside
 * clips[0]: call it from a thread of its own (progress returns 0 to stop); it changes nothing. correct_drift 1: a sound whose
 * recorder ran at another speed is measured too. Returns JSON [{"clip":"id","start":s,"rate":r,"found":b}], or NULL with
 * qd_last_error(). qd_clips_place_sounds makes that one undo step; clips that were not found stay where they are. */
QD_API const char* qd_clips_listen(qd_project* p, qd_id seq, const qd_id* clips, int count, int correct_drift, int (*progress)(double done, void* user), void* user);
QD_API int qd_clips_place_sounds(qd_project* p, qd_id seq, const char* places_json);
/* Merge Clips: one video clip and up to sixteen sounds line up as in qd_clips_synchronize and are linked. drop_own_sound 1:
 * the sound that came with the video goes. One undo step. Returns 1, or 0 (qd_last_error). */
QD_API int qd_clips_merge(qd_project* p, qd_id seq, const qd_id* clips, int count, int by, int drop_own_sound);
/* Cuts a clip, and what is linked to it, at every one of these timeline times inside it; one undo step. Returns how many
 * cuts were made, or -1. */
QD_API int qd_clip_cut_at(qd_project* p, qd_id seq, qd_id clip, const double* times, int count);
/* Frame Hold Options: on = 1 holds the frame the clip shows at timeline time `at` for the whole clip
 * (hold_filters = 1 also stops its effects and motion there); on = 0 releases it. Audio plays on. */
QD_API int qd_clip_set_frame_hold(qd_project* p, qd_id seq, qd_id clip, int on, double at, int hold_filters);
QD_API int qd_clip_set_transition(qd_project* p, qd_id seq, qd_id clip, const char* type, double duration);
/* The same at the clip's start or its end (at_end), with `before` seconds of it before the cut when another clip ends
 * there: 0 starts at the cut, half the duration is centred on it, all of it ends at it. Both clips play on under it.
 * Sound clips take the "atrans." types. An empty type takes it off. */
QD_API int qd_clip_set_transition_at(qd_project* p, qd_id seq, qd_id clip, int at_end, const char* type, double duration, double before);
/* What it looks like. {"type", "from", "to", "easeOut", "easeIn", "reverse", "params": [{"key", "label", "type", "min",
 * "max", "unit", "coded", "choices", "value"}]}; "" when there is none. seq = 0: the type given as `type` at rest. */
QD_API const char* qd_transition_json(qd_project* p, qd_id seq, qd_id clip, int at_end, const char* type);
/* Changes what the object names and leaves the rest: {"from": 0..1, "to": 0..1, "easeOut": 0..100, "easeIn": 0..100,
 * "reverse": bool, "values": {key: number | [x, y] | [r, g, b, a]}}. One undo step. */
QD_API int qd_transition_set(qd_project* p, qd_id seq, qd_id clip, int at_end, const char* changes_json);

/* ---- effects */
QD_API qd_id qd_effect_add(qd_project* p, qd_id seq, qd_id clip, const char* effect_type);
QD_API int qd_effect_remove(qd_project* p, qd_id seq, qd_id clip, qd_id effect);
/* An effect of the clip's picture or sound, by its id, one undo step each. what: "enable" (value 1 on, 0 off), "move" (value
 * = its new place in the order effects are applied in), "remove", "reset" (the values it came with, no keyframes). */
QD_API int qd_clip_effect_edit(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* what, int value);
/* The stopwatch turned off: every keyframe of a property goes and it keeps its first keyframe's value. effect = 0:
 * the clip's own "position", "scale", "rotation", "anchor", "opacity" or "volume"; else that effect's parameter. */
QD_API int qd_clip_clear_keyframes(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop);
/* One keyframe (within half a frame of `time`, clip time) of a property (effect = 0: position, scale, rotation,
 * anchor, opacity, volume; else the effect's parameter): its interpolation towards the next keyframe - kind 0
 * linear, 1 bezier (ease in and out), 2 auto bezier (through it without a corner, on both sides), 4 hold, 5 ease in,
 * 6 ease out - or removed. clip.get reports each keyframe's
 * kind ("keyframeKinds", and "kinds" per effect parameter). Undoable. */
QD_API int qd_keyframe_set_kind(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, int kind);
/* The keyframe at `time` goes to `to`, its value and its way to the next one with it. */
QD_API int qd_keyframe_move(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, double to);
/* The curve from the keyframe at `time` to the next: the handles x1, y1, x2, y2 of (0,0) (x1,y1) (x2,y2) (1,1), of the time
 * and the change between the two. */
QD_API int qd_keyframe_ease(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, const double ease[4]);
/* The way a place goes through the picture at the keyframe at `time`: handles from its value, into it and out of it; all zero:
 * straight. Along a curve it goes at the pace the easing gives, by the curve's length. */
QD_API int qd_keyframe_path(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, const double in[2], const double out[2]);
/* Where a place is every `step` seconds from its first keyframe to its last, x and y of each: how many there are, the first
 * `room` of them written to `xy` (NULL: none). 0: it does not move. */
QD_API int qd_clip_way(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double step, double* xy, int room);
/* Every keyframe of a property: [{"time", "values": [...], "kind", "ease": [x1, y1, x2, y2]}], and "pathIn", "pathOut" where a
 * place goes along a curve. */
QD_API const char* qd_clip_curve_json(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop);
QD_API int qd_keyframe_remove(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time);
QD_API int qd_effect_set(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* param,
                         const double* values, int count /* 1 float, 2 vec2, 4 color */, double time);

/* Grading helpers for a panel. qd_curve_samples: the line through "x,y;x,y;..." (0..1) as the engine reads it, count
 * values from left to right; wrap for a curve over hue, flat when no points means 0.5 throughout.
 * qd_white_balance_for: the temperature and tint (-100..100) that make a colour (linear r,g,b) grey.
 * qd_clip_auto_tone: settings for fx.color.lumetri_basic from the clip's own picture at a sequence time, before any
 * effect; nothing is changed. All return 1, or 0 with qd_last_error(). */
typedef struct qd_tone { double temperature, tint, exposure, contrast, highlights, shadows, whites, blacks, saturation; } qd_tone;
QD_API int qd_curve_samples(const char* points, int wrap, int flat, int count, float* out);
QD_API int qd_white_balance_for(double r, double g, double b, double* temperature, double* tint);
QD_API int qd_clip_auto_tone(qd_project* p, qd_id seq, qd_id clip, double time, qd_tone* out);
/* The looks of the engine: [{id,name}]. An id, or the path of a .cube file, is the name of fx.color.lumetri_creative. */
QD_API const char* qd_looks_json(void);
/* A picture of the clip at a sequence time as it reaches its look, with this one on it by `intensity` percent: width x
 * height of straight sRGB RGBA. "" for none. */
QD_API int qd_clip_look_preview(qd_project* p, qd_id seq, qd_id clip, double time, const char* look, double intensity,
                                unsigned char* rgba, int width, int height);
/* What makes the picture at `time` look like the one at `reference`: nine tints and three lights as
 * fx.color.color_balance takes them (shadowRed ... highlightBlue, shadowLuma ... highlightLuma), then a saturation in
 * percent for fx.color.lumetri_creative. Nothing is changed. */
QD_API int qd_clip_match(qd_project* p, qd_id seq, qd_id clip, double time, double reference, double out[13]);

/* The grade of a whole sequence: a clip that every effect and mask function takes, over the finished frame. It is on no
 * track, and always there. 0 when there is no such sequence. */
QD_API qd_id qd_sequence_grade(qd_project* p, qd_id seq);
/* An effect with everything it carries, as text (valid until the next call), and such an effect put on a clip as its
 * at-th (-1: the last). One undo step; returns the new effect. */
QD_API const char* qd_effect_copy(qd_project* p, qd_id seq, qd_id clip, qd_id effect);
QD_API qd_id qd_effect_paste(qd_project* p, qd_id seq, qd_id clip, const char* effect_text, int at);
/* A small picture of a clip (straight sRGB RGBA, rows of width * 4 bytes) through the clip's effects at a sequence
 * time, in place: what a thumbnail of a graded clip shows. Effects that need other frames leave it as it is. */
QD_API int qd_clip_effects_on(qd_project* p, qd_id seq, qd_id clip, double time, unsigned char* rgba, int width, int height);
/* The colours a clip's own picture is made of at a sequence time, strongest first: hues in degrees. Returns how many. */
QD_API int qd_clip_main_hues(qd_project* p, qd_id seq, qd_id clip, double time, double* hues, int max);

/* ---- masks: where in the picture an effect works. Any effect of a clip may carry a list of them; clip.get reports it
 * as the effect's "masks". Each is an object:
 *   "id", "name", "kind" ellipse | rectangle | pen | object | hsl | luma, "enabled", "inverted",
 *   "blend" add | subtract | intersect (with the ones before it), "opacity" (percent);
 *   drawn ones: "shape", "feather", "expansion" (pixels of the clip's picture);
 *   hsl and luma: "key" { hue hueRange hueSoft (degrees), satLow satHigh satSoft lumaLow lumaHigh lumaSoft (percent),
 *   blur (pixels), cleanBlack cleanWhite (percent) }.
 * shape, opacity, feather and expansion are { "value": v, "keys": [{ "t": time, "v": v, "interp": hold | linear }] };
 * a shape is text: "x,y,inx,iny,outx,outy;x,y;..." with "|" between outlines, handles as distances from their point.
 * qd_effect_set_masks replaces the whole list as one undo step. */
QD_API int qd_effect_set_masks(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* masks_json);
/* One mask of the list: its outline, or "feather", "expansion" or "opacity", for the whole clip (time < 0) or as a keyframe
 * at a clip time; a mask that is keyed takes a time below 0 as "all of its keyframes go". One undo step. */
QD_API int qd_mask_set_shape(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, const char* shape, double time);
QD_API int qd_mask_set_value(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, const char* what, double value, double time);
/* What an effect's masks choose in the frame at `time`, as the program monitor shows it: width x height bytes, 0..255.
 * mask 0: all of them together; else that one alone. */
QD_API int qd_mask_view(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, double time, int width, int height, unsigned char* out);
/* The colour an effect is given at a place of the clip's picture (its pixels), around it: straight sRGB, 0..1. What a
 * colour mask is set from; the picture on the screen has been through the effect already. */
QD_API int qd_effect_input_color(qd_project* p, qd_id seq, qd_id clip, qd_id effect, double time, double x, double y, double* r, double* g, double* b);
/* An object found in the clip's picture at `time`. points: x,y pairs in the picture's pixels - a closed line round it,
 * two for the corners of a box, one for a click on it. take 0: what is inside does not belong to it. shape: the object
 * so far, or NULL. Returns its outline as shape text (valid until the next call), empty when nothing was found. */
QD_API const char* qd_object_find(qd_project* p, qd_id seq, qd_id clip, double time, const double* points, int count, int take, const char* shape);
/* Follows a drawn mask through the clip from `from` to `to` (sequence seconds; backwards when to is before from), one
 * outline a frame. how: 0 position, 1 position, scale and rotation; an object's outline is found anew on every frame.
 * better 0: faster. progress returns 0 to stop, and what was followed until then is returned. Nothing is changed, so it
 * may be called from any thread: the text it returns (valid until this thread's next call; empty with qd_last_error when
 * nothing was followed) goes to qd_mask_take_track, on the project's own thread, which keys the outlines as one undo
 * step - unless the clip was moved or cut in the meantime. */
QD_API const char* qd_mask_track(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, double from, double to, int how, int better,
                                 int (*progress)(double done, void* user), void* user);
QD_API int qd_mask_take_track(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, const char* track);

/* An effect's name; for "fx.color.lut" (Lumetri's Input LUT) the name is the .cube file's path. */
QD_API int qd_effect_set_name(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* name);
/* Where the letters of a text lie in the frame at `time` (the sequence's), as {left, top, right, bottom} in the sequence's
 * pixels: what aligning a title needs. 1, or 0 when the effect draws no such thing or has nothing written in it. */
QD_API int qd_effect_box(qd_project* p, qd_id seq, qd_id clip, qd_id effect, double time, double box[4]);
/* The effects of a whole file, seen wherever the file is used: the id of a clip that holds them, for every function that takes a
 * clip's effects (with any sequence of the project). It lies from 0 to the end of the file, so its times are the file's. */
QD_API qd_id qd_media_source_effects(qd_project* p, const char* path);
/* Warp Stabilizer's analysis: how the camera shook over the part of the file a clip shows and a second to each side of it.
 * Takes its time: call it from a thread of its own; progress returns 0 to stop, and then nothing comes back. The text goes to
 * the effect's "analysis" (qd_effect_set_string); it is counted on the file's own frames, so trims and cuts leave it right.
 * "" with qd_last_error() when it failed. */
QD_API const char* qd_stabilize_analyze(qd_project* p, qd_id seq, qd_id clip, int detailed, int (*progress)(double done, void* user), void* user);
/* Remix: a clip of music on an audio track made to last about `seconds` on the timeline, by leaving out or repeating whole
 * beats where the music sounds alike. segments 0..1: few long pieces, or many short ones; variations 0..1: beats are alike by
 * their notes, or by their instruments. qd_remix_listen finds the beats, which takes its time: call it from a thread of its own
 * (progress returns 0 to stop; only_ask = 1 only says whether it was done). qd_clip_remix is then quick, listens first when
 * nobody has, and can be undone; the clip is trimmed, cut and moved like any other afterwards. Revert gives the clip back as
 * it was. 1, or 0 with qd_last_error(). */
QD_API int qd_remix_listen(qd_project* p, qd_id seq, qd_id clip, int only_ask, int (*progress)(double done, void* user), void* user);
QD_API int qd_clip_remix(qd_project* p, qd_id seq, qd_id clip, double seconds, double segments, double variations);
QD_API int qd_clip_remix_revert(qd_project* p, qd_id seq, qd_id clip);
/* Sounds taken out of a clip's own sound by the stretch of time and of pitch they fill, with what is before and after carried
 * through; the file stays as it is. The places are a list of [from, to, lowest, highest, amount]: seconds of the file, Hz, and
 * 0..1. qd_clip_set_repairs puts a list in place of the clip's ("[]": none), as one step that can be undone; the clip's JSON has
 * it under "repairs". qd_sound_spectrogram shows a stretch of a file's sound with such a list worked in: `wide` columns of `high`
 * rows, one byte each, 0..255 for -110..-10 dB, the highest pitch first; row y starts at the pitch
 * 40 * 500^((high - 1 - y) / high) Hz. Takes its time: call it from a thread of its own; `on` returns 0 to stop.
 * 1, or 0 with qd_last_error(). */
QD_API int qd_clip_set_repairs(qd_project* p, qd_id seq, qd_id clip, const char* places);
QD_API int qd_sound_spectrogram(qd_project* p, const char* path, const char* places, double from, double to, int wide, int high, unsigned char* out, int (*on)(void* user), void* user);
/* Where the letters of a text stand in the frame at `time`: how many places there are - one for each code point ('\n' counted,
 * '\r' not) and one for its end -, the first `room` of them written to `out`, eight numbers each: the side of the letter reading
 * comes to first (x and y of its top, then of its bottom) and the other side the same. 0: nothing is written there. */
QD_API int qd_effect_letters(qd_project* p, qd_id seq, qd_id clip, qd_id effect, double time, double* out, int room);
/* "text" changed: the kerning between the letters that stay, and the look of single words, go along with them. */
QD_API int qd_effect_set_string(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* param, const char* value);

/* ---- real-time playback (program monitor). Video renders ahead on its own thread; audio is mixed
   ahead and pulled by your audio device callback, which then drives the clock. Free before the project. */
QD_API qd_playback* qd_playback_create(qd_project* p, qd_id seq, float quality);
QD_API void qd_playback_free(qd_playback* pb);
QD_API void qd_playback_play(qd_playback* pb, double rate);   /* 1, 2, 4, -1, -2 ... (J/K/L) */
QD_API void qd_playback_pause(qd_playback* pb);
QD_API void qd_playback_seek(qd_playback* pb, double seconds);
/* After an edit: the picture and the sound follow it and the playhead is left where it is, playing or not. */
QD_API void qd_playback_refresh(qd_playback* pb);
QD_API void qd_playback_step(qd_playback* pb, int frames);
QD_API void qd_playback_set_range(qd_playback* pb, double in, double out); /* negative = no in/out point */
QD_API void qd_playback_set_loop(qd_playback* pb, int loop);
/* How large the picture stands on the screen, in its pixels: what is made when the asked quality cannot be made in time. */
QD_API void qd_playback_set_shown_size(qd_playback* pb, int width, int height);
QD_API void qd_playback_set_quality(qd_playback* pb, float quality);       /* while it plays: 1, 0.5 ... 0.0625 */
QD_API void qd_playback_set_paused_quality(qd_playback* pb, float quality); /* standing still; 0: as while it plays */
QD_API void qd_playback_scrub(qd_playback* pb, double seconds);            /* seek, and sound the mix there for a moment when paused */
QD_API void qd_playback_transparency_grid(qd_playback* pb, int on);        /* 1: a chequered floor where nothing covers the frame; 2: nothing there, so that the picture's alpha can be read */
QD_API void qd_playback_mute_effects(qd_playback* pb, int on);             /* Global FX Mute: shown without video effects; exports keep them */
/* What reaches the ears: 0 everything, 1 the left channel alone, 2 the right, 3 nothing. The meters and exports are as they were. */
QD_API void qd_playback_hear(qd_playback* pb, int what);
QD_API void qd_playback_set_latency(qd_playback* pb, double seconds);
/* The user's audio latency setting in ms (like Premiere's Audio Hardware > Latency), added to the device's own:
   positive when the sound is heard later than the device says, so the picture waits for it. Playback only, never
   exported; -1000..1000, 0 by default. */
QD_API void qd_playback_set_audio_offset_ms(qd_playback* pb, double ms);
QD_API double qd_playback_audio_offset_ms(qd_playback* pb);
QD_API int qd_playback_is_playing(qd_playback* pb);
QD_API double qd_playback_position(qd_playback* pb);
/* Current frame as RGBA8 (never blocks). rgba may be NULL to query the size. Returns the frame index or -1. */
QD_API long long qd_playback_frame(qd_playback* pb, uint8_t* rgba, int stride, int* w, int* h);
QD_API size_t qd_playback_pull_audio(qd_playback* pb, float* interleaved, size_t frames);
/* A number that changes whenever qd_playback_frame would hand out another picture, an edit of the same frame included.
 * A window that keeps it copies and uploads a picture once, not in every paint. 0 = no picture yet. */
QD_API unsigned long long qd_playback_picture(qd_playback* pb);
/* Windows: the same picture where it lies on the graphics card, for a window that draws with Direct3D 11 on that card.
 * keep: finished pictures are left there from now on (0 by default); qd_playback_frame still gives their pixels, fetched
 * when it is asked. card_picture: 1 and a shared handle (ID3D11Device::OpenSharedResource; RGBA8) with a serial that names
 * the texture and is never used for another; 0 when this picture is in memory. What a handle names stays as it is until
 * the third picture after it has been asked for. */
QD_API void qd_playback_keep_on_card(qd_playback* pb, int keep);
QD_API int qd_playback_card_picture(qd_playback* pb, void** handle, unsigned long long* serial, int* w, int* h);
QD_API const char* qd_playback_stats_json(qd_playback* pb);
/* How loud each strip of the mixer is as it is heard now: {"<id>": [left, right]}, 0..1. Empty while nothing plays. */
QD_API const char* qd_playback_strips_json(qd_playback* pb);

/* ---- sound out of the speakers (Windows: WASAPI). The output pulls the playback's audio on the device's own
   schedule, so the device drives the clock; its latency keeps the picture in step with what is heard. A lost or
   changed default device is followed. Without a device it is a null output and the clock is the wall clock.
   Close it before freeing the playback. */
QD_API const char* qd_audio_devices_json(void);  /* [{"id","name","default"}] (empty off Windows) */
QD_API qd_audio_output* qd_audio_output_open(qd_playback* pb, const char* device_id /* NULL or "" = default */);
QD_API void qd_audio_output_close(qd_audio_output* out);
/* {"null_device","device","rate","channels","latency_sec","callbacks","frames_written","reopenings","last_error","peak":[per channel 0..1]} */
QD_API const char* qd_audio_output_stats_json(qd_audio_output* out);
/* Audio/picture sync on this machine (Windows): plays clicks through the default device for `seconds` (0 = 3) and
   hears them back - microphone = 0: the output's loopback inside Windows (before the hardware); 1: the default
   microphone placed next to the speaker (the sound as it leaves the speaker). Returns {device, listener,
   reported_latency_ms, clicks, mean_error_ms, max_abs_error_ms, period_ms, ...}; mean_error_ms > 0 means the sound
   comes after the picture. NULL without a device (see qd_last_error). */
QD_API const char* qd_audio_sync_measure_json(double seconds, int microphone);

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
// Export self-check: prove that every export row this machine offers writes a file a reader opens, and say which did
// not. Returns a JSON object {folder, passed, failed, skipped, summary, rows:[{id,label,codec,encoder,hardware,kind,
// bytes,frames,width,height,seconds,ran,ok,reason,line}]}; `line` is the sentence to log. Files are written into
// `folder` (created if missing). Runs on the calling thread and takes as long as the number of rows it tries.
QD_API const char* qd_export_self_check(const char* folder);
// The same run as text: one line per row, then the summary as the last line. For a caller with no JSON reader.
QD_API const char* qd_export_self_check_text(const char* folder);
/* Proxy presets (Premiere's ingest presets): [{"id": "h264-720", "name": "H.264 720p", "codec": "h264",
 * "height": 720, "available": true, "hardware": false}, ...]. Codecs: "h264" (.mp4, smallest, GPU encoder when
 * there is one), "hevc" (.mp4, the same size at half the bitrate; offered only where this build can encode H.265
 * here - a hardware encoder that opened or the separate GPL encoder process, never libx265 in a closed build),
 * "prores" (ProRes Proxy .mov) and "dnxhr" (DNxHR LB .mov): all-intra, bigger, the lightest to scrub. A preset this
 * machine cannot write carries "available": false and the reason in words under "reason", which is the same
 * sentence the export row for that coding shows because both ask one function. */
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

/* ---- Premiere-style editing. Every edit is one undo step; it is checked (no overlaps, no clip past its
 * media, nothing before 0) and refused whole with the reason in qd_last_error(). Ripple edits also move
 * sync-locked tracks, and refuse when a clip on one of them is in the way. */
/* Linked selection (on by default): linked clips (video + audio of one file) move, trim, split and delete together. */
QD_API void qd_set_linked_selection(qd_project* p, int on);
/* Ripple Sequence Markers (off by default): an edit that moves what comes after it moves the sequence markers too. */
QD_API void qd_set_ripple_markers(qd_project* p, int on);
/* Pictures put on the timeline from now on: fitted to the frame (0), or in their own size (1). */
/* Responsive Design: the seconds at a graphic's start and end that keep their time when its length changes; the keyframes
 * between them are stretched. clip.get gives them as "intro" and "outro". */
QD_API int qd_clip_set_responsive(qd_project* p, qd_id seq, qd_id clip, double intro, double outro);
/* The layers of a Photoshop file that have pixels, each written to `dir` as a PNG of the document's size (what is outside a
 * layer is clear): {"width","height","layers":[{"name","file","opacity" 0..1,"blend","visible"}]}, the lowest first.
 * "" on error. */
QD_API const char* qd_psd_layers(const char* path, const char* dir);
QD_API void qd_set_native_size(qd_project* p, int on);
/* A file placed like Premiere: video on video_track, audio on audio_track (either may be 0), linked.
 * duration <= 0: the whole file from source_in. Writes the new clip ids to out_ids; returns how many, or -1. */
QD_API int qd_clip_add_media_linked(qd_project* p, qd_id seq, qd_id video_track, qd_id audio_track, const char* path,
                                    double start, double source_in, double duration, qd_id* out_ids, int max_ids);
QD_API int qd_clips_link(qd_project* p, qd_id seq, const qd_id* clips, int count);
QD_API int qd_clips_unlink(qd_project* p, qd_id seq, const qd_id* clips, int count);
/* edge: 0 = in point, 1 = out point. delta in seconds (negative = earlier). */
QD_API int qd_clip_ripple_trim(qd_project* p, qd_id seq, qd_id clip, int edge, double delta); /* Ripple Edit tool */
QD_API int qd_clip_roll(qd_project* p, qd_id seq, qd_id clip, int edge, double delta);        /* Rolling Edit tool */
QD_API int qd_clip_slip(qd_project* p, qd_id seq, qd_id clip, double delta);                  /* Slip tool */
QD_API int qd_clip_slide(qd_project* p, qd_id seq, qd_id clip, double delta);                 /* Slide tool */
QD_API int qd_clips_ripple_delete(qd_project* p, qd_id seq, const qd_id* clips, int count);
QD_API int qd_track_close_gap(qd_project* p, qd_id seq, qd_id track, double at);             /* Ripple Delete on a gap */
/* Three-point editing: source [in, out) of `path` placed at `at` on the target tracks (0 = not targeted).
 * Insert pushes later material right on sync-locked tracks; Overwrite replaces the range. Returns the number of
 * clip ids written to out_ids, or -1. */
QD_API int qd_edit_insert(qd_project* p, qd_id seq, const char* path, double in, double out, double at,
                          qd_id video_track, qd_id audio_track, qd_id* out_ids, int max_ids);
QD_API int qd_edit_overwrite(qd_project* p, qd_id seq, const char* path, double in, double out, double at,
                             qd_id video_track, qd_id audio_track, qd_id* out_ids, int max_ids);
/* Lift leaves a gap; Extract closes it (ripple). tracks: the targeted tracks. */
QD_API int qd_edit_lift(qd_project* p, qd_id seq, double in, double out, const qd_id* tracks, int count);
QD_API int qd_edit_extract(qd_project* p, qd_id seq, double in, double out, const qd_id* tracks, int count);
/* Where nobody speaks in [from, to) of the sequence's sound, as pairs of seconds into in_out. below_db: quieter than this is
 * a pause, 0 = found from the sound itself. shortest and keep (left on each side of the talk) in seconds. Blocks;
 * qd_render_previews_cancel stops it. Returns how many pauses, or -1. */
QD_API int qd_sequence_pauses(qd_project* p, qd_id seq, double from, double to, double below_db, double shortest, double keep, double* in_out,
                              int max_pauses, qd_progress_fn progress, void* user);
/* Takes those ranges out of every track that is not locked, on whole frames; close 1 closes the gaps. One undo step.
 * Returns how many, or -1. */
QD_API int qd_edit_remove_ranges(qd_project* p, qd_id seq, const double* in_out, int count, int close);

/* ---- markers: clip = 0 for sequence markers, else that clip's markers (their time is in source seconds).
 * JSON: {"id": "...", "time": 2.5, "duration": 0, "name": "", "comment": "", "color": "green|red|purple|orange|
 * yellow|white|blue|cyan", "type": "comment|chapter|segmentation|weblink", "url": ""} */
QD_API qd_id qd_marker_add(qd_project* p, qd_id seq, qd_id clip, const char* marker_json); /* 0 on error */
QD_API int qd_marker_update(qd_project* p, qd_id seq, qd_id clip, const char* marker_json); /* "id" picks the marker */
QD_API int qd_marker_remove(qd_project* p, qd_id seq, qd_id clip, qd_id marker);
/* Everything in the project that has all of these words, in any order: what titles and captions say, markers, clips and
 * files with what is known about them. [{"kind": "text|marker|clip|file", "item", "sequence", "sequenceName", "clip",
 * "time", "name", "where"}], at most 500; [] for no words. */
QD_API const char* qd_project_search_json(qd_project* p, const char* words);
QD_API const char* qd_markers_json(qd_project* p, qd_id seq, qd_id clip); /* array, time order */
/* Paste / Remove Attributes. what: 1 motion, 2 opacity, 4 effects, 8 time remap, 16 volume, 32 audio effects; with
 * 64 the pasted keyframes are spread over each clip as they were over the first. */
QD_API int qd_clips_paste_attributes(qd_project* p, qd_id seq, qd_id from_clip, const qd_id* to_clips, int count, unsigned what);
/* An effect preset: what a clip carries, written down, and given to other clips later. effect: that one alone with its
 * settings and keyframes (of the picture or the sound), 0 = everything `what` names. what as above, and 128: the
 * keyframes keep their distance from the clip's end. qd_clip_look_json returns "" on error. */
QD_API const char* qd_clip_look_json(qd_project* p, qd_id seq, qd_id clip, qd_id effect, unsigned what);
QD_API int qd_clips_apply_look(qd_project* p, qd_id seq, const char* look_json, const qd_id* to_clips, int count, unsigned what);
QD_API int qd_clips_remove_attributes(qd_project* p, qd_id seq, const qd_id* clips, int count, unsigned what);
/* Replace With Clip (same place, length and effects; another source from source_in). */
QD_API int qd_clip_replace_source(qd_project* p, qd_id seq, qd_id clip, const char* path, double source_in);
/* Replace Footage / relink in every sequence: returns how many clips changed, or -1. */
QD_API int qd_media_relink(qd_project* p, const char* old_path, const char* new_path);
/* Snapping: the nearest clip edge / marker / playhead within tolerance seconds of t (playhead < 0: none;
 * exclude_clip: the clip being dragged). Returns 1 and writes *snapped, or 0 when nothing is close. */
QD_API int qd_snap(qd_project* p, qd_id seq, double t, double tolerance, double playhead, qd_id exclude_clip, double* snapped);
/* The same while several clips are carried: none of their own edges counts, so they are never held by the place they leave. */
QD_API int qd_snap_moving(qd_project* p, qd_id seq, double t, double tolerance, double playhead, const qd_id* moving, int count, double* snapped);
/* Match Frame: {"track": "...", "clip": "...", "path": "...", "sourceTime": 2.52} or "null". */
QD_API const char* qd_match_frame_json(qd_project* p, qd_id seq, double t);
/* Reverse Match Frame: [{"clip": "...", "time": 1.52}] where the sequence shows that source frame. */
QD_API const char* qd_reverse_match_frame_json(qd_project* p, qd_id seq, const char* path, double source_time);

/* ---- disk render cache (Premiere's preview files and render bar)
 * Rendered frames are stored by what they show (ProRes 4444 files), shared by every open project and kept
 * between sessions. Moving a clip keeps its renders; an edit sends back only what it changes. On by default:
 * <user cache folder>/QassimzDraft/render-cache, 20 GB, and never past 2 GB of free disk space. */
/* dir NULL/"" = default; limit_gb <= 0 = default (20); enabled 0 = off (nothing read or written). */
QD_API int qd_render_cache_configure(const char* dir, double limit_gb, int enabled);
/* {"enabled": true, "directory": "...", "frames": 1200, "bytes": ..., "limit": ..., "hits": 0, "misses": 0, "writes": 0} */
QD_API const char* qd_render_cache_stats_json(void);
QD_API void qd_render_cache_clear(void); /* Delete Render Files (all) */
/* The render bar over [from, to) seconds (to <= from: to the sequence end), as runs of one colour:
 * [{"start": 0, "end": 2.5, "state": "none|yellow|red|green"}]. green = rendered; red = probably will not play
 * in real time here (measured on this machine once a frame has been rendered, guessed before); yellow = has
 * effects or layers, should play; none = plays as it is. */
QD_API const char* qd_render_bar_json(qd_project* p, qd_id seq, double from, double to);
/* Render In to Out: renders and stores the frames of [from, to) that need it, from the original media at full
 * size, on several workers. mode 0 = yellow and red, 1 = red only, 2 = everything. Blocks; returns the number of
 * frames rendered, or -1 (qd_last_error). qd_render_previews_cancel stops it from another thread. */
QD_API int qd_render_previews(qd_project* p, qd_id seq, double from, double to, int mode, qd_progress_fn progress, void* user);
QD_API void qd_render_previews_cancel(qd_project* p);
/* Render Audio: the mix of [from, to) is written once and played from there while nothing that is heard in the sequence
 * changes. Blocks; qd_render_previews_cancel stops it. Returns 1, or 0 (qd_last_error). qd_audio_rendered: how many mixed
 * stretches of the sequence still fit it. */
QD_API int qd_render_audio(qd_project* p, qd_id seq, double from, double to, qd_progress_fn progress, void* user);
QD_API int qd_audio_rendered(qd_project* p, qd_id seq);
/* Delete Render Files In to Out: returns how many stored frames were removed. */
QD_API int qd_render_cache_delete(qd_project* p, qd_id seq, double from, double to);
/* Premiere's "Use Previews" for qd_export / qd_export_ex: green frames come from the render cache (faster;
 * stored frames are ProRes). Off by default. */
QD_API void qd_export_use_previews(qd_project* p, int on);

/* ---- interchange: Premiere XML (.xml), FCPXML (.fcpxml), EDL (.edl), OpenTimelineIO (.otio), .prproj (import) */
QD_API qd_project* qd_project_import(const char* path);
QD_API const char* qd_import_report_json(void); /* report of the last qd_project_import: counts + warnings */
QD_API int qd_sequence_export_interchange(qd_project* p, qd_id seq, const char* path);

/* ---- stills: render one frame to .png/.jpg/.tif/.webp/.exr/.psd (bit_depth 8 or 16 for png/tif) */
QD_API int qd_frame_export_image(qd_project* p, qd_id seq, double time, const char* path, int bit_depth);

/* ---- graphics device
 * Creating a GPU device can block for a long time on a driver, so the program must never do it from a thread that has
 * to stay responsive. qd_gpu_prepare starts creating the shared device on a worker and returns at once (idempotent);
 * qd_gpu_ready answers whether it exists and never creates one; qd_gpu_status_json says {"ready","error"} so the
 * program can tell the user why the picture is missing instead of showing a blank monitor. The worker goes on to
 * compile the kernels the effects run on, so the first of them does not wait: "compiled" of "kernels" ("kernel" is the one it is on), and "prepared"
 * once there is nothing left to wait for, with a device or without one. */
QD_API void qd_gpu_prepare(void);
QD_API int qd_gpu_ready(void);
QD_API const char* qd_gpu_status_json(void);

/* ---- text & colour */
QD_API const char* qd_fonts_json(void);        /* installed font families */
QD_API const char* qd_color_spaces_json(void); /* [{id,name}] for the Color Space Transform effect */

/* ---- history */
/* ---- project and Project panel (imported media and bins, saved with the project; each change is one undo step)
 * Ids in the JSON below are strings (64-bit values do not fit a JavaScript number). */
QD_API const char* qd_project_name(qd_project* p);
QD_API int qd_project_set_name(qd_project* p, const char* name);
/* {"name","sequences":[{"id","name","width","height","fps","duration"}],"undo":"<name>"|"", "redo":"<name>"|""} */
QD_API const char* qd_project_info_json(qd_project* p);
/* Imports files into a bin (0 = top level). Unreadable files are reported, the rest still import; a file already in
 * the project is not added twice. Returns {"imported":[ids],"existing":[ids],"failed":[{"path","reason"}]},
 * or NULL with qd_last_error(). */
QD_API const char* qd_media_import(qd_project* p, const char* const* paths, int count, qd_id bin);
/* An item of the project that no file holds: kind = "bars" (with a tone of 1 kHz at -12 dB), "black", "matte" (colour 0xRRGGBB),
 * "clear", "leader" (8 to 2, a beep two seconds before the film) or "adjustment". It has a path as a file has one, by which it is
 * placed and shown. qd_media_colour_matte gives a matte another colour, wherever it lies on a timeline too. */
QD_API qd_id qd_media_make(qd_project* p, const char* kind, int width, int height, int fps_num, int fps_den, unsigned colour, qd_id bin);
QD_API int qd_media_colour_matte(qd_project* p, const char* path, unsigned colour);
QD_API qd_id qd_bin_add(qd_project* p, const char* name /* NULL or "" = "Bin", "Bin 01"... */, qd_id parent);
/* A bin that shows whatever in the project has these words in its name or coding. qd_panel_json: "search" on the bin. */
QD_API qd_id qd_search_bin_add(qd_project* p, const char* words, qd_id parent);
/* Where items lie in the freeform view, in tiles from its top left corner ("x", "y" of an item, once it has a place). */
QD_API int qd_panel_place(qd_project* p, const qd_id* items, const float* xs, const float* ys, int count);
/* {"bins":[{"id","name","parent"}],"items":[{"id","name","path","bin","label","online","duration","width","height",
 *  "fps","hasVideo","hasAudio","still","videoCodec","audioCodec"}]} ("online" is 0 when the file cannot be read) */
QD_API const char* qd_panel_json(qd_project* p);
/* A subclip: a part [in, out) seconds of a file as an item of its own ("subclip": true, with "in" and "out"); its
 * "duration" is the part's. edit: its ends and name; whole 1 makes it the whole file again. One undo step each. */
QD_API qd_id qd_subclip_add(qd_project* p, const char* path, const char* name, double in, double out);
QD_API int qd_subclip_edit(qd_project* p, qd_id item, const char* name, double in, double out, int whole);
/* Restrict Trims to Subclip ("held"): clips made of the item are told so with qd_clips_keep_within - in and out in seconds of
 * the file, out 0 = free again - and then their edges go no further. */
QD_API int qd_subclip_hold(qd_project* p, qd_id item, int on);
QD_API int qd_clips_keep_within(qd_project* p, qd_id seq, const qd_id* clips, int count, double in, double out);
/* Make Offline (offline 1) and back (0): the files are not read although they may be there; clips keep everything done to
 * them. qd_media_relink brings a file back too. One undo step. */
QD_API int qd_media_set_offline(qd_project* p, const char* const* paths, int count, int offline);
/* Interpret Footage: the file read at fps_num / fps_den frames a second (0: its own rate), its alpha left out or turned
 * round. Clips keep their place and length and begin on the same frame. One undo step. qd_panel_json: "interpret". */
QD_API int qd_media_interpret(qd_project* p, const char* path, int fps_num, int fps_den, int ignore_alpha, int invert_alpha);
/* Reads again every file that changed on disk, or could not be read before. Returns how many were let go. */
QD_API int qd_media_refresh(qd_project* p);
/* Scene Edit Detection: the media times in [from, to) where a new shot begins, into times. sensitivity 0..1.
 * Blocks, on its own decoder; qd_render_previews_cancel of `p` stops it (p may be NULL). Returns how many, or -1. */
QD_API int qd_media_scene_cuts(qd_project* p, const char* path, double from, double to, double sensitivity, double* times, int max_times,
                               qd_progress_fn progress, void* user);
QD_API int qd_panel_rename(qd_project* p, qd_id id, const char* name);
QD_API int qd_panel_set_label(qd_project* p, const qd_id* items, int count, int label /* 0 = none, 1..16 */);
QD_API int qd_panel_move(qd_project* p, const qd_id* ids, int count, qd_id bin);
QD_API int qd_panel_remove(qd_project* p, const qd_id* ids, int count); /* bins go with their contents */

/* The sound of a media file for waveforms: points_per_second peaks (0..1, largest |sample| of the mono mix) over
 * the whole file. peaks = NULL to get how many there are. Returns the count written, or 0 with qd_last_error()
 * (no sound in the file). Opens its own decoder: safe on any thread. */
QD_API int qd_media_waveform(const char* path, int points_per_second, float* peaks, int max_points);
/* The picture of a file's sound at any zoom, measured from its samples. Opening returns at once and measures on a thread
 * of its own; what is ready can be drawn meanwhile. cache_dir (may be NULL) keeps the measurement, so a file is read
 * once and again only when it changes. NULL for an empty path. */
typedef struct qd_waveform qd_waveform;
typedef struct qd_peak {
    float low, high;  /* the extremes of the samples under the column; 1 is full scale */
    float rms;
} qd_peak;
QD_API qd_waveform* qd_waveform_open(const char* path, const char* cache_dir);
QD_API void qd_waveform_free(qd_waveform* w); /* stops the measuring first */
/* 1 measured, 0 still measuring, -1 failed (qd_waveform_error). Any pointer may be NULL. ready: seconds measured. */
QD_API int qd_waveform_status(qd_waveform* w, double* seconds, double* ready, int* channels, int* rate);
QD_API const char* qd_waveform_error(qd_waveform* w);
/* Goes up whenever a drawing made before would now come out different. */
QD_API unsigned qd_waveform_revision(qd_waveform* w);
/* The peaks of `columns` even parts of [from, to) seconds of a channel (0 left, 1 right). Never waits: closer in than
 * the measurement goes, the samples are read on the thread and the revision goes up when they are there. */
QD_API int qd_waveform_columns(qd_waveform* w, int channel, double from, double to, int columns, qd_peak* out);
/* Small pictures of media files for drawing: one thread makes them, `megabytes` of them are kept, and any number of
 * files share it. Ask on every drawing for what it shows; what is no longer asked for is not made. One thread asks. */
typedef struct qd_stills qd_stills;
QD_API qd_stills* qd_stills_new(int megabytes);
QD_API void qd_stills_free(qd_stills* s);
/* Goes up whenever a drawing made before would now come out different. */
QD_API unsigned qd_stills_revision(qd_stills* s);
/* The picture at `time` seconds, `height` pixels high (never larger than the file's own). Never waits: 1 it is there,
 * 2 the nearest one within `within` seconds stands in while it is made, 0 none yet, -1 the file has no picture there.
 * rgba (w*4 bytes a row) stays good until the next call. */
QD_API int qd_stills_get(qd_stills* s, const char* path, double time, double within, int height, const uint8_t** rgba, int* w, int* h);
/* A still of a media file for thumbnails, fitted inside max_w x max_h (aspect kept), as RGBA8. Opens its own
 * decoder, so it is safe to call from any thread while playback runs. rgba = NULL to query the size.
 * Returns 1, or 0 with qd_last_error() (audio-only files have no picture). */
QD_API int qd_media_thumbnail(const char* path, double time, int max_w, int max_h,
                              uint8_t* rgba, int stride, int* out_w, int* out_h);

/* ---- design tokens (the FilmDraft Pro design system, built into the engine)
 * Every token of a theme ("dark", "light", "wireframe") as one flat JSON object {name: value}, with references
 * resolved: colours (#RRGGBB), sizes ("12px"), numbers. NULL with qd_last_error() for an unknown theme.
 * qd_ui_token_themes_json: ["dark","light","wireframe"]. */
QD_API const char* qd_ui_tokens_json(const char* theme);
QD_API const char* qd_ui_token_themes_json(void);

/* Forget every undo step (used after building a new project, so its starting state cannot be undone). */
QD_API void qd_history_clear(qd_project* p);
/* open = 1 ... open = 0: everything done in between is one undo step, named label (NULL or "" = the first edit's name). A
 * drag, or a command that edits several clips, is one step to the person who made it. Groups may nest. */
QD_API void qd_history_group(qd_project* p, int open, const char* label);
/* What was done since the group was opened is undone and forgotten (Cancel in a card that changes things as it is used).
 * The group stays open. */
QD_API void qd_history_drop(qd_project* p);
QD_API int qd_undo(qd_project* p);
QD_API int qd_redo(qd_project* p);
QD_API const char* qd_undo_name(qd_project* p);

/* ---- rendering (program monitor + timeline panel) */
/* Pass rgba = NULL to query the size. quality: 1 full, 0.5 half, 0.25 quarter. */
QD_API int qd_render_frame(qd_project* p, qd_id seq, double time, float quality,
                           uint8_t* rgba, int stride, int* out_w, int* out_h);
/* One video track of the sequence alone (a multi-camera angle): the frame as if the other video tracks were
 * hidden; disabled clips on this track are shown. Same arguments and sizes as qd_render_frame. */
QD_API int qd_render_track_frame(qd_project* p, qd_id seq, qd_id track, double time, float quality,
                                 uint8_t* rgba, int stride, int* w, int* h);
QD_API int qd_render_timeline(qd_project* p, qd_id seq, const qd_timeline_view* view, uint8_t* rgba, int stride);
QD_API int qd_timeline_hit_test(qd_project* p, qd_id seq, const qd_timeline_view* view, int x, int y,
                                qd_timeline_hit* out);

/* ---- export */
/* H.264 with the best encoder of this build; never GPL encoders (unless the engine was built for development
 * with QD_DEVELOPMENT_GPL_ENCODERS). Fails, with qd_last_error, when no H.264 encoder exists: never another coding. */
QD_API int qd_export(qd_project* p, qd_id seq, const char* path, int crf, qd_progress_fn progress, void* user);
/* Stops qd_export and qd_export_run from another thread: the call returns 0 ("export cancelled") and a file it had
 * begun is removed. */
QD_API void qd_export_cancel(qd_project* p);
/* Export Frame: the sequence's frame at `time` (seconds), full size, written to `path`; the format comes from
 * the extension (.png .jpg .tif .webp .exr .psd). Returns 1, or 0 (qd_last_error). */
QD_API int qd_export_frame(qd_project* p, qd_id seq, double time, const char* path);
/* codec: "h264", "hevc", "av1" (best encoder here, GPU first unless hardware = 0) or an exact FFmpeg
 * encoder name. allow_gpl = 0 for closed commercial builds (never libx264/libx265). A codec this build cannot
 * encode is an error (qd_last_error), never a file in another coding; MPEG-4 Part 2 only when asked as "mpeg4".
 * encoder_out (optional, >= 32 bytes): the encoder that was used. */
QD_API int qd_export_ex(qd_project* p, qd_id seq, const char* path, const char* codec, int crf, int hardware,
                        int allow_gpl, char* encoder_out, int encoder_out_size, qd_progress_fn progress, void* user);
/* Audio only: the sequence's sound and no picture at all.
 * format: "mp3" (libmp3lame), "wav" (PCM 16-bit), "m4a" (AAC), "flac", "opus" (libopus) or "aiff" (PCM 16-bit
 * big-endian); or an exact FFmpeg audio encoder name ("pcm_s24le", "libvorbis"...). bitrate is for the lossy
 * codings (0 = 192 kbit/s); FLAC and PCM carry the samples themselves. from/to are seconds (to <= from: to the
 * end). A format this build cannot write is an error (qd_last_error) that says why, never another coding. */
QD_API int qd_export_audio(qd_project* p, qd_id seq, const char* path, const char* format, int bitrate, double from,
                           double to, qd_progress_fn progress, void* user);
/* An image sequence: one still per frame of the range, in `dir`, named <name>_<number>.<ext> with the number zero
 * padded to `digits` and starting at `start_number` (Premiere starts at 1). format: "png", "tiff", "jpeg" or "exr".
 * bit_depth is 8 or 16 for PNG and TIFF and ignored for JPEG; EXR is always 32-bit float. from/to are seconds
 * (to <= from: to the end). Returns how many frames were written, or -1 with qd_last_error(). */
QD_API int qd_export_image_sequence(qd_project* p, qd_id seq, const char* dir, const char* name, const char* format,
                                    int start_number, int digits, double from, double to, int bit_depth,
                                    qd_progress_fn progress, void* user);
/* Every export format this build and this machine can write, grouped video / audio / sequence / still:
 * {"default":"h264-mp4","groups":[{"id","name","formats":[{"id","label","container","extension","codec",
 *  "profile","profiles":[...],"audio","audioLabel","hardware","available","reason"}]}]}
 * A format that cannot run here carries "available": false and the reason in words a person reads. */
QD_API const char* qd_export_formats_json(void);

typedef struct qd_export_options {
    const char* path;    /* the file to write; for an image sequence, the folder */
    const char* name;    /* image sequence: the base name of the frames ("" = "frame") */
    const char* format;  /* an id from qd_export_formats_json ("" = "h264-mp4") */
    const char* profile; /* ProRes / DNxHR profile ("" = the format's own) */
    int crf;             /* quality 0..51 (0 = 20) */
    int hardware;        /* 1 = a GPU encoder first, 0 = the CPU */
    int allow_gpl;       /* 0 for closed builds */
    double from, to;     /* seconds; to <= from = to the end of the sequence */
    int start_number;    /* image sequence: the first frame's number (0 = 1) */
    int digits;          /* image sequence: zero padding (0 = 4) */
    int bit_depth;       /* 0 = the format's own (8, or 16 for PNG and TIFF) */
    /* The sound, when the page offers a coding other than the format's default ("" = the format's own). Only a
     * coding the format's own audioOptions list contains is accepted; anything else is refused with the reason. */
    const char* audio_codec;
    int audio_bitrate;   /* 0 = 192 kbit/s */
    /* The rest of what an export page sets. All 0 / NULL = as before these existed. */
    int rate_control;    /* 0 = by quality (crf), 1 = CBR, 2 = VBR in one pass; an encoder set by a profile ignores it */
    double target_mbps;  /* for CBR and VBR: megabits a second */
    double max_mbps;     /* for VBR; under the target = the target */
    int key_frame_distance; /* frames between key frames; 0 = two seconds */
    const char* video_profile; /* H.264: "baseline", "main" or "high" ("" = the encoder's choice) */
    int width;           /* the file's width when smaller than the sequence's (the height follows); 0 = the sequence's */
    int audio_sample_rate; /* Hz; 0 = the sequence's */
    int audio_channels;  /* 1 or 2; 0 = the sequence's */
    int use_previews;    /* 1 = take the rendered previews where there are any */
    int no_audio;        /* 1 = a video file with its picture and no sound */
    const char* extras;  /* JSON: what is put on for this file alone (engine/include/qd/media/ExportQueue.h lists it) */
} qd_export_options;

/* One export, whatever the format is: a video file, an audio file, an image sequence or a single still. The format
 * decides; a format this machine cannot run is refused with the reason and writes nothing. For a still, `path`
 * must end in the format's own extension. encoder_out (optional, >= 32 bytes) receives the encoder that was used
 * ("" for a sequence or a still). Returns 1, or 0 with qd_last_error().
 * The picture is written at the sequence's own size and rate: the engine renders the sequence, and a size or rate
 * the sequence does not have is not something this call pretends to make. */
QD_API int qd_export_run(qd_project* p, qd_id seq, const qd_export_options* o, char* encoder_out, int encoder_out_size,
                         qd_progress_fn progress, void* user);

/* ---- background export queue (foundation for DraftEncoder and the Export Queue panel)
 * Each queued job captures a snapshot of the project so editing continues safely while exports run
 * sequentially in FIFO order on a background worker thread. */
/* Enqueue an export job (returns job id, or 0 on validation error — see qd_last_error()). */
QD_API qd_id qd_export_queue_add(qd_project* p, qd_id seq, const qd_export_options* o);
/* JSON object: {"running","paused","activeJob","counts":{...},"jobs":[{"id","sequenceId","sequenceName",
 * "path","format","formatLabel","encoder","width","height","state","progress","elapsedSeconds","etaSeconds",
 * "outputBytes","completionOrder","error"}]}. */
QD_API const char* qd_export_queue_list_json(qd_project* p);
/* Cancel a waiting or exporting job (1 if canceled, 0 if unknown or already finished). */
QD_API int qd_export_queue_cancel(qd_project* p, qd_id job);
/* Start (or resume from pause) the background export worker (1 ok, 0 error). */
QD_API int qd_export_queue_start(qd_project* p);
/* Pause dispatching subsequent waiting jobs until qd_export_queue_start is called again. */
QD_API int qd_export_queue_pause(qd_project* p);
/* Re-queue a failed or canceled job back to waiting (1 if re-queued, 0 otherwise). */
QD_API int qd_export_queue_retry(qd_project* p, qd_id job);
/* Remove done, failed, and canceled jobs from the queue list; returns the count removed. */
QD_API int qd_export_queue_clear_finished(qd_project* p);
/* Wait until the queue is idle (no active job and either no waiting jobs or paused). Returns 1 if idle, 0 on timeout. */
QD_API int qd_export_queue_wait(qd_project* p, int timeout_ms);

/* ---- export presets (.fdpreset)
 * The settings of one export - the format row, the profile, the quality, the GPU, the sound coding and rate, a
 * still's bit depth - kept under a name in a folder, and handed to another machine as one file. Nothing in a preset
 * belongs to the machine that wrote it: no output path, no range, no sequence. The list is the export matrix's own,
 * so a preset naming a format, a profile or a sound this build and this machine cannot write is listed with
 * "available": false and the reason in words a person reads, never offered and then failed at the muxer. */
typedef struct qd_export_preset {
    char name[64];
    char format[48];      /* an id from qd_export_formats_json ("" = "h264-mp4") */
    char profile[24];     /* ProRes / DNxHR profile ("" = the format's own) */
    char audio_codec[32]; /* "" = the format's own sound */
    int crf;              /* quality 0..51 (0 = the format's own, 20) */
    int hardware;         /* 1 = let the GPU encode when this machine has an encoder */
    int audio_bitrate;    /* 0 = the format's own rate */
    int bit_depth;        /* stills: 0 = the format's own */
    int available;        /* 0 when this build or this machine cannot write it now */
    char reason[256];     /* why not, in words a person reads ("" when it can) */
} qd_export_preset;

/* Every preset in `dir` as the program shows it: {"dir":"...","presets":[{"name","format","formatLabel",
 * "profile","crf","hardware","audioCodec","audioBitrate","bitDepth","available","reason","path"}]}. A file that
 * cannot be read is listed with "available": false and its reason rather than dropped. A folder that does not exist
 * is an empty list. */
QD_API const char* qd_export_presets_json(const char* dir);
/* Save the settings `o` carries under `name` in `dir` as <name>.fdpreset (an existing file of that name is replaced).
 * path_out (optional, >= 32 bytes) receives the file written. Returns 1, or 0 with qd_last_error(). */
QD_API int qd_export_preset_save(const char* dir, const char* name, const qd_export_options* o, char* path_out,
                                 int path_out_size);
/* Read one .fdpreset file. Returns 1, or 0 with qd_last_error() for a file that is not a preset or comes from a
 * newer build. A preset this build cannot write is still read, with available 0 and the reason. */
QD_API int qd_export_preset_read(const char* path, qd_export_preset* out);
/* Put a preset's settings onto `o`, leaving its path, name and range alone. `preset` must outlive `o`: the strings
 * `o` points at are the preset's own. */
QD_API void qd_export_preset_options(const qd_export_preset* preset, qd_export_options* o);
/* Copy a preset file from another machine into `dir`, refusing a file that is not a preset; a name already taken
 * gets a numbered file instead of replacing what is there. path_out (optional) receives the file written. */
QD_API int qd_export_preset_import(const char* dir, const char* source, char* path_out, int path_out_size);
/* Copy the preset called `name` in `dir` out to `dest`, for another machine. Returns 1, or 0 with qd_last_error(). */
QD_API int qd_export_preset_export(const char* dir, const char* name, const char* dest);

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
/* How much of this computer's memory the program may use, in GB, out of what is installed; 0 = as the engine sees fit. The
 * pictures kept to save work later are held to it from then on. */
QD_API void qd_memory_share_set(double gigabytes);

/* ---- interop: Adobe Photoshop */
/* Opens a .psd/.psb and composites its layers. rgba = NULL to query size. */
QD_API int qd_psd_render(const char* path, uint8_t* rgba, int stride, int* out_w, int* out_h, int* out_layers);
/* JSON description of the PSD layers (name, bounds, opacity, blend, visible). Valid until next call. */
QD_API const char* qd_psd_layers_json(const char* path);

/* The licence each linked FFmpeg library states at run time: {"backend","libraries":{name:{licence,gpl,nonfree}}} */
QD_API const char* qd_media_licence_json(void);

/* ---- GPU (Vulkan: NVIDIA / AMD / Intel / Apple via MoltenVK) */
/* JSON array of adapters: [{index,name,vendor,api,discrete,software,memoryMB}] */
QD_API const char* qd_gpu_list_json(void);
QD_API int qd_gpu_select(int index /* -1 = best */);
/* backend: 0 = auto, 1 = CPU only, 2 = GPU only */
QD_API int qd_render_set_backend(qd_project* p, int backend);
QD_API const char* qd_render_backend_name(qd_project* p);

/* ---- audio effects (of a clip, or with clip = 0 of a strip of the mixer: a track, a submix, the mix).
 * qd_clip_effect_edit takes the strip's id in place of the clip's. */
QD_API qd_id qd_audio_effect_add(qd_project* p, qd_id seq, qd_id track, qd_id clip, const char* type);
/* The sound that reaches an effect (after 0), or that comes out of it (after 1), at `time` seconds of the sequence:
 * `bins` levels in dBFS, evenly spaced by ratio from 20 Hz to 20 kHz. owner: the clip or the audio track the effect is on.
 * Returns bins, or 0 when nothing can be told there (a submix, the mix, a moment without sound). */
QD_API int qd_sound_spectrum(qd_project* p, qd_id seq, qd_id owner, qd_id effect, double time, int after, float* db, int bins);
QD_API int qd_audio_effect_set(qd_project* p, qd_id seq, qd_id track, qd_id clip, qd_id effect,
                               const char* param, double value, double time);

/* ---- Draft Link: live clip from another EffectDraft Suite document (.qdmotion in .qdmovie...) */
QD_API qd_id qd_clip_add_linked(qd_project* p, qd_id seq, qd_id track, const char* document_path,
                                qd_id linked_sequence /* 0 = first */, double start);

/* ---- Nested sequences and speed */
/* The same as qd_edit_insert (insert 1) or qd_edit_overwrite (0) with another sequence of the project: its picture on
 * video_track and its sound on audio_track, linked. Returns how many clips, or -1. */
QD_API int qd_edit_nest(qd_project* p, qd_id seq, qd_id nested_sequence, double at, qd_id video_track, qd_id audio_track, int insert,
                        qd_id* out_ids, int max_ids);
/* One undo step each. A project keeps one sequence, and one that lies in another is not removed: 0 with the reason. */
/* A copy of the sequence, with all it holds, under `name` (null: its own name and "Copy"). One step to undo. */
QD_API qd_id qd_sequence_duplicate(qd_project* p, qd_id seq, const char* name);
QD_API int qd_sequence_rename(qd_project* p, qd_id seq, const char* name);
QD_API int qd_sequence_remove(qd_project* p, qd_id seq);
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
/* The same, with how gently each ramp leaves and arrives (bend, 0..1, may be NULL) and the length the clip then has: for it
 * and its own sound, up to the next clip, or moving what follows along (ripple). qd_clip_speed_keys_json reads them:
 * [{"at", "speed": percent, "ramp", "bend"}], [] without time remapping. */
QD_API int qd_clip_set_speed_keys(qd_project* p, qd_id seq, qd_id clip, const double* times, const double* speed_percent,
                                  const int* ramp, const double* bend, int n, double duration, int ripple);
QD_API const char* qd_clip_speed_keys_json(qd_project* p, qd_id seq, qd_id clip);
/* Freeze the frame at timeline time `at` for `length` seconds (the clip gets longer). */
QD_API int qd_clip_insert_frame_hold(qd_project* p, qd_id seq, qd_id clip, double at, double length, int ripple);
/* 0 = frame sampling, 1 = frame blending, 2 = optical flow (in-betweens for slow motion / frame-rate changes). */
QD_API int qd_clip_set_frame_interpolation(qd_project* p, qd_id seq, qd_id clip, int mode);

/* ---- Scopes and loudness */
/* Engine-drawn scope of the frame at `time`: kind = "waveform", "parade", "rgb", "vectorscope" or "histogram".
 * "trace:<name>" draws the measurement alone, with no scale and no labels, for an interface that draws its own: the first
 * row is the top of the range and the last the bottom. Names: luma (-20 to 120 %), rgb, yc, yc-luma, parade-rgb,
 * parade-yuv, parade-rgb-white, parade-yuv-white (0 to 100 %), vector-yuv, vector-hls, vector-shadows, vector-midtones,
 * vector-highlights, histogram. Then any of ";clamp" (values outside 0 to 100 % count at the edge), ";601", ";2020".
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
/* The sound of the room in [from, to) seconds of a file, made from its quiet moments as long as is asked for and written to
 * out_path (WAV, 48 kHz, as many channels as the file has, two at most). Takes its time: call it from a thread of its own;
 * progress returns 0 to stop. 1, or 0 with qd_last_error(). */
QD_API int qd_room_tone_make(qd_project* p, const char* path, double from, double to, double seconds, const char* out_path, int (*progress)(double done, void* user), void* user);
/* The same figures as text, {"integrated","range","truePeak","samplePeak","rms","momentary","shortTerm","seconds"} (null: silence),
 * of the mix (track and clip 0), of one track alone, or of one clip alone, whatever plays with it. end <= start: all of it.
 * Takes its time: call it from a thread of its own; progress returns 0 to stop. NULL with qd_last_error(). */
QD_API const char* qd_sound_measure_json(qd_project* p, qd_id seq, qd_id track, qd_id clip, double start, double end, int (*progress)(double done, void* user), void* user);
/* Momentary loudness (400 ms window) at each hop across [start, end), for ducking: {"hop":0.05,"from":2.0,
   "lufs":[...]}. A null entry is a hop where nothing was playing. hop <= 0 asks for 0.05 s. */
QD_API const char* qd_sequence_loudness_envelope_json(qd_project* p, qd_id seq, double start, double end, double hop);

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

/* ---- graphics templates (Essential Graphics: JSON + assets over graph/anim/text, Arabic RTL-ready) */
/* JSON array of the 10 built-in templates (metadata + editable slots). */
QD_API const char* qd_template_list_json(void);
/* Full JSON of a built-in template by id (or NULL; see qd_last_error). */
QD_API const char* qd_template_get_json(const char* template_id);
/* Load and validate a template JSON file from disk (resolves relative assets safely; returns normalized JSON or NULL). */
QD_API const char* qd_template_load_json(const char* path);
/* Validate and atomically save a template JSON document to disk (1 ok, 0 error). */
QD_API int qd_template_save(const char* template_json, const char* path);
/* Place a template on a video track as an editable generator clip (undoable).
 * template_id_or_json: built-in id (e.g. "builtin.lower_third"), raw JSON, or file path.
 * overrides_json: optional JSON object mapping slot id -> value (NULL or "" uses defaults).
 * duration: <= 0 uses the template's defaultDuration (or overrides.duration). Returns new clip id or 0. */
QD_API qd_id qd_template_add_clip(qd_project* p, qd_id seq, qd_id track, const char* template_id_or_json,
                                  const char* overrides_json, double start, double duration);
/* Current template metadata, slot definitions, and slot values for a template clip (or NULL). */
QD_API const char* qd_template_clip_slots_json(qd_project* p, qd_id seq, qd_id clip);
/* Update editable slots on an existing template clip without opening MotionDraft (undoable; 1 ok, 0 error). */
QD_API int qd_template_clip_set_slots(qd_project* p, qd_id seq, qd_id clip, const char* overrides_json);

/* ---- speech-to-text & subtitles (whisper.cpp, MIT — Arabic RTL & English; models downloaded on demand) */
/* JSON object: {"modelsDir","backend","gpuAvailable","bundledInInstaller":false,"models":[...]}. */
QD_API const char* qd_transcribe_models_json(void);
/* Override the cache folder for downloaded Whisper models (NULL or "" restores the default user cache dir). */
QD_API int qd_transcribe_set_models_dir(const char* dir);
/* Download and SHA-256 verify a catalog Whisper model. user_consent MUST be non-zero (explicit user consent);
 * otherwise returns 0 with a message explaining the required download. Returns 1 on success, 0 on error. */
QD_API int qd_transcribe_download_model(const char* model_id, int user_consent, qd_progress_fn progress, void* user);
/* Start a background transcription job (returns job id or 0 on error).
 * options_json: {"mediaPath":"..." | "sequence":id, "from":0, "to":0, "language":"ar|en|auto",
 *                "model":"base" | "modelPath":"...", "expectedSha256":"...", "allowDownload":false,
 *                "useGpu":true, "translate":false, "maxCharsPerLine":42, "maxLines":2, "rtlMarks":true}.
 * p may be NULL when transcribing a mediaPath directly; required when "sequence" is set. */
QD_API qd_id qd_transcribe_start(qd_project* p, const char* options_json);
/* Live/final status JSON: {"id","state","progress","backend","model","language","detectedLanguage",
 * "segmentCount","segments":[{"start","end","text","wrappedText","rtl"}],"error"}. */
QD_API const char* qd_transcribe_status_json(qd_id job_id);
/* Completed SubRip (.srt) string for a finished job (or NULL with qd_last_error). */
QD_API const char* qd_transcribe_result_srt(qd_id job_id);
/* Cooperatively cancel a running transcription job (1 ok, 0 error). */
QD_API int qd_transcribe_cancel(qd_id job_id);
/* Wait for a transcription job to finish (timeout_ms <= 0 waits indefinitely). Returns 1 done, 0 timeout, -1 error. */
QD_API int qd_transcribe_wait(qd_id job_id, int timeout_ms);
/* Place an RTL-aware subtitle clip on a video track (undoable; returns clip id or 0).
 * options_json (optional): {"font","fontSize","textColor":[r,g,b,a],"bgColor":[r,g,b,a],"maxCharsPerLine","maxLines","language"}. */
QD_API qd_id qd_subtitle_add_clip(qd_project* p, qd_id seq, qd_id track, const char* text, double start,
                                  double duration, const char* options_json);
/* Place every segment of a finished transcription job onto `track` (track == 0 creates a "Subtitles" video track).
 * Returns number of subtitle clips added, or -1 on error. */
QD_API int qd_transcribe_apply_to_timeline(qd_project* p, qd_id seq, qd_id track, qd_id job_id,
                                           const char* options_json);
/* Captions from a SubRip (.srt) file, on `track` or on a new "Subtitles" track (0). options_json as for
 * qd_subtitle_add_clip. Returns how many, or -1 on error. */
QD_API int qd_captions_import(qd_project* p, qd_id seq, qd_id track, const char* srt_path, const char* options_json);
/* ---- audio capture (WASAPI input on Windows + virtual test devices on Linux/CI) */
typedef struct qd_audio_capture qd_audio_capture;
/* JSON array of capture devices: [{"id","name","isDefault","isVirtual","sampleRate","channels"}]. */
QD_API const char* qd_audio_capture_devices_json(void);
/* Allocate/free an audio capture session handle. */
QD_API qd_audio_capture* qd_audio_capture_create(void);
QD_API void qd_audio_capture_free(qd_audio_capture* cap);
/* Select input device by id (NULL or "" = default). Returns 1 on success, 0 on error (qd_last_error). */
QD_API int qd_audio_capture_set_device(qd_audio_capture* cap, const char* device_id);
/* Start capturing audio. wav_path NULL/"" runs monitor-only (live levels, no file); non-empty writes PCM-16 WAV.
 * sample_rate <= 0 defaults to 48000; channels <= 0 defaults to 1. Returns 1 on success, 0 on error. */
QD_API int qd_audio_capture_start(qd_audio_capture* cap, const char* wav_path, int sample_rate, int channels);
/* Stop capturing and finalize the WAV header if recording. Returns 1 on success, 0 on error. */
QD_API int qd_audio_capture_stop(qd_audio_capture* cap);
/* Live instantaneous linear peak level (0..1) across channels while active (0 when stopped). */
QD_API double qd_audio_capture_level(qd_audio_capture* cap);
/* JSON object with live/final status: active, recording, isVirtual, deviceId, deviceName, outputPath,
 * sampleRate, channels, durationSec, framesCaptured, peakLevel, rmsLevel, peakDb, rmsDb, channelPeaks, lastError. */
QD_API const char* qd_audio_capture_status_json(qd_audio_capture* cap);

#ifdef __cplusplus
}
#endif
#endif /* QASSIMZ_DRAFT_H */
