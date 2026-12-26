# تسليم شغل السرعة (فرع `team/speed`، القيد REG-335)

الهدف: السحب السريع على كليب 4K، وبداية التشغيل، والتصدير. القياس قبل وبعد بنفس البرنامج: `qd-bench --hands`.
القاعدة: اللي بيفضل على الشاشة بعد السحب، والتشغيل، والتصدير = نفس الصورة بالبت.

**الحالة:** الكود اتكتب، ولسه بيتبني ويتختبر. الأرقام هتتكتب هنا بعد القياس.

| المشكلة | اتحلت إزاي وليه كده | الملفات والدوال | الاختبار أو القياس | اللي فاضل |
|---|---|---|---|---|
| القياس كان بيغطي التشغيل بس، مش الإيد | `--hands` بيعمل ملف 4K فيه key frame كل 5 ثواني، ويقيس الضغطة والسحب والتشغيل والمعاينة والتصدير، ومعاهم **عدد الفريمات اللي اتفكت** لأنه ثابت على أي جهاز | `tools/qd_bench/hands.cpp`، والعدادات `perf::Work` في `engine/include/qd/perf/Stages.h` | `qd-bench --hands [--gpu] [--clip ملف]` | تشغيله على جهاز المالك |
| فريم الإيد عدّت عنه بيتفك لآخره | اللي بيطلب الفريم بيقول هو لسه عايزه ولا لأ (`FrameWish::stillWanted`)، والقارئ بيسأل بين كل فريمين. لما يسيب الشغل بيقف مكانه، فالطلب اللي بعده يكمّل من هناك ومفيش شغل بيضيع | `FrameWish` في `engine/include/qd/media/Media.h`؛ `FFmpegReader::decoded` و`leave`؛ `PlaybackEngine::aimLocked` | `quick_hand_leaves_what_is_not_wanted` | |
| الشاشة واقفة لحد ما الفريم البعيد يوصل | «لمحة»: أقرب فريم موجود، أو الـ key frame اللي قبله لوحده من مفكك منفصل. ما بتتخزنش في أي كاش، وعمرها ما تتحسب فريم من التايم لاين. ولو فيه قطع، القرب بيتحسب جوه الكليب اللي تحت المؤشر بس | `FFmpegReader::glimpsed`، `Demux::keyFrame`، `cutsAround` و`videoLoop` في `Playback.cpp`، و`gaveUp` في `Renderer.cpp` | `quick_hand_a_glimpse_is_one_key_frame`، `quick_hand_a_drag_shows_and_settles`، `quick_hand_a_glimpse_is_of_the_clip_under_the_playhead` | |
| الرجوع للـ key frame والفريم المطلوب قدام في نفس الـ GOP، والعكس: قراءة ثانيتين والـ key frame جنب الهدف | فهرس ملفات MP4/MOV بيقول مكان كل key frame، فبناخد الطريق الأقصر. الملفات التانية بالقاعدة القديمة (ثانيتين) لأن فهرسها مش كامل | `Demux::keyBefore`، `FFmpegReader::readsOnTo` | `quick_hand_takes_the_shorter_way` | |
| فك فريمات محدش محتاجها في السكة | الفريمات اللي مفيش فريم تاني متبني عليها بتتساب (`AVDISCARD_NONREF`). آمن بالبت في H.264 وMPEG-2، وفي HEVC لما الملف يقول إنه طبقة واحدة بس | `Demux::isPassedOver`، `saysWhatIsPassedOver` | `quick_hand_a_jump_leaves_out_what_no_frame_needs` (مقارنة بالبت) | |
| ملفات الموبايل وتسجيل الشاشة (فريمات مش منتظمة): الصورة كانت بتسبق الصوت جوه الفجوة | الفريم بيفضل لحد ما اللي بعده يبدأ فعلاً. بنقرا الحزم (مش بنفكها) قدام المفكك بكام حزمة عشان نعرف وقت الفريم اللي بعده، فمفيش فك زيادة. الملفات المنتظمة بنفس الحساب القديم | `Demux::endOf` و`readOne`، `Decoded::covers` | `quick_hand_a_frame_is_shown_until_the_next_one_begins` | الملفات اللي حزمها من غير pts (AVI قديم) بالحساب القديم |
| المعاينة على المعالج بنص وربع المقاس كانت بتحوّل صورة 4K كاملة | المقاس المطلوب بيوصل للقارئ زي مسار الكارت | `Renderer::clipImage` و`jointImage` (`forDisplay`) | `qd-bench --hands` سطور `preview` | |
