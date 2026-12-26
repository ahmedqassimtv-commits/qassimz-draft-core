# تسليم شغل الصوت (فرع `team/sound`، سجل REG-337)

الملف ده بيتحدّث مع كل commit. كل صف: المشكلة، اتحلت إزاي وليه كده، فين، وإيه اللي بيثبتها، وإيه اللي فاضل.

**الحالة دلوقتي (26 ديسمبر 2026):** الكود اتكتب كله وعدّى فحص التركيب (syntax) على Linux، و`AudioOutput.cpp` على MinGW. البناء الكامل والاختبارات والصور لسه ما خلصوش، فعمود الإثبات بيقول «اتقاس» للي اتشغّل فعلاً و«مكتوب، لسه ما اتشغلش» لغيره.

| المشكلة | اتحلت إزاي، وليه كده | الملفات والدوال | الإثبات | اللي فاضل |
|---|---|---|---|---|
| المزج ستيريو بس | السيكونس ليه صيغة مزج بتتحدد وقت إنشائه: Stereo أو 5.1 أو Mono أو Multichannel (1 لـ 32). بتتحسب من عدد القنوات وعلامة `multichannel`، فالمشاريع القديمة بتتقري زي ما هي ومفيش مفتاح جديد بيتكتب في ملفها. السيكونس دايماً بيتمزج بقنواته هو، وأي عدد تاني بيتعمل منه بعدها | `qd/audio/Channels.h`، `Sequence::mixFormat`، `Renderer::renderAudio`، `qd_sequence_add_mixed`، `qd_sequence_mix`، الواجهة `ui/Dialogs.cpp` (New Sequence > Tracks) و`ui/ProjectTools.cpp` (Sequence Settings، للعرض بس) | `surround_*` و`multichannel_*` في `tests/test_multichannel.cpp`: مكتوب، لسه ما اتشغلش. بصمة الستيريو القديمة محفوظة للمقارنة: مسار الستيريو العادي فضل بنفس السطور القديمة (`mixInto`) عشان النتيجة تطلع بت ببت | تشغيل المقارنة بعد البناء |
| نوع التراك | Standard وMono و5.1 وAdaptive، بيتحدد عند الإنشاء. كليب قنواته غير التراك بيتحوّل له، ومش بيترفض زي Premiere | `Track::sound`، `Renderer::clipChannels`، `audio::trackChannels`، `qd_track_add_sound`، Add Tracks | `multichannel_tracks_play_into_the_channels_they_are_given`: لسه | رفض الكليب المخالف زي Premiere: قرار مفتوح |
| توزيع قنوات الخرج | قناع بت لكل قناة في التراك (`routes`). Standard وMono بيتوزعوا أزواج، والباقي قناة بقناة | `Track::routes`، `audio::placeShares`، `qd_track_set_routes`، `ui/Surround.cpp` (`openRoutes`)، والدخول من قايمة الخرج في الميكسر | نفس الاختبار: لسه | مفيش أمر في قايمة رأس التراك |
| مكان الصوت في 5.1 | نفس قانون القدرة المتساوية بتاع الستيريو، يمين/شمال وقدام/ورا، ونسبة للوسط من اللي بين السماعتين بس، ومستوى LFE منفصل. كلهم ليهم كيفريمات وأتمتة. القيم بتتحسب كل 256 عينة من أول السيكونس عشان النتيجة ما تتغيرش بحجم البلوك | `Track::level`، `placeShares`، `along` جوه `renderAudio`، `paintSurroundTray`، و`moveLevel`/`releaseLevel` بقوا بالاسم مش `bool pan` | `surround_a_track_stands_among_the_speakers`، `surround_is_the_same_in_any_blocks`: لسه | البداية: المؤشر في النص (مصدر جامعة Emerson)، الوسط 0 وLFE مقفول: اختيارنا، ما لقيناش مصدر |
| 5.1 في سماعتين | الأوزان اللي حد في منتدى Adobe قاسها من Premiere: ‏1 و2/3 و4/9 مقسومين على مجموعهم، فمفيش تشبع. الافتراضي Front + Rear + LFE زي لوحة التصميم عندنا | `foldShares`، `qd_mixdown_set`، Preferences > Audio | `channels_every_device_hears_all_of_the_mix`: لسه | الافتراضي الحقيقي في Premiere مش متأكدين منه |
| الصوت بيسكت أو يروح لجنب مع جهاز قنواته مختلفة، أو لما الجهاز يتغير وهو شغال | البث بيتفتح بعدد قنوات الجهاز، وإحنا اللي بنوزّع (`DeviceFold`) مش Windows. بيتحسب من جديد مع كل فتح، فالجهاز الجديد بياخد توزيعه. القنوات المرقّمة بتتسمع كلها شمال ويمين بالدور، عكس Premiere اللي بيسمّع أول اتنين بس | `audio::DeviceFold`، `WasapiOutput::stream` | `channels_a_device_is_fed_without_asking_for_memory`: لسه | تجربة على Windows حقيقي بجهاز 5.1 وتغيير جهاز |
| حجز ذاكرة على خيط كارت الصوت | كان فيه حجز في `pullAudio` وفي `fill`. اتشالوا، والعداد بقى بحجم ثابت وغرفة محجوزة لأربع ساعات، وأرقام العدادات بـ `try_lock` | `Playback.cpp`، `Loudness.cpp` (`reserve`)، `AudioOutput.cpp` | `playback_hands_sound_over_without_asking_for_memory`: لسه | **القفل لسه موجود:** `m_mutex` و`m_meterMutex` في `pullAudio` من قبل كده |
| العدادات لكل القنوات | `MixMeters::Peaks` لحد 32 قناة، والرسم بيقسم نفس العرض | `MixMeters.h`، `paintMeters`، `paintFader` | لسه (صور) | |
| التصدير | 5.1 في WAV وMOV وAAC وAC-3 وFLAC وOpus بأسماء القنوات، والمرقّمة في PCM بس من غير أسماء سماعات. اللي ما يشيلش بينزل لاتنين. الصفحة بتعرض اللي الصيغة تقدر عليه بس | `carriesChannels`، `soundOfFile` في `Renderer.cpp`، `FFmpegWriter::openAudio`، `Editor::exportChannels` | `surround_files_name_their_channels`: لسه | |
| Surround Reverb | كل سماعة ليها استجابة لوحدها من نفس الغرف المحسوبة، وLFE بيثير الغرفة ومش بيرن | `AudioEffectsBatch6.cpp`، `RoomImpulse.h` (اتنقل من Batch5 من غير تغيير) | `surround_reverb_answers_from_every_speaker`: لسه | |
| Loudness Meter كمؤثر | بيقيس اللي بيعدّي ومش بيغيره. المزج سابق السمع بنص ثانية، فبنحتفظ بقراية كل 0.1 ثانية ونعرض بتاعة رأس التشغيل | `LoudnessMeterFx`، `qd_loudness_meter_json`، `paintLoudnessMeter` | `loudness_meter_changes_nothing_and_reads_by_the_standard`: لسه | تعديل أثناء التشغيل بيبدأ Integrated من الأول |
| Sends لكل تراك قبل وبعد الـ fader | كانت موجودة: 5 لكل تراك بمستوى مستقل. ما عملناش غير إنها تمشي مع الصيغ الجديدة | `Track::sends`، `deliver` | `mixer_submixes_carry_what_plays_into_them` (من قبل) | |
| Remix ومازورة غير الرباعي | القاعدة كانت «من مضاعفات 4 دقات». دلوقتي `countBars` بيعرف طول المازورة (2 لـ 8) من تغيّر الهارموني وضربة الباص، ومكان كل دقة فيها، والعد بيبدأ من جديد بعد السكوت. القفزة بين مكانين مختلفين هي اللي بتتعاقب. والطول بقى أقرب من المطلوب | `engine/src/audio/Remix.cpp`: `countBars`، `Beats::place` و`bar` | **اتقاس** ببرنامج تجربة على 26 أغنية مصنوعة: قفزات في نفس مكان المازورة 100% في كلهم؛ قبلها: 3/4 بجمل فردية 71 و77%، 5/4 ‏57 و71%، سكوت في النص 43 و81%. الاختبارات `a_remix_keeps_the_bar_of_harder_music` و`a_stereo_waltz_at_44100_is_remixed_whole`: لسه | موسيقى حقيقية ما اتجربتش |

## إزاي تتأكد

- `./build/qd-tests channels_`، `surround_`، `multichannel_`، `sequences_of_other`، `loudness_meter`، `playback_hands`، `a_remix`، `a_stereo_waltz`، `mixer_`، `sound_`.
- الكود الخاص بـ Windows في `AudioOutput.cpp` ممكن يتفحص هنا: `x86_64-w64-mingw32-g++ -std=c++20 -fsyntax-only -Iengine/include engine/src/playback/AudioOutput.cpp`.

## المصادر

- أنواع التراكات: https://www.manualsdir.com/manuals/753889/adobe-premiere-pro-cs6.html?page=277 ، والـ panner: صفحتين 307 و308 من نفس الدليل.
- أوزان 5.1 في اتنين: https://community.adobe.com/questions-729/what-s-the-downmix-recipe-that-pp-uses-it-seems-to-attenuate-by-5-6-db-1652577
- إعداد 5.1 وتصديره: https://support.emerson.edu/hc/en-us/articles/21708724935835-Premiere-Pro-Setting-up-Exporting-5-1-Audio
- عناصر Surround Reverb: https://helpx.adobe.com/audition/desktop/effects-reference/reverb-effects.html
