# web/: المحرك في المتصفح

نفس كود المحرك، مبني WebAssembly عشان برامج الويب على effectdraft.com. مفيش نسخة تانية من الحساب: `photo.wasm` بيتبني من `engine/src/photo` نفسه.

| الملف | إيه ده |
|---|---|
| `photo_api.cpp` | واجهة C لـ JavaScript فوق `qd::photo` |
| `include/qd/core/JobSystem.h` | نظام الشغل بخيط واحد، مكان نسخة الكمبيوتر |
| `build.py` | البناء. محتاج `pip install ziglang==0.17.1` بس |
| `test.mjs` و`test_native.cpp` | نفس المشهد على الويب وعلى الكمبيوتر، ولازم كل بايت يطلع زي التاني |

```bash
python3 web/build.py --native && node web/test.mjs
```

## قسم الصور (`engine/photo`)

- بيدمج بلون المستند نفسه زي برامج الصور، مش بالضوء الخطي زي الفيديو. `ops::composite` بيفضل للفيديو.
- 28 طريقة دمج، ماسك بكسلات وماسك شكل بكثافة، طبقات مقصوصة، ومجموعات بتعدّي أو لوحدها، وFill منفصل عن الشفافية.
- `flatten` بياخد مساحة من المستند، فضربة الفرشة بترسم اللي اتغير بس.

**لسه ناقص:** Knockout، قصّ المجموعات، نعومة الماسك (feather)، و"Transparency Shapes Layer" وهي مقفولة. وDissolve شكل النقط فيها مش نفس نقط Photoshop. تأثيرات الطبقات وطبقات التعديل خطوة لوحدها.
