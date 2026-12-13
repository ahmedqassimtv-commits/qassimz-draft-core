# مكتبة المؤثرات (Effects Library)

> هذا الملف يُولَّد تلقائياً من المحرك نفسه: `python3 tools/gen_effects_doc.py build/qdraft-cli`

- مؤثرات فيديو: **47**
- انتقالات: **11**
- مولّدات وعُقد تركيب: **6**
- مؤثرات صوت: **29**
- تعمل على كرت الشاشة (GPU): **27**، والباقي على المعالج (CPU) بنتائج مطابقة

عمود "يقابل في أدوبي" هو ما يستخدمه مستورد ملفات بريمير وأفتر إفكتس لتحويل المؤثر تلقائياً إلى مقابله عندنا.

## مؤثرات الفيديو

### Blur & Sharpen

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Gaussian Blur | `filter.blur` | Gaussian Blur | ✅ |
| Directional Blur | `fx.blur.directional` | Directional Blur | CPU |
| Zoom Blur | `fx.blur.radial_zoom` | — | CPU |
| Sharpen | `fx.blur.sharpen` | Sharpen | CPU |
| Unsharp Mask | `fx.blur.unsharp_mask` | Unsharp Mask | CPU |

### Color Correction

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Exposure & Color | `filter.color` | — | ✅ |
| Lumetri Basic Correction | `fx.color.lumetri_basic` | Lumetri Color | ✅ |
| RGB Curves | `fx.color.rgb_curves` | RGB Curves | ✅ |
| Apply LUT (.cube) | `fx.color.lut` | Lumetri Color (Input LUT) | ✅ |
| Brightness & Contrast | `fx.color.brightness_contrast` | Brightness & Contrast | ✅ |
| Color Balance | `fx.color.color_balance` | Color Balance | ✅ |
| Hue / Saturation | `fx.color.hue_saturation` | Color Balance (HLS) | ✅ |
| Tint | `fx.color.tint` | Tint | ✅ |
| Vibrance | `fx.color.vibrance` | — | ✅ |

### Distort

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Transform | `filter.transform` | Transform | ✅ |
| Mirror | `fx.distort.mirror` | Mirror | CPU |
| Offset | `fx.distort.offset` | Offset | CPU |
| Lens Distortion | `fx.distort.lens_distortion` | Lens Distortion | CPU |
| Twirl | `fx.distort.twirl` | Twirl | CPU |
| Wave Warp | `fx.distort.wave_warp` | Wave Warp | CPU |
| Spherize | `fx.distort.spherize` | Spherize | CPU |

### Basic

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Opacity | `filter.opacity` | — | ✅ |

### Stylize

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Glow | `filter.glow` | Alpha Glow | CPU |
| Vignette | `filter.vignette` | Lumetri Color (Vignette) | ✅ |
| Posterize | `fx.stylize.posterize` | Posterize | ✅ |
| Threshold | `fx.stylize.threshold` | Threshold | ✅ |
| Solarize | `fx.stylize.solarize` | Solarize | ✅ |
| Mosaic | `fx.stylize.mosaic` | Mosaic | CPU |
| Emboss | `fx.stylize.emboss` | Emboss | CPU |
| Find Edges | `fx.stylize.find_edges` | Find Edges | CPU |
| Replicate | `fx.stylize.replicate` | Replicate | CPU |
| Strobe Light | `fx.stylize.strobe_light` | Strobe Light | CPU |

### Adjust

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Levels | `fx.adjust.levels` | Levels | ✅ |
| Channel Mixer | `fx.channel.channel_mixer` | Channel Mixer | ✅ |

### Image Control

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Black & White | `fx.image.black_white` | Black & White | ✅ |

### Channel

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Invert | `fx.channel.invert` | Invert | ✅ |

### Perspective

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Corner Pin | `fx.perspective.corner_pin` | Corner Pin | CPU |

### Transform

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Crop | `fx.transform.crop` | Crop | CPU |
| Flip | `fx.transform.flip` | Horizontal Flip | CPU |

### Keying

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Chroma Key | `fx.keying.chroma_key` | Ultra Key | ✅ |
| Luma Key | `fx.keying.luma_key` | Luma Key | ✅ |

### Noise & Grain

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Noise | `fx.noise.noise` | Noise | CPU |
| Fractal Noise | `fx.noise.fractal_noise` | Fractal Noise | CPU |

### Generate

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| 4-Color Gradient | `fx.generate.four_color_gradient` | 4-Color Gradient | CPU |
| Grid | `fx.generate.grid` | Grid | CPU |
| Ramp | `fx.generate.ramp` | Ramp | CPU |
| Lens Flare | `fx.generate.lens_flare` | Lens Flare | CPU |

## الانتقالات

### Dissolve

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Cross Dissolve | `transition.dissolve` | Cross Dissolve | ✅ |
| Dip to Black | `transition.dip_black` | Dip to Black | ✅ |
| Dip to White | `transition.dip_white` | Dip to White | ✅ |
| Additive Dissolve | `transition.additive_dissolve` | Additive Dissolve | CPU |
| Cross Dissolve (Display) | `transition.cross_dissolve_gamma` | — | CPU |

### Wipe

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Wipe | `transition.wipe` | Wipe | CPU |
| Barn Doors | `transition.barn_doors` | Barn Doors | CPU |

### Slide

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Push | `transition.push` | Push | CPU |
| Slide | `transition.slide` | Slide | CPU |

### Iris

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Iris Round | `transition.iris_round` | Iris Round | CPU |

### Zoom

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Cross Zoom | `transition.cross_zoom` | Cross Zoom | CPU |

## المولّدات والتركيب

### Generate

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Solid | `source.solid` | Color Matte | ✅ |
| Gradient | `source.gradient` | — | CPU |
| External Input | `source.external` | — | CPU |

### Shape

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Circle | `shape.circle` | Circle | CPU |
| Rectangle | `shape.rect` | — | CPU |

### Composite

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Merge | `composite.merge` | — | ✅ |

## مؤثرات الصوت

الصوت يُعالج على المعالج (CPU)، وهذا هو المعيار في كل برامج الصوت الاحترافية.

### Amplitude and Compression

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Amplify | `afx.amplify` | Amplify |
| Channel Volume | `afx.channel_volume` | Channel Volume |
| Single-band Compressor | `afx.compressor` | Single-band Compressor |
| Hard Limiter | `afx.hard_limiter` | Hard Limiter |
| Noise Gate | `afx.noise_gate` | Dynamics (Gate) |
| DeEsser | `afx.deesser` | DeEsser |

### Delay and Echo

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Delay | `afx.delay` | Delay |

### Filter and EQ

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Parametric Equalizer | `afx.parametric_eq` | Parametric Equalizer |
| Highpass | `afx.highpass` | Highpass |
| Lowpass | `afx.lowpass` | Lowpass |
| Bandpass | `afx.bandpass` | Bandpass |
| Notch Filter | `afx.notch` | Notch Filter |
| Bass | `afx.bass` | Bass |
| Treble | `afx.treble` | Treble |

### Modulation

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Chorus | `afx.chorus` | Chorus/Flanger |
| Flanger | `afx.flanger` | Flanger |
| Phaser | `afx.phaser` | Phaser |
| Tremolo | `afx.tremolo` | — |

### Noise Reduction/Restoration

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Hum Remover | `afx.hum_remover` | DeHummer |

### Reverb

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Studio Reverb | `afx.studio_reverb` | Studio Reverb |

### Special

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Distortion | `afx.distortion` | Distortion |
| Invert | `afx.invert` | Invert |

### Stereo Imagery

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Stereo Expander | `afx.stereo_expander` | Stereo Expander |
| Balance | `afx.balance` | Balance |
| Swap Channels | `afx.swap_channels` | Swap Channels |
| Fill Left with Right | `afx.fill_left` | Fill Left with Right |
| Fill Right with Left | `afx.fill_right` | Fill Right with Left |
| Mono Mix | `afx.mono` | — |

### Time and Pitch

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Pitch Shifter | `afx.pitch_shifter` | Pitch Shifter |
