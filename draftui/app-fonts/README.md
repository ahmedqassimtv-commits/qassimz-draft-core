# app-fonts/: خطوط البرامج الجاية، نفس خطوط تصميمها بالظبط

دي نفس الخطوط اللي في تصميمات الواجهات في `design/`، بنفس العائلات والأوزان. **ما تتغيرش.** لو التصميم قال خط، البرنامج بيستخدمه هو بالظبط، من غير بديل ولا وزن تاني.

| البرنامج | الواجهة | الأرقام والتايم كود | العربي | اسم البرنامج |
|---|---|---|---|---|
| MotionDraft Pro 2027 (`motiondraft-pro/`) | Barlow 400 · 500 · 600 · 700 | Azeret Mono 400 · 500 (ملف واحد متغيّر الوزن) | Vazirmatn 400 · 500 · 700 | — |
| EffectDraft Suite 2027 (`effectdraft-suite/`) | Barlow 400 · 500 · 600 · 700 (أرقام متساوية العرض، ومفيش أي خط Mono) | Barlow | Vazirmatn | Geist 500 · 600 (ملف واحد متغيّر الوزن) |

الأوزان دي هي اللي التصميم بيطلبها بالحرف في كل لوحة:
- **MotionDraft:** `family=Barlow:wght@400;500;600;700` و`Azeret+Mono:wght@400;500` و`Vazirmatn:wght@400;500;700`.
- **Suite:** `family=Geist:wght@500;600` و`Barlow:wght@400;500;600;700`.
- خطوط زي Cairo وTajawal وAmiri اللي في صفحات «Fonts» جوه تصميم الـ Suite، دي عيّنات من مكتبة Draft Fonts، مش خطوط الواجهة.

## ليه مش في `draftui/fonts/`؟
`draftui/fonts/` بيتشحن مع FilmDraft Pro 2027، وFilmDraft بيحمّل كل خط فيه. الخطوط دي محطوطة لوحدها عشان FilmDraft يفضل زي ما هو ما يتغيرش. ولما كل برنامج يتبني، بياخد الفولدر بتاعه.

## المصدر والرخصة
- **المصدر:** [github.com/google/fonts](https://github.com/google/fonts)، commit `ba5b6e57f9ba58c967fbe54dafb5eaa12fcc77c9`.
- **الرخصة:** كل العائلات **SIL Open Font License 1.1**، وملف الرخصة جنب كل خط (`OFL-*.txt`). مسموح تتشحن جوه برنامج تجاري، بشرط ملف الرخصة يطلع معاها، وما تتباعش لوحدها كخط.
- Vazirmatn منسوخ من `draftui/fonts/` (نفس الملفات اللي FilmDraft بيستخدمها).

## بصمات SHA-256
```
84e6a4d61e7c3e21f3c50ea6a4f7e5303a3467864c038be6ea3759bab8d547f9  effectdraft-suite/Barlow-Bold.ttf
f8906f762cb73dca441da034bc363b2d8e2e68bc10d5c05e58717646c20cc4b4  effectdraft-suite/Barlow-Medium.ttf
95aa02c7c43096e0dd44d787ba6216864a67157e402adab59b35572e0c1577ea  effectdraft-suite/Barlow-Regular.ttf
86577cb32f8abe3673db53ca0f4221e6856751a4f6730c867e00f720f8bb1fc5  effectdraft-suite/Barlow-SemiBold.ttf
73894e0448cae90a92b6c2f8732b7bb9acb7b94c418bff559dad4a18e1de9659  effectdraft-suite/Geist[wght].ttf
0d9980a86b0326e9224ed132836cc5f539c596e28252823b228d6157b30acc04  effectdraft-suite/Vazirmatn-Bold.ttf
896548b0444d8db6ed06a021ee14d017880f825e09678a3ca6caf27ba4d64de1  effectdraft-suite/Vazirmatn-Medium.ttf
068264a53c64705a4930843cb1b17479f0d28d6a23741d6495175aca1a1e6f09  effectdraft-suite/Vazirmatn-Regular.ttf
a8a1e9231017bb93df5d4676d74235ed1bee3a10a27d424cc04ab2c5a4661357  effectdraft-suite/Vazirmatn-SemiBold.ttf
f13962c26c1baa864aff7768364001f9bca6e506f41b9a3037c0d6a31e2ca736  motiondraft-pro/AzeretMono[wght].ttf
84e6a4d61e7c3e21f3c50ea6a4f7e5303a3467864c038be6ea3759bab8d547f9  motiondraft-pro/Barlow-Bold.ttf
f8906f762cb73dca441da034bc363b2d8e2e68bc10d5c05e58717646c20cc4b4  motiondraft-pro/Barlow-Medium.ttf
95aa02c7c43096e0dd44d787ba6216864a67157e402adab59b35572e0c1577ea  motiondraft-pro/Barlow-Regular.ttf
86577cb32f8abe3673db53ca0f4221e6856751a4f6730c867e00f720f8bb1fc5  motiondraft-pro/Barlow-SemiBold.ttf
0d9980a86b0326e9224ed132836cc5f539c596e28252823b228d6157b30acc04  motiondraft-pro/Vazirmatn-Bold.ttf
896548b0444d8db6ed06a021ee14d017880f825e09678a3ca6caf27ba4d64de1  motiondraft-pro/Vazirmatn-Medium.ttf
068264a53c64705a4930843cb1b17479f0d28d6a23741d6495175aca1a1e6f09  motiondraft-pro/Vazirmatn-Regular.ttf
a8a1e9231017bb93df5d4676d74235ed1bee3a10a27d424cc04ab2c5a4661357  motiondraft-pro/Vazirmatn-SemiBold.ttf
```
