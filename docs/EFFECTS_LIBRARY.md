# مكتبة المؤثرات (Effects Library)

> هذا الملف يُولَّد تلقائياً من المحرك نفسه: `python3 tools/gen_effects_doc.py build/qdraft-cli`

- مؤثرات فيديو: **71**
- انتقالات: **14**
- مولّدات وعُقد تركيب: **7**
- مؤثرات صوت: **37**
- تعمل على كرت الشاشة (GPU): **86**، والباقي على المعالج (CPU) بنتائج مطابقة

عمود "يقابل في أدوبي" هو ما يستخدمه مستورد ملفات بريمير وأفتر إفكتس لتحويل المؤثر تلقائياً إلى مقابله عندنا.

## مؤثرات الفيديو

### Blur & Sharpen

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Gaussian Blur | `filter.blur` | Gaussian Blur | ✅ |
| Directional Blur | `fx.blur.directional` | Directional Blur | ✅ |
| Zoom Blur | `fx.blur.radial_zoom` | — | ✅ |
| Sharpen | `fx.blur.sharpen` | Sharpen | ✅ |
| Unsharp Mask | `fx.blur.unsharp_mask` | Unsharp Mask | ✅ |
| Camera Blur | `fx.blur.camera_blur` | Camera Blur | ✅ |

### Color Correction

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Exposure & Color | `filter.color` | — | ✅ |
| Draft Color Basic Correction | `fx.color.lumetri_basic` | Lumetri Color | ✅ |
| RGB Curves | `fx.color.rgb_curves` | RGB Curves | ✅ |
| Apply LUT (.cube) | `fx.color.lut` | Lumetri Color (Input LUT) | ✅ |
| Brightness & Contrast | `fx.color.brightness_contrast` | Brightness & Contrast | ✅ |
| Color Balance | `fx.color.color_balance` | Color Balance | ✅ |
| Hue / Saturation | `fx.color.hue_saturation` | Color Balance (HLS) | ✅ |
| Tint | `fx.color.tint` | Tint | ✅ |
| Vibrance | `fx.color.vibrance` | — | ✅ |
| Colour Pass | `fx.color.color_pass` | Colour Pass | ✅ |
| Change to Colour | `fx.color.change_to_color` | Change to Colour | ✅ |
| Color Space Transform | `fx.color.cst` | Color Space Transform | CPU |

### Distort

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Transform | `filter.transform` | Transform | ✅ |
| Mirror | `fx.distort.mirror` | Mirror | ✅ |
| Offset | `fx.distort.offset` | Offset | ✅ |
| Lens Distortion | `fx.distort.lens_distortion` | Lens Distortion | ✅ |
| Twirl | `fx.distort.twirl` | Twirl | ✅ |
| Wave Warp | `fx.distort.wave_warp` | Wave Warp | ✅ |
| Spherize | `fx.distort.spherize` | Spherize | ✅ |
| Warp Stabilizer | `fx.distort.warp_stabilizer` | Warp Stabilizer | ✅ |

### Basic

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Opacity | `filter.opacity` | — | ✅ |

### Stylize

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Glow | `filter.glow` | Alpha Glow | ✅ |
| Vignette | `filter.vignette` | Lumetri Color (Vignette) | ✅ |
| Posterize | `fx.stylize.posterize` | Posterize | ✅ |
| Threshold | `fx.stylize.threshold` | Threshold | ✅ |
| Solarize | `fx.stylize.solarize` | Solarize | ✅ |
| Mosaic | `fx.stylize.mosaic` | Mosaic | ✅ |
| Emboss | `fx.stylize.emboss` | Emboss | ✅ |
| Find Edges | `fx.stylize.find_edges` | Find Edges | ✅ |
| Replicate | `fx.stylize.replicate` | Replicate | ✅ |
| Strobe Light | `fx.stylize.strobe_light` | Strobe Light | ✅ |

### Adjust

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Levels | `fx.adjust.levels` | Levels | ✅ |
| Channel Mixer | `fx.channel.channel_mixer` | Channel Mixer | ✅ |
| Extract | `fx.adjust.extract` | Extract | ✅ |
| ProcAmp | `fx.adjust.proc_amp` | ProcAmp | ✅ |

### Image Control

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Black & White | `fx.image.black_white` | Black & White | ✅ |
| Gamma Correction | `fx.image.gamma_correction` | Gamma Correction | ✅ |

### Channel

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Invert | `fx.channel.invert` | Invert | ✅ |
| Shift Channels | `fx.channel.shift_channels` | Shift Channels | CPU |

### Matte

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Simple Choker | `fx.matte.simple_choker` | Simple Choker | CPU |

### Perspective

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Corner Pin | `fx.perspective.corner_pin` | Corner Pin | ✅ |
| Drop Shadow | `fx.perspective.drop_shadow` | Drop Shadow | ✅ |
| Bevel Alpha | `fx.perspective.bevel_alpha` | Bevel Alpha | ✅ |
| Basic 3D | `fx.perspective.basic_3d` | Basic 3D | ✅ |

### Transform

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Crop | `fx.transform.crop` | Crop | ✅ |
| Flip | `fx.transform.flip` | Horizontal Flip | ✅ |
| Auto Reframe | `fx.transform.auto_reframe` | Auto Reframe | ✅ |

### Keying

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Chroma Key | `fx.keying.chroma_key` | Ultra Key | ✅ |
| Luma Key | `fx.keying.luma_key` | Luma Key | ✅ |
| Track Matte Key | `fx.keying.track_matte_key` | Track Matte Key | ✅ |
| Object Mask | `fx.keying.object_mask` | Object Mask | ✅ |

### Noise & Grain

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Noise | `fx.noise.noise` | Noise | ✅ |
| Fractal Noise | `fx.noise.fractal_noise` | Fractal Noise | ✅ |
| Median | `fx.noise.median` | Median | ✅ |
| Film Grain | `fx.noise.film_grain` | Film Grain | ✅ |

### Generate

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| 4-Color Gradient | `fx.generate.four_color_gradient` | 4-Color Gradient | ✅ |
| Grid | `fx.generate.grid` | Grid | ✅ |
| Ramp | `fx.generate.ramp` | Ramp | ✅ |
| Lens Flare | `fx.generate.lens_flare` | Lens Flare | ✅ |

### Transition

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Linear Wipe | `fx.transition.linear_wipe` | Linear Wipe | ✅ |
| Radial Wipe | `fx.transition.radial_wipe` | Radial Wipe | ✅ |

### Time

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Posterize Time | `fx.time.posterize_time` | Posterize Time | ✅ |
| Echo | `fx.time.echo` | Echo | ✅ |

### Video

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Clip Name | `fx.video.clip_name` | Clip Name | ✅ |
| Timecode | `fx.video.timecode` | Timecode | ✅ |

## الانتقالات

### Dissolve

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Cross Dissolve | `transition.dissolve` | Cross Dissolve | ✅ |
| Morph Cut | `transition.morph_cut` | Morph Cut | ✅ |
| Dip to Black | `transition.dip_black` | Dip to Black | ✅ |
| Dip to White | `transition.dip_white` | Dip to White | ✅ |
| Additive Dissolve | `transition.additive_dissolve` | Additive Dissolve | ✅ |
| Cross Dissolve (Display) | `transition.cross_dissolve_gamma` | — | ✅ |
| Film Dissolve | `transition.film_dissolve` | Film Dissolve | ✅ |

### Wipe

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Wipe | `transition.wipe` | Wipe | ✅ |
| Barn Doors | `transition.barn_doors` | Barn Doors | ✅ |

### Light Cuts

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Light Cuts Slash | `transition.light_cuts_slash` | Light Cuts Slash | ✅ |

### Slide

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Push | `transition.push` | Push | ✅ |
| Slide | `transition.slide` | Slide | ✅ |

### Iris

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Iris Round | `transition.iris_round` | Iris Round | ✅ |

### Zoom

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Cross Zoom | `transition.cross_zoom` | Cross Zoom | ✅ |

## المولّدات والتركيب

### Generate

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Solid | `source.solid` | Color Matte | ✅ |
| Gradient | `source.gradient` | — | CPU |
| External Input | `source.external` | — | CPU |
| Text (Arabic-ready) | `fx.generate.text` | Text | CPU |

### Shape

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Circle | `shape.circle` | Circle | ✅ |
| Rectangle | `shape.rect` | — | ✅ |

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
| Dynamics | `afx.dynamics` | Dynamics |
| Multiband Compressor | `afx.multiband_compressor` | Multiband Compressor |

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
| DeNoise | `afx.denoise` | DeNoise |
| DeReverb | `afx.dereverb` | DeReverb |
| Enhance Speech | `afx.enhance_speech` | Enhance Speech |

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

### Crossfade

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Constant Gain | `atrans.constant_gain` | Constant Gain |
| Constant Power | `atrans.constant_power` | Constant Power |
| Exponential Fade | `atrans.exponential_fade` | Exponential Fade |
