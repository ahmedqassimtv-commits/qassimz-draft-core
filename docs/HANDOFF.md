# تسليم الشغل: البيلد على الجهاز، وقواعد المشروع، وحالة الواجهة

آخر تحديث: 2026-12-19. الملف ده موجّه لأي وكيل بيكمّل الشغل على Draft Core و FilmDraft Pro 2027. اقراه كله قبل أول تعديل. السكريبت اللي بيبني على جهاز المالك محفوظ في الريبو في `tools/device/build-windows.ps1`، وهو نفس النسخة اللي شغالة على الجهاز.

---

## 1. الحالة دلوقتي

- **main** عند `c540bab`، وده دمج #86. الدمج ده فيه الواجهة لحد Trim Mode و Keyframes و Reference Monitor و Multicam و Button Editor ونوافذ الكليب وحالات الكليب و Link Media و Replace واسترجاع المشروع بعد الوقوع.
- **أرقام الاختبارات المثبّتة في main** (`.github/expected_counts.json`):

  | المقياس | العدد |
  | --- | --- |
  | qd_tests_linux | 2783 |
  | qd_tests_tsan / qd_tests_asan | 2627 |
  | qd_tests_windows | 2754 |
  | qcore_ctest_linux | 1294 |
  | qcore_ctest_windows | 1766 |

- **فرع `draftui-sync-hold`** (مرفوع، ولسه مفيش له PR): Synchronize و Frame Hold Options في المحرك، مع الـ SDK والاختبارات. الفرع مبني على `draftui-screens` قبل ما يتدمج، فلازم يتعمله **rebase على main** قبل فتح الـ PR. لسه ناقصه شاشات الواجهة للاتنين (انظر قسم 8).
- **PRs مفتوحة وقت كتابة الملف** (أغلبها بتاعة الوكيل التاني): #79 و #81 و #82 و #87 و #88 و #89 و #90 و #91.

## 2. قواعد المالك (ثابتة، ما تتكسرش)

- الرد على المالك بالعامية المصرية، وبأقل إنجليزي ممكن.
- **ما تضيفش أي شرط أو قيد أو منع في الكود من غير موافقته.** ممكن تعكس قاعدة موجودة في المحرك أصلاً، لكن ما تخترعش قاعدة جديدة.
- **اللوحات (296 لوحة في `draftui/boards`) هي البرنامج.** كل شاشة بتتقاس من لوحتها، ومفيش حاجة "من دماغك". لو حاجة مش ممكنة في المحرك، الزرار يظهر معطّل (لونه رمادي) وتقول السبب، ما تخبيهوش.
- **اتفاق Adobe:**
  - ما تشغّلش ولا تختبرش إفكتات Adobe الأصلية.
  - اختبار الإضافات من مجلد Saber/VideoCopilot بس، اللي مكتوب في `plugin-test-folders.txt`. ما تضيفش مجلد Adobe أبداً.
  - ما تكسرش حماية الرخصة بتاعة أي إضافة.
  - ما تستخدمش لوجوهات Adobe ولا ملفاتها.
- **الرخص:** FFmpeg و FriBidi رخصتهم LGPL، فبيتربطوا dynamic بس. x264 و x265 رخصتهم GPL، فمش في النسخة التجارية.
- **المحرك واحد:** أي حاجة ناقصة تتضاف في المحرك (`engine/`) وتطلع في الـ SDK (`qd_*`). الواجهة ما تلمسش بيانات المشروع بنفسها. و`qassimz-core` مصدر بننقل منه، مش محرك تاني.
- **أسلوب الكود:** C++20 على طريقة cpp-pro، واختبار لكل تغيير، وطريقة واحدة للأخطاء (`qd::Result`). أي تغيير في `qcore/engine` لازم له قيد في `qcore/docs/ENGINE_CHANGE_REGISTER.md`: سطر في الفهرس وقسم، والأداة `tools/ci/check_register_ids.py` بتفحصهم.
- **الشغل:** فرع لكل شغلانة، و PR دايماً. **أي حاجة اتعملت تترفع على فرع فوراً، ومفيش شغل يفضل محلي.**
- **البيلد والاختبارات على جهاز المالك بتعملها انت.** ما تقولّوش أبداً يشغّل حاجة بنفسه.
- **الدمج:**
  - ما يحصلش غير لما الـ CI على GitHub يبقى أخضر كله، **و** التشغيل على الجهاز يعدّي على نفس الـ commit.
  - الترتيب: **rebase على آخر main، وبعدين تثبيت الأرقام من قياس الـ CI، وبعدين الدمج.**
  - كل واحد بيثبّت أرقام اختباراته هو.
  - **PR واحد بس في مرحلة التثبيت والدمج في نفس الوقت.**
- **الوكلاء المساعدين:** ما فيش. كل وكيل بيشتغل لوحده.
- **حاجات مخصوصة بالماك والمنصة:** بتتجمع وتتسأل مرة واحدة (انظر قسم 10).

## 3. البيلد على جهاز المالك (ويندوز)

### إزاي بيبدأ

ما فيش برنامج بيتفتح باليد. الوكيل بيكتب ملفين في `C:\ExtraSpace\QassimzDraft\` عن طريق جسر الجهاز (`device_commit_files`، مع `force: true`):

1. `branch.txt`: اسم الفرع، سطر واحد.
2. `run-request.txt`: أي نص، والمعتاد إنه وقت الطلب بصيغة UTC.

برنامج مراقبة على الجهاز بيشوف `run-request.txt`، فيشغّل `build-windows.ps1`. النتيجة بتتقري بإنك تعمل stage لـ `C:\ExtraSpace\QassimzDraft\build-windows.log` (`device_stage_files`)، وتقراه من `/mnt/user-data/uploads/ExtraSpace--QassimzDraft/`. لاحظ إن `device_bash` مش شغال على الجهاز ده.

### تشغيل يدوي (المالك أو أي حد على الجهاز)

الأحسن يتعمل على **main** بعد كل دمج.

**الطريقة الأولى: من PowerShell بأمر واحد**

```powershell
powershell -ExecutionPolicy Bypass -File "C:\ExtraSpace\QassimzDraft\build-windows.ps1" -Branch main
```

- `-Branch` بيغلب `branch.txt`. لو عايز تبني فرع تاني، حط اسمه بدل main.
- لو شغّلت من غير `-Branch`، السكريبت بيبني الفرع المكتوب في `branch.txt`.
- الخطوات بتطلع على الشاشة بالأزرق. في الآخر هيكتب **Done** بالأخضر، أو **BUILD FAILED** بالأحمر ومعاها السبب.

**الطريقة التانية: من غير ما تكتب أوامر**

1. اكتب `main` في `branch.txt`.
2. اعمل ملف اسمه `run-request.txt` في نفس المجلد، فبرنامج المراقبة يشغّل البيلد.
3. لو برنامج المراقبة مش شغال: كليك يمين على `build-windows.ps1`، وبعدين **Run with PowerShell**.

**الوقت:**

- التشغيل الكامل من 20 لـ 30 دقيقة.
- التشغيل السريع من 5 لـ 7 دقايق (`run-mode.txt` فيه كلمة `fast`، وامسحه لما ترجع للتشغيل الكامل).
- أول بيلد خالص من 40 لـ 60 دقيقة.

**الناتج:**

- `FilmDraft Pro.lnk` جنب السكريبت بيفتح النسخة اللي لسه اتبنت.
- ملف التثبيت في `installer-out\`.
- صورة البرنامج في `filmdraft-ui.png`.
- سطور النجاح في `build-windows.log` مكتوبة في آخر الخطوات تحت.

**تحذير:**

- ما فيش تشغيلين في نفس الوقت (واحد يدوي وواحد من الوكيل)، لأنهم بيستخدموا نفس مجلد البيلد وهيبوّظوا بعض. الوكيل ما يطلبش تشغيل لو المالك قال إنه بيشغّل.
- بعد ما الوكيل يدمج، يرجّع `branch.txt` لـ main، عشان أي تشغيل يدوي يبني آخر نسخة مدموجة.

### المجلدات

| المكان | فيه إيه |
| --- | --- |
| `C:\ExtraSpace\QassimzDraft\` | السكريبت وملفات التحكم وكل الـ logs والصور |
| `E:\QassimzDraft\qassimz-draft-core\` | نسخة الكود من GitHub، والمكان ده جاي من `source-folder.txt` |
| `…\qassimz-draft-core\build\windows-release\` | `FilmDraftPro2027.exe` و `QassimzDraftCore.dll` و `qd-tests.exe` و `qdraft-cli.exe` و `qd-bench.exe` و DLLs بتاعة FFmpeg و `qcore\` |
| `…\qassimz-draft-core\dist\` | ناتج `cmake --install`، وده اللي الـ installer بيحزمه |
| `C:\ExtraSpace\QassimzDraft\installer-out\` | ملف التثبيت (Inno Setup) |
| `E:\vcpkg` و `E:\vcpkg-cache` و `E:\vcpkg-downloads` | vcpkg والـ cache بتاعه والتنزيلات |
| `E:\VulkanSDK` (أو `C:\VulkanSDK`) | Vulkan SDK و glslangValidator للـ shaders |
| `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\` | MSVC (`vcvars64.bat`) |
| `E:\QassimzDraft\ae-sdk` | After Effects SDK، للتجربة الشخصية بس، ومش بيترفع على الريبو أبداً |

**الكود على `E:` ليه؟** `C:\ExtraSpace` هارد كامل متركب كفولدر (reparse point). عامل فك الملفات المعزول في qcore بيرفض يشتغل من مسار زي ده (خطأ 2003)، ودي حماية مقصودة. ما تقللش الحماية دي عشان تعدّي اختبار.

### الخطوات بالترتيب (من السكريبت)

1. **الأدوات:**
   - `VCPKG_ROOT=E:\vcpkg`.
   - Vulkan SDK.
   - `vcvars64`.
   - بيتأكد إن `cl` و `cmake` و `ninja` و `glslangValidator` و `git` موجودين، وإلا يقف بـ `BUILD FAILED`.
2. **الكود:**
   - `git clone` لو مفيش نسخة، وبعدين `fetch` و `checkout` للفرع و `pull --ff-only`.
   - لو الفرع اتعمله rebase على GitHub والنسخة نضيفة: `checkout -B <branch> origin/<branch>`. ولو فيها تعديلات محلية يقف.
   - بعدين يتأكد إن `HEAD == origin/<branch>`، وإلا يقف.
3. **الإعداد (configure):**
   - `cmake --preset windows-release`.
   - `--fresh` بيتحط بس في أول مرة، أو لو اتغيرت ملفات CMake أو `vcpkg.json` أو الإعدادات نفسها. ده بيتتبع في `last-configure.txt`.
   - أول بيلد خالص من 40 لـ 60 دقيقة، والبيلد اللي بعده من 5 لـ 15.
4. **البيلد:**
   - الأول بيمسح `FilmDraftPro2027.exe` و `FilmDraftPro.exe` القديمة. اتعمل كده لأن مرة exe من فرع تاني اشتغلت مع DLL أحدث، فطلع خطأ "entry point not found".
   - بعدين `cmake --build --preset windows-release`.
5. **الواجهة:**
   - اختصار `FilmDraft Pro.lnk` بيشاور على `FilmDraftPro2027.exe`.
   - البرنامج بيتفتح بـ `FILMDRAFT_SHOT` وبيعمل صورة `filmdraft-ui.png`.
   - وبيتفتح تاني بـ `FILMDRAFT_SPLASH_SHOT` وبيعمل صورة `filmdraft-splash.png`.
   - السطور المهمة في الـ log: "interface exit code 0" و "start-up screen exit code 0".
6. **`qd-tests.exe`** على كارت الشاشة الحقيقي. النتيجة في `qd-tests.log`، والسطر "N checks, 0 failed" بيتنقل للـ log الأساسي.
7. **`qd-bench`:** بيشتغل لو الفرع main، أو لو التغيير لمس render/gpu/effects/media/playback/graph/color/image/perf/scopes/shaders، أو لو فيه `bench-request.txt`.
8. **qcore:** `ctest --test-dir build\windows-release\qcore -j 4`. النتايج في `qcore-tests.log` و `qcore-junit.xml`، والسطر "qcore tests: N cases, 0 failed".
9. **فحص مشروع:**
   - البرنامج بياخد خطوات من `FILMDRAFT_SCRIPT`، وهي: project.create (Interview) ثم media.import ثم media.newBin ثم sequence.fromMedia ثم project.save.
   - المشروع بيتحفظ في `ui-check\Engine Check.fdproj`، والصورة في `filmdraft-project.png`.
   - لو حصل خطأ بيتكتب في `filmdraft-project.png.error.txt`.
   - السطر المهم: "project saved: True".
10. **التثبيت:**
    - `cmake --install` في `dist\`، وبعدين `tools\ci\check_dist.py`.
    - بعدين `ISCC installer\QassimzDraft.iss`، والسطر "installer (iscc) exit code 0".
    - Python و Inno Setup بيتسطبوا بـ winget لو مش موجودين.
11. **اختبار الإضافات:** `qdraft-cli adobe <folder> plugin-test\`، والتفاصيل في `plugin-test.log`.
12. **ملفات التبادل:** تصدير prproj و xml و fcpxml و edl و otio وقراءتهم تاني، والنتيجة في `interchange.log`.
13. **مزامنة الصوت والصورة:** `qdraft-cli avsync 4`، والنتيجة في `avsync.log`.

في الآخر بيكتب "BUILD DONE" أو "BUILD FAILED: السبب".

### ملفات بتتحكم في التشغيل (جنب السكريبت)

| الملف | الأثر |
| --- | --- |
| `branch.txt` | الفرع اللي يتبني |
| `run-request.txt` | بيبدأ تشغيل |
| `source-folder.txt` | مكان النسخة والبيلد (`E:\QassimzDraft\qassimz-draft-core`) |
| `run-mode.txt` فيه `fast` | بيلد و qd-tests بس، من 5 لـ 7 دقايق |
| `bench-request.txt` | يجبر قياس السرعة يشتغل |
| `plugin-test-folders.txt` | مجلدات الإضافات، Saber/VideoCopilot بس |
| `plugin-test-only.txt` فيه `quick` | بيلد واختبار الإضافات بس |
| `qcore-repeat.txt` | اختبار qcore يتكرر 200 مرة لوحده و 30 مرة مع مجموعته |
| `avsync-mic.txt` | قياس المزامنة بالمايك كمان |
| `qt-path.txt` | مكان Qt للواجهة القديمة (لحد ما تتشال) |

### تعديل السكريبت

النسخة الشغالة على الجهاز هي `C:\ExtraSpace\QassimzDraft\build-windows.ps1`. عدّلها في الريبو (`tools/device/build-windows.ps1`)، وبعدين انقلها للجهاز بـ `device_commit_files`، عشان النسختين يفضلوا زي بعض.

## 4. GitHub من الجلسة

- REST بس عن طريق `gh api`، لأن GraphQL مقفول (يعني `gh pr view` وما شابه مش هيشتغلوا).
- **فتح PR:** `gh api repos/ahmedqassimtv-commits/qassimz-draft-core/pulls -f title=… -f head=<branch> -f base=main -f body=…`
- **الدمج:** `gh api -X PUT repos/…/pulls/N/merge -f merge_method=merge -f sha=<head sha كامل>`
- **حالة الـ CI:** `gh api "repos/…/commits/<sha>/check-runs"`. فيه 7 jobs: Linux و TSan و ASan و Windows MSVC و qcore و Gates وغيرهم، ولازم الـ 7 يبقوا success.
- **مسح الفروع ممنوع من الجلسة** (403). فيه 64 فرع مدموج و 11 فرع ميت مستنيين المالك يمسحهم، أو يشغّل "Automatically delete head branches". ما تمسحش فروع الوكيل التاني المفتوحة.

## 5. الأرقام والبوابات

- `qd_tests_*` بتعد استدعاءات `CHECK()`. أما `qcore_ctest` فبتعد حالات gtest.
- رقم Windows = رقم Linux − 38 + الفحوص اللي على ويندوز بس.
- **ما تحسبش الأرقام باليد.**
  - بعد الـ rebase استنى الـ CI، وبعدين `python3 tools/ci/pin_counts.py <sha>`. الأداة دي بتقرا سطور "count gate X: measured N" من الـ CI.
  - التشغيل الكامل على Linux المحلي فيه 37 فشل جاي من البيئة، فما تاخدش رقمه الكلي. أرقام كل اختبار لوحده تمام عشان تحسب الفرق.
- **`tools/ci/check_includes.py`** (في Gates): بيلاقي headers ناقصة من std، وأسماء macros بتاعة windows.h زي `near` و `far` و `small` و `interface` و `ERROR` و `DELETE` و `IN` و `OUT` و `OPTIONAL` و `CALLBACK` و `min` و `max`. شغّله قبل كل رفع.

## 6. خريطة الواجهة الجديدة (`apps/filmdraft-2027`)

- **التقنية:** DraftUI، وده Win32 مع Direct2D و DirectWrite. الألوان من `md_tokens.json`، والخطوط ZT Nature و Vazirmatn للعربي. امتداد المشروع `.fdproj`.
- **`ui/Editor.h` و `Editor.cpp`:**
  - الحالة كلها في Editor.
  - `refresh()` بيقرا من الـ SDK `timeline.get` و `panel.json`.
  - `command(cmd)` بينفّذ الأمر، و `enabled(cmd)` بيقول متاح ولا لأ، و `checked(cmd)` بيقول متعلّم عليه ولا لأ.
  - `edited()` بيتنادى بعد أي تعديل.
- **الرسم:** كل فريم بيتعمل `hit(rect, id)`، واللي بيضيف hit في الآخر هو اللي بيكسب. الحقول: `down` و `dbl` و `right` و `wheel(notches, mods)` و `tip` و `tipKeys`.
- **النوافذ:** `m_dialog->kind`، ومعاها `paintDialog` و `acceptDialog` في `Dialogs.cpp`. وظيفة `d.primary` هي اللي Enter بيعملها.
  - أدوات مساعدة: `dialogFrame` و `textField` و `checkBox(id,x,y,bool&,label,enabled)` و `choiceField` و `radio` و `dialogButton`.
- **الاختصارات:** جدول واحد في `Shortcuts.cpp`، والتعديلات بتتحفظ في `Custom.fdkeys`. Ctrl+K معناها Add Edit. والـ Command Palette مالهاش زرار جاهز.
- **القوائم:** `draftui/menus/menus.json`. القوائم الفرعية اللي بتتغير حسب المشروع بتتملي في `Frame.cpp` (`bind`)، زي Replace With Clip و Multi-Camera.
- **ملفات كل شاشة:**
  - `TrimMode.cpp` و `ReferenceMonitor.cpp` و `Multicam.cpp`
  - `MonitorButtons.cpp` (Button Editor)
  - `ClipDialogs.cpp` (Speed و Gain و Nest و Proxies و Export Frame)
  - `LinkMedia.cpp` و `CrashRecovery.cpp`
  - `EffectControls.cpp` (فيها الـ Keyframes)
  - `PrefsPages.cpp` مع `preferences.json`
  - `AccountUi.cpp`
- **الاختبارات:** في `tests/test_filmdraft2027_ui.cpp`.
  - فيه `FakeHost` و `freshDir`، ومنافذ `…ForTests()` في Editor.h.
  - الفحوص اللي بترسم بتشتغل على ويندوز بس، والباقي بيشتغل على Linux كمان.
- **فحص الجهاز:** `FILMDRAFT_SCRIPT` و `FILMDRAFT_SHOT` (`Editor::runCheckScript` و `saveWindowPng`).

## 7. اللي اتضاف للمحرك والـ SDK (لحد دلوقتي)

- `qd_track_set_level` و `qd_clip_set_pan` و `qd_clip_set_enabled` و `qd_effect_set_name` (#70).
- الحساب: `qd_account_device_id` و `qd_account_session_json` و `qd_account_gate` (#76 و #77).
- `qd_keyframe_set_kind` و `qd_keyframe_remove`، ومعاهم `keyframeKinds` في `clip.get` (#86).
- `Editor::switchAngle` و `qd_sequence_switch_angle` و `qd_render_track_frame` للـ Multicam (#86).
- `qd_export_frame` و `qd_recovery_close`. كمان `timeline.get` بقى يرجّع `enabled` و `timeRemapped`، و `clip.get` بقى يرجّع `frameInterpolation` (#86).
- **على فرع `draftui-sync-hold`:**
  - `Editor::synchronize`: بالبداية أو النهاية أو أول ماركر أو الصوت. الصوت بيتقارن بـ FFT على مؤشر لعلو الصوت كل ملّي ثانية، والكليبات لازم تكون بسرعتها العادية، والكليبات المربوطة بتتحرك معاها.
  - `Editor::setFrameHold`، و `Clip::frameHold` و `frameHoldLocal` و `holdFilters`، و `Clip::effectTime()`.
  - `qd_clips_synchronize` و `qd_clip_set_frame_hold`.
  - `frameHold` في `clip.get` وفي ملف المشروع.

### تسجيل الدخول (#76 و #77)

- البرنامج مجاني، لكن نسخة الإصدار محتاجة حساب EffectDraft عشان تفتح. نسخة التطوير بتفتح من غير حساب (`QD_REQUIRE_SIGN_IN`).
- **بصمة الجهاز:** SHA-256 لـ `"EffectDraft/FilmDraftPro/device/v1\0"` + MachineGuid.
- **الجلسة:** JSON بيوقّعها السيرفر بـ Ed25519.
  - المفتاح `kSessionPinnedPublicKeys` لسه كله أصفار عن قصد، فأي جلسة بتترفض لحد ما نعمل مفتاح السيرفر (REG-280).
- **الحالات:** 0 يفتح، 1 يسجّل دخول، 2 لازم يتصل بالسيرفر، 3 محظور. الحظر نهائي على الجهاز.
- **السبع أيام من غير إنترنت:** ساعة السيرفر هي اللي بتقرر.
  - `latest = max(now, highWater, issued)`.
  - ساعة جهاز متأخرة ما بتقفلش على حد، ورجوع الساعة لورا ما بيكسبش أيام.
- **التخزين:** `account.dat` مقفول بـ DPAPI، والاتصال WinHTTP وبـ HTTPS بس.
- **شكل الاتصال بالسيرفر:** `docs/ACCOUNT_API.md`.
- شاشة مكتبة السحابة **متأجلة** لحد ما السيرفر يشتغل.

## 8. اللي ناقص، بالترتيب

1. **`draftui-sync-hold`:**
   - rebase على main.
   - شاشات الواجهة:
     - **Synchronize:** النافذة بتاعتها في لوحة ClipDialogs، وفيها Clip Start و Clip End و Timecode و Clip Marker و Audio. اختيار Timecode يتعرض معطّل، لأن المحرك لسه ما بيقراش timecode الملف.
     - **Frame Hold Options:** فيها Hold on (Source Timecode و In Point و Out Point و Playhead) و Hold filters. ومعاها أمر Add Frame Hold.
   - اختبار للواجهة.
   - PR، والتشغيل على الجهاز، والتثبيت، والدمج في دوره.
2. **باقي الشاشات (حوالي 30):**
   - TitleEdit و ShapeTools و ColorMatch و EssentialSound-RemixDuck و ExportQueue و Capture و Motion و Photo و Progress.
   - ProjectManager و Productions.
   - Fx* (FxFileIcons و FxInstall و FxLibrary و FxManager و FxMissing و FxStates و FxTransitions).
   - Light-Home و Light-Main و RTL-Home و RTL-Main و RTL-Rules و States و TimelineStates و Responsive.
   - الوكيل التاني فاتح FirstRun (#88) و ProjectList (#87)، فشوف الـ PRs المفتوحة قبل ما تبدأ أي شاشة عشان ما يحصلش شغل مكرر.
3. **حاجات محتاجة المحرك قبلها:**
   - عناصر الـ Project panel اللي مالهاش ملفات: Colour Matte و Black Video و Transparent Video و Bars and Tone. ده معناه إن `MediaItem` يبقى فيه generator ومدة، وتتحفظ وتتقري مع المشروع.
   - Adjustment Layer: محتاج دعم في الرسم.
   - Merged clip، و Multicam source sequence، و Safe Mode (تشغيل من غير إضافات خارجية).
   - timecode الملف عشان Synchronize يقدر يستخدمه.
   - H.265 للـ proxies (اللوحة فيها H.265، والمحرك بيعمل H.264 و ProRes و DNxHR).
4. **شيل الواجهة القديمة (Qt) `apps/filmdraft-pro`:**
   - بعد ما الشاشات تخلص، وبعد ما نتأكد إن الجديدة بتفتح وبتعدّل.
   - في نفس الخطوة: اختصار الـ installer يشاور على الجديد، و Qt يتشال من CMake و CI والـ installer.
   - بعدها شيل qassimz-host في PR لوحده.
5. **المحرك:**
   - issue #75: الـ MediaSandbox: يبدأ في الخلفية، وأول فريم يتلغي، والفرق بين ملف بطيء وملف خطر.
   - غلطة الـ TIFF predictor في `qcore/engine/qcore-image/src/tiff.cpp:345` (stride `spp * 4U`)، ولازمها قيد REG.
   - 32 إفكت من الـ 83 لسه مش في المحرك (`docs/FX_COVERAGE.md`).
6. **بعد السيرفر:** مفتاح التوقيع وعنوان السيرفر، وشاشة مكتبة السحابة، وإرسال تقارير الوقوع.

## 9. قرارات اتاخدت (ما تتفتحش تاني)

- Ctrl+K معناها Add Edit زي Premiere، والـ Command Palette من غير زرار جاهز وممكن يتحطله واحد من Keyboard Shortcuts.
- صفحة Timeline في Preferences معمولة على طريقة Premiere وبشكل اللوحات.
- لوحات الـ FX ملف بيانات واحد (`draftui/fx/fx_specs.json`، بيطلعه `tools/draftui/extract_fx.py`).
- **استرجاع المشروع بعد الوقوع** بيستخدم خدمة المحرك (`qd_recovery_*`):
  - snapshot بعد 3 ثواني من آخر تعديل.
  - الحفظ أو اختيار Don't Save بيقفل السجل.
  - المجلد بيتقفل لما البرنامج يقفل (`qd_recovery_close`)، وده عشان اختبارات تانية تقدر تفتح مجلدها.
- تقارير الوقوع بتتكتب محلياً بس، في `%LOCALAPPDATA%\FilmDraft Pro\Crashes`، وبيفضل منها آخر 10.
- Speed/Duration متاح بس للكليبات اللي المحرك يقدر يغيّر سرعتها، وده مش بيشمل الـ generators، لأنه قاعدة في المحرك.

## 10. أسئلة مستنية المالك (تتسأل مرة واحدة)

- "Reveal in Finder" على ويندوز.
- نصوص الرخص في About.
- كلمة "Metal" في اللوحات.
- عدد الفريمات في إعدادات Social الجاهزة.
- لون الـ accent الكهرماني في Appearance.
- مميزات تحويل الكلام لنص (متأجلة لبعد الواجهة).
- H.265 للـ proxies.
- نبدأ بالواجهة العربي/الفاتحة ولا بالشاشات المربوطة بالمحرك.

## 11. غلطات حصلت قبل كده (ما تتكررش)

- **header ناقص في MSVC** (مثلاً `<array>`)، و**أسماء macros بتاعة windows.h** زي `near()`. الحل: `check_includes.py` قبل الرفع.
- **حساب الأرقام باليد** طلع غلط بـ +20. الحل: `pin_counts.py` من قياس الـ CI.
- **صور الفحص على الجهاز طلعت مخططة خضرا.** الحل: الكتابة بتعدّي على محوّل WIC (24bppBGR).
- **شاشة البداية في الفحص طلعت بـ exit -1.** الحل: `ExitProcess`.
- **exe قديمة اشتغلت مع DLL جديدة.** السكريبت دلوقتي بيمسح الـ exe الأول.
- **بعد force push الجهاز بنى الـ commit القديم من غير ما حد ياخد باله.** السكريبت دلوقتي بيتأكد إن `HEAD == origin/<branch>`.
- **قاعدة "الساعة رجعت لورا يبقى عدّت السبع أيام"** كانت هتقفل ناس على الفاضي، فاتبدلت بقاعدة ساعة السيرفر.
- **`qd_recovery_open` مسموح مرة واحدة في كل process.** اختبارات الواجهة كانت بتكسر `recovery_c_api_round_trip` لحد ما Editor بقى يقفل المجلد.
- **كليبات الـ generator ما بتتغيرش سرعتها** في المحرك، فاختبار السرعة بيتعمل على nested أو media.
- **في الاختبارات استخدم `qd::Json`** بالاسم الكامل، لأن `using` مش موجود.
- **ما تدمجش وانت مش في دورك.** والوكيل التاني بيدمج كتير، فكل rebase بيحتاج تشغيل جديد على الجهاز.
