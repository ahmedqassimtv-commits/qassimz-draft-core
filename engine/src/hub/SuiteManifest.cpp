// Draft Core engine - the FilmDraft Pro suite manifest: every app, in qcore::app's manifest format. Parsed and
// validated by qcore::app::app_registry when the engine first needs it (hub/Hub.cpp); a test parses it too.
#include <string>

namespace qd::hub::detail {

extern const char* const kSuiteManifest = R"({
  "schemaVersion": "1.0.0",
  "suiteName": "EffectDraft Suite",
  "apps": [
    {
      "id": "draft-space",
      "displayName": "EffectDraft Suite",
      "adobeEquivalent": "Creative Cloud Desktop",
      "category": "manager",
      "wave": 0,
      "maturity": "L1",
      "status": "active_on_main",
      "nativeExtension": null,
      "workerProfile": "suite-manager",
      "engineDependencies": ["qd-hub", "qcore-security", "qcore-storage"]
    },
    {
      "id": "filmdraft-pro",
      "displayName": "FilmDraft Pro 2027",
      "adobeEquivalent": "Adobe Premiere Pro",
      "category": "creative",
      "wave": 1,
      "maturity": "L1",
      "status": "active_on_main",
      "nativeExtension": ".fdproj",
      "workerProfile": "video-editing",
      "engineDependencies": ["qd-timeline", "qd-render", "qd-playback", "qcore-interchange", "qcore-image", "qcore-host"]
    },
    {
      "id": "motion-draft-pro",
      "displayName": "MotionDraft Pro",
      "adobeEquivalent": "Adobe After Effects",
      "category": "creative",
      "wave": 2,
      "maturity": "L0",
      "status": "planned",
      "nativeExtension": ".qdmotion",
      "workerProfile": "motion-graphics",
      "engineDependencies": ["qd-graph", "qd-render", "qcore-plugin"]
    },
    {
      "id": "foto-draft",
      "displayName": "FotoDraft",
      "adobeEquivalent": "Adobe Photoshop",
      "category": "creative",
      "wave": 2,
      "maturity": "L0",
      "status": "planned",
      "nativeExtension": ".qdphoto",
      "workerProfile": "raster-imaging",
      "engineDependencies": ["qd-image", "qcore-image", "qcore-color"]
    },
    {
      "id": "sound-draft",
      "displayName": "AudioDraft",
      "adobeEquivalent": "Adobe Audition",
      "category": "creative",
      "wave": 2,
      "maturity": "L0",
      "status": "planned",
      "nativeExtension": ".qdsound",
      "workerProfile": "audio-editing",
      "engineDependencies": ["qd-audio"]
    }
  ]
})";

} // namespace qd::hub::detail
