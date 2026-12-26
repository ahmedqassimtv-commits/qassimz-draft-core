# تسليم: إدارة الألوان (REG-336، فرع `team/colour`)

الملف ده بيقول كل حاجة اتعملت إزاي وليه، وبيتحدّث مع كل commit. آخر تحديث: 26 ديسمبر 2026.

## الفكرة في سطرين

- المحرك شغال داخليًا على Rec. 709 خطي. لون الملف بيتحوّل للمساحة دي **مرة واحدة، وقت قراية الفريم**، قبل أي مؤثر. فالمعالج والكارت بياخدوا نفس الصورة، ومفيش شيدر لون منفصل لازم يتطابق.
- المسار: بيانات الفريم ← `FFmpegReader::convert` ← `color::MediaDecoder` (جدول المنحنى، ثم مصفوفة الألوان، ثم ضبط السطوع) ← باقي المحرك.

## إيه اتعمل وإزاي

| المشكلة | اتحلت إزاي، وليه كده | الملفات والدوال | الدليل | الفاضل |
|---|---|---|---|---|
| تصوير اللوج (S-Log وغيره) كان بيظهر باهت كأنه Rec. 709 | قايمة مساحات (`mediaSpaces`) بمعادلات الشركات المنشورة. جدول 65536 قيمة لكل منحنى بدل `pow` لكل بكسل | `engine/src/color/ColorManagement.cpp` (`decode`/`encode`/`chroma`)، `MediaSpaces.cpp` (`MediaDecoder`) | `color_camera_curves_are_the_published_ones`: 12 منحنى × 5 نقط ضد colour-science 0.4.7، والرمادي 18% بأكواد الشركات | LogC3 بمنحنى EI 800 بس |
| شركات بتدي المنحنى على الكود الخام (code/1023) والملف نفسه video range، فالأسود بيطلع غلط | `MediaSpace::rawCodes`: swscale بيقرا السطوع كأنه full range واللون بيتضبط بـ 876/896، فالكود بيرجع زي ما اتكتب ومفيش قص فوق 940 | `FFmpegReader.cpp` (`FrameToRgb::prepare`) | `color_a_file_set_to_log_by_hand` بـ 10 بت و8 بت | ARRI وApple منحنياتهم على الصورة نفسها، فـ `rawCodes` عندهم false عن قصد |
| الملف بيتقري بإيه لو محدش اختار | من الـ tags، ومن XML كاميرات Sony جوه الـ MP4 أو جنبه (`C0001M01.XML`) | `mediaSpaceOfTags`، `cameraSpaceOf`، `cameraSpaceOfXml` | `color_the_camera_says_its_log` بملفات معمولة في الاختبار | مفيش ملف من كاميرا حقيقية اتجرب. باقي الشركات: اختيار باليد |
| المشاريع القديمة ما ينفعش شكلها يتغير | `ProjectPanel::detectColor`: شغال في مشروع جديد، ومقفول في أي مشروع محفوظ قبل كده. HLG وPQ فاضلين زي ما كانوا | `ProjectPanel.cpp`، `qd_project_new`، `MediaPool::setDetectColor` | `color_settings_are_kept_and_old_projects_stay_as_they_were`، `color_hdr_video_looks_as_it_did` | |
| اختيار المساحة باليد | حقل في `Interpretation` نفسها، فالحفظ والـ undo ومفاتيح الكاش موجودين جاهزين | `Interpretation::colorSpace`، `Editor::setMediaColorSpace`، `qd_media_set_color_space` | `color_through_the_c_api` | EXR (ضوء خطي) مرفوض بسبب واضح |
| ضبط السطوع كان دايمًا شغال وممكن يتعمل مرتين | إعداد للسيكونس بيوصل لقارئ الملف. قارئ تاني بيتفتح بس لو الملف فيه ضوء فوق الأبيض والطريقة مش الافتراضية. الافتراضي By Channel لأنه المنحنى القديم | `Sequence::toneMap`، `ToneCommand` في `SequenceFormat.cpp`، `toneMapRgb`، `MediaPool::open`، `Renderer::clipSource` | `color_tone_mapping_methods`، `color_the_card_and_the_processor_agree` | Highlight Saturation وKnee وGamut compression |
| البروكسي لازم يبان زي الأصل | بروكسي من غير tags بيتقري بمساحة الأصل. ولو الأصل HDR والمطلوب مش ممكن من البروكسي، بيتقري الأصل | `MediaPool::open` في `Project.cpp` | `color_a_proxy_is_read_as_its_original` (حالة اللوج) | حالة HDR مالهاش اختبار |
| التصدير بنسخ الفريمات كان هيتخطى تحويل اللون | `passThroughSource` بيرفض أي ملف متفسر، و`compressedFormat` كمان | `Renderer.cpp`، `FFmpegReader.cpp` | `lastExportStats().copied == 0` في اختبار الحفظ | |
| تصدير HDR كان مرفوض | HEVC بـ 10 بت من الصورة الخطية نفسها مش من الـ 8 بت. الأبيض = 75% HLG و203 شمعة في PQ، نفس أرقام القراية | `FFmpegWriter::prepareHdr`، `EncodeSettings::hdr`، `extras.hdr` في `ExportQueue.cpp` | `color_an_hdr_file_keeps_the_light_over_white`: كتابة وقراية بـ x265 | مفيش MaxCLL ولا mastering metadata. برنامج الترميز المنفصل 8 بت فبيرفض. كارت المالك ما اتجربش |
| الصفحة في الواجهة | إعدادات السيكونس، وInterpret Footage، وتاب Settings في Draft Color، وColor Space في التصدير | `ProjectTools.cpp`، `ItemCommands.cpp`، `LumetriPanel.cpp` (`paintLumetriSettings`)، `Modes.cpp` | `filmdraft_colour_management_page` (اتكتب، ولسه ما اتشغلش) | صور عربي وفاتح لسه |
| الصور الصغيرة كانت بلون اللوج | نفس مساحة الملف بتتبعت لصانع الصور، والقديم بيتمسح لما تتغير | `qd_stills_color`، `qd_media_thumbnail_in`، `Editor::tellStills`، `askThumb` | لسه: الكود بيتترجم بس | تتأكد بصورة |

## تزوّد كاميرا جديدة إزاي

1. منحنى في `Transfer` بـ `decode` و`encode`، والألوان في `Primaries` و`chroma`.
2. سطر في `mediaSpaces()`، وحدد `rawCodes` من ورقة الشركة.
3. سطر في **آخر** `colorSpaces()`: مؤثر Color Space Transform بيحفظ اختياره بالترتيب، فأي سطر في النص يغيّر مشاريع محفوظة.
4. أرقام الشركة في أول اختبار في `tests/test_color_media.cpp`.

## قبل الدمج

- `FFmpegReader.cpp` و`Renderer.cpp` و`Playback.cpp` و`Media.h` بيتعدلوا كمان في فرع السرعة، فالتعارض متوقع. أهم حاجة تفضل: `asCoded` يرجّع null لما `m_space` مش plain.
