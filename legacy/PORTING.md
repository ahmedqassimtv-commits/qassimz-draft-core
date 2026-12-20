# legacy/: الكود القديم اللي مستني يتنقل جوه المحرك

الفولدر ده فيه مكتبتين اتكتبوا قبل Draft Core، في ريبوهات منفصلة. اتنقلوا هنا كما هما عشان الريبوهات القديمة تتمسح والشغل يبقى في مكان واحد.

| الفولدر | جاي منين | آخر commit هناك |
|---|---|---|
| `vfx_core_lib/` | `ahmedqassimtv-commits/EffectDraft` | `14b18f4ad612cd504e33560ab6d9234bb6675236` (9 ديسمبر 2026) |
| `ps_engine/` | `ahmedqassimtv-commits/fotodraft` | `430074ae1e1f54f9bbcaa4640720de7d33cf3e99` (9 ديسمبر 2026) |

مستبعد من النقل: `models/u2netp.onnx` (موديل U²-Net لفصل الخلفية، 4.5 ميجا). لو احتجناه بعدين، نجيبه من مصدره الأصلي ونسجّل رخصته في `docs/LICENCES.md`، وما نحطّوش في الريبو.

## القواعد

- **الفولدر ده مش بيتبني، ومش جزء من المحرك.** ممنوع تعمل `add_subdirectory` ليه، أو تـ link بيه، أو تعمل include منه.
- النقل بيحصل **جزء جزء، وكل جزء في PR لوحده**: الكود بيتكتب من جديد جوه `engine/` على أنواع المحرك (`qd::Image` و`Rational` و`Result` و`Node::px`)، ومعاه مسار GPU بـ Vulkan ومرآة CPU، واختبارات بتقارن الاتنين، واختبارات الأرقام من الـ test suite القديم.
- قبل ما تنقل جزء، **دوّر إذا كان موجود في المحرك أصلاً**. لو موجود، خد بس الحالات اللي ناقصة منه.
- لما جزء يتنقل، علّم عليه ✅ هنا. ولما كل الجدول يخلص، الفولدر كله يتمسح.

## vfx_core_lib → المحرك (أساس MotionDraft Pro)

| الملف القديم | المكان في المحرك | ملاحظة |
|---|---|---|
| `keying` | `engine/effects` | راجع الـ keyer الموجود في `VideoEffects` الأول |
| `point_tracker`، `planar_tracker`، `stabilizer` | جزء جديد `engine/track` | أكبر حاجة ناقصة عندنا. Stabilizer بيستخدم التتبّع |
| `camera_tracker_3d` | `engine/track` | بعد التتبّع 2D، ومحتاج الـ 3D |
| `optical_flow` | `engine/image` | قارن بـ `FrameInterp` |
| `rotoscope`، `inpainting` | `engine/effects` + أقنعة التايم لاين | |
| `particle_system` | `engine/effects` | |
| `blur_sharpen`، `distort`، `stylize`، `add_grain`، `extended_effects`، `generate_transitions`، `stereo_3d_glasses`، `focus_hunting` | `engine/effects` | كتير منها موجود. خد الناقص بس |
| `color_correction`، `color_management` | — | موجودين في `engine/color` و`qcore-color`. ما تنقلهمش، قارن الاختبارات بس |
| `compositor`، `keyframe_engine`، `mfr_scheduler` | — | موجودين في `engine/render` و`engine/anim`. ما تنقلهمش |
| `audio_dsp` | `engine/audio` | قارن بـ `AudioEffects`، وخد الناقص (flanger، tone generator) |
| `ai/ai_inference_onnx` | جزء الذكاء الاصطناعي لما يتبني | محتاج قرار ONNX Runtime ورخصته |
| `gpu/*`، `shaders/*`، `encode_callback_bridge` | — | ما بتتنقلش. المحرك عنده Vulkan وتصدير بتوعه |

## ps_engine → المحرك (أساس FotoDraft وDrawDraft)

| الملف القديم | المكان في المحرك | ملاحظة |
|---|---|---|
| `brush/brush_engine` | جزء جديد `engine/paint` | الفرش: أهم حاجة هنا |
| `selection/selection_engine` | `engine/paint` أو `engine/image` | التحديد |
| `canvas/tiled_canvas`، `cache/tile_cache` | `engine/paint` | لوحة بالبلاطات للصور الكبيرة |
| `history/history_engine` | — | المحرك عنده `UndoStack`. ما تنقلوش |
| `layers`، `compositing`، `formats/psd_codec`، `color`، `typography`، `filters`، `export`، `import` | — | موجودين في المحرك و`qcore` (PSD والطبقات والنص والألوان). قارن بس |
| `application`، `ui`، `plugins`، `gpu` | — | ما بتتنقلش |
