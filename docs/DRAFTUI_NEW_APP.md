# برنامج جديد بنفس الواجهة

الهدف: أي برنامج جديد (MotionDraft، AudioDraft، …) يطلع بنفس شكل FilmDraft Pro وحركته، من غير ما نصمم نفس الحاجة تاني. التخصيص اللي المستخدم بيعمله في [DRAFTUI_CUSTOMIZATION.md](DRAFTUI_CUSTOMIZATION.md).

## اللي جاهز، خده زي ما هو

| عايز | الملف | فيه إيه |
|---|---|---|
| الرسم | `draftui/Canvas.h` | أشكال، ونص، وأيقونات SVG، وقص، ومراية للعربي |
| الألوان | `draftui/BoardColors.h` | كل لون باسم وظيفته: `panel`، `control`، `accent`، `meterGreen` |
| الثيمات | `draftui/Theme.h` | `boardColors(theme, accent)` بتحوّل الألوان لـ Darkest أو Dark أو Light وللون التمييز |
| المسافات | `draftui/Layout.h` | المقاسات المشتركة من ملف التصميم |
| الحركة | `draftui/Motion.h` | مدة كل حركة، ونعومتها، واحترام إعداد «تقليل الحركة» |
| العناصر كلها، مرسومة بحركتها | `draftui/Widgets.h` | زرار، وزرار أيقونة، وcheckbox، وخانة، وقائمة، وسلايدر، ولون، ونافذة، وشريط تمرير. البرنامج يقول المكان والكلام، وقد إيه الماوس والضغطة وصلوا (`Feel`) |
| الرسم من خلال الثيم | `draftui/Painter.h` | اللون بيتكتب مرة باسمه، وبيطلع صح في كل ثيم |
| زراير وخانات لوحات FilmDraft | `draftui/Controls.h` | زرار، وخانة، وقائمة، وcheckbox، وswitch، وM/S/R |
| صوت | `draftui/Gauges.h` | knob، وfader، وعدّاد مستوى |
| القوائم | `draftui/Menu.h` | قائمة بنفس الشكل وفتحتها |
| نقل اللوحات | `apps/shared/Docking.h` | مكان الإفلات وحركة اللوحات |
| التايم لاين | `apps/shared/TimelineView.h`، `EditPointer.h`، `ClipLook.h`، `Waveform.h` | زووم وسكرول ناعم، ومؤشرات الماوس، وألوان الكليب، والموجة |
| منحنى الكيفريمات | `apps/shared/Curve.h` | نفس قراية المحرك |
| شاشة الفتح | `draftui/Opening.h` | البرنامج يدّي اسمه ولونه وعلامته بس |
| نافذة الفتح وشريطها | `draftui/StartWindow.h`، `StartProgress.h` | نافذة على خيط لوحدها فما بتقفش، والشريط بيمشي بالخطوات الحقيقية وبأوقات الجهاز نفسه من آخر مرة |

## خطوات البرنامج الجديد

1. `target_link_libraries(<app>_ui PUBLIC draftui EffectDraftCore)`، وأضف `apps/shared` للـ include.
2. اقرا `md_tokens.json` بـ `ThemeTokens::load`، ونادي `Layout::take`.
3. عدّي كل لون على `boardColors(theme, accent)`. كده الثيمات التلاتة شغالة من غير سطر زيادة.
4. خد أي مدة حركة من `draftui::motion`.
5. اعمل `opening::Look` باسم البرنامج ولونه، واديه لـ `opening::painted` جوه `start::Window::Look`.
6. ارسم العناصر من `Widgets`، والبرنامج يمسك بس الماوس فين والضغطة تعمل إيه.
7. ارسم اللوحات اللي تخص البرنامج نفسه بس.

## القواعد

- ممنوع لون أو مدة أو مسافة مشتركة تتكتب جوه برنامج. لو ناقصة، تتضاف في DraftUI وكل البرامج تاخدها.
- حاجة احتاجها برنامجين تتنقل لـ DraftUI، ومعاها اختبار، وصور قبل وبعد متطابقة.
- الرسم لازم يكون بين `begin()` و`end()`. نسخة Linux بترفض اللي Direct2D بيرفضه.

## لسه جوه FilmDraft، والدور عليه يتنقل

- نظام الضغط والسحب والتلميحات (`Editor::hit` و`startDrag`).
- صفوف القيم والكيفريمات في Effect Controls.
- صفحات Preferences، ومحرر الاختصارات، والنوافذ العايمة.
- رسم الزراير والخانات والقوايم (`Ui.cpp` و`Moves.cpp`): يتحول لـ `Widgets` زي FotoDraft.
- شاشة الفتح: لسه بترسم لوحة `Splash`، والمفروض تاخد `opening::painted`. نافذتها وشريطها بقوا في DraftUI خلاص.
