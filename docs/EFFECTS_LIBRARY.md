# مكتبة المؤثرات (Effects Library)

> هذا الملف يُولَّد تلقائياً من المحرك نفسه: `python3 tools/gen_effects_doc.py build/qdraft-cli`

- مؤثرات فيديو: **123**
- انتقالات: **107**
- مولّدات وعُقد تركيب: **8**
- مؤثرات صوت: **51**
- تعمل على كرت الشاشة (GPU): **228**، والباقي على المعالج (CPU) بنتائج مطابقة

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
| Bokeh Blur | `fx.blur.bokeh` | Bokeh Blur | ✅ |
| Focus Blur | `fx.blur.focus` | Focus Blur | ✅ |
| Compound Blur | `fx.blur.compound` | Compound Blur | ✅ |
| Channel Blur | `fx.blur.channel` | Channel Blur | ✅ |
| Radial Blur | `fx.blur.radial` | Radial Blur | ✅ |
| Reduce Interlace Flicker | `fx.blur.interlace_flicker` | Reduce Interlace Flicker | ✅ |

### Color Correction

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Exposure & Color | `filter.color` | — | ✅ |
| Draft Color Basic Correction | `fx.color.lumetri_basic` | Lumetri Color | ✅ |
| RGB Curves | `fx.color.rgb_curves` | RGB Curves | ✅ |
| Color Mode | `fx.color.mode` | — | ✅ |
| Draft Color Curves | `fx.color.lumetri_curves` | Lumetri Color (Curves) | ✅ |
| HSL Secondary | `fx.color.hsl_secondary` | Lumetri Color (HSL Secondary) | ✅ |
| Draft Color Creative | `fx.color.lumetri_creative` | Lumetri Color (Creative) | ✅ |
| Draft Color Vignette | `fx.color.lumetri_vignette` | Lumetri Color (Vignette) | ✅ |
| Apply LUT (.cube) | `fx.color.lut` | Lumetri Color (Input LUT) | ✅ |
| Brightness & Contrast | `fx.color.brightness_contrast` | Brightness & Contrast | ✅ |
| Color Balance | `fx.color.color_balance` | Color Balance | ✅ |
| Hue / Saturation | `fx.color.hue_saturation` | Color Balance (HLS) | ✅ |
| Tint | `fx.color.tint` | Tint | ✅ |
| Vibrance | `fx.color.vibrance` | — | ✅ |
| Colour Pass | `fx.color.color_pass` | Colour Pass | ✅ |
| Change to Colour | `fx.color.change_to_color` | Change to Colour | ✅ |
| ASC CDL | `fx.color.asc_cdl` | ASC CDL | ✅ |
| Video Limiter | `fx.color.video_limiter` | Video Limiter | ✅ |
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
| Magnify | `fx.distort.magnify` | Magnify | ✅ |
| Turbulent Displace | `fx.distort.turbulent_displace` | Turbulent Displace | ✅ |
| Camera Shake | `fx.distort.camera_shake` | Camera Shake | ✅ |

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
| Motion Tile | `fx.stylize.motion_tile` | Motion Tile | ✅ |
| Clone | `fx.stylize.clone` | Clone | ✅ |
| Long Shadow | `fx.stylize.long_shadow` | Long Shadow | ✅ |
| Stroke | `fx.stylize.stroke` | Stroke | ✅ |
| Color Emboss | `fx.stylize.color_emboss` | Color Emboss | ✅ |
| Roughen Edges | `fx.stylize.roughen_edges` | Roughen Edges | ✅ |
| Brush Strokes | `fx.stylize.brush_strokes` | Brush Strokes | ✅ |

### Adjust

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Levels | `fx.adjust.levels` | Levels | ✅ |
| Channel Mixer | `fx.channel.channel_mixer` | Channel Mixer | ✅ |
| Extract | `fx.adjust.extract` | Extract | ✅ |
| ProcAmp | `fx.adjust.proc_amp` | ProcAmp | ✅ |
| Lighting Effects | `fx.adjust.lighting` | Lighting Effects | ✅ |

### Image Control

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Black & White | `fx.image.black_white` | Black & White | ✅ |
| Gamma Correction | `fx.image.gamma_correction` | Gamma Correction | ✅ |
| Color Replace | `fx.image.color_replace` | Color Replace | ✅ |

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
| Rounded Crop | `fx.transform.rounded_crop` | Rounded Crop | ✅ |
| Edge Feather | `fx.transform.edge_feather` | Edge Feather | ✅ |

### Keying

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Chroma Key | `fx.keying.chroma_key` | Ultra Key | ✅ |
| Luma Key | `fx.keying.luma_key` | Luma Key | ✅ |
| Track Matte Key | `fx.keying.track_matte_key` | Track Matte Key | ✅ |
| Object Mask | `fx.keying.object_mask` | Object Mask | ✅ |
| Color Key | `fx.keying.color_key` | Color Key | ✅ |
| Alpha Adjust | `fx.keying.alpha_adjust` | Alpha Adjust | ✅ |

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
| Lightning | `fx.generate.lightning` | Lightning | ✅ |
| Gradient | `fx.generate.gradient` | Gradient | ✅ |

### Transition

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Linear Wipe | `fx.transition.linear_wipe` | Linear Wipe | ✅ |
| Radial Wipe | `fx.transition.radial_wipe` | Radial Wipe | ✅ |
| Block Dissolve | `fx.transition.block_dissolve` | Block Dissolve | ✅ |

### Time

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Posterize Time | `fx.time.posterize_time` | Posterize Time | ✅ |
| Echo | `fx.time.echo` | Echo | ✅ |

### Lights & Glows

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Echo Glow | `fx.light.echo_glow` | Echo Glow | ✅ |
| Edge Glow | `fx.light.edge_glow` | Edge Glow | ✅ |
| Glint | `fx.light.glint` | Glint | ✅ |
| Light Leaks | `fx.light.light_leaks` | Light Leaks | ✅ |
| RGB Split | `fx.light.rgb_split` | RGB Split | ✅ |
| Volumetric Rays | `fx.light.volumetric_rays` | Volumetric Rays | ✅ |
| Wonder Glow | `fx.light.wonder_glow` | Wonder Glow | ✅ |

### Video

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| SDR Conform | `fx.video.sdr_conform` | SDR Conform | ✅ |
| Clip Name | `fx.video.clip_name` | Clip Name | ✅ |
| Timecode | `fx.video.timecode` | Timecode | ✅ |

### Immersive Video

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| VR Blur | `fx.vr.blur` | VR Blur | ✅ |
| VR Glow | `fx.vr.glow` | VR Glow | ✅ |
| VR Sharpen | `fx.vr.sharpen` | VR Sharpen | ✅ |
| VR De-Noise | `fx.vr.denoise` | VR De-Noise | ✅ |
| VR Chromatic Aberrations | `fx.vr.chromatic_aberrations` | VR Chromatic Aberrations | ✅ |
| VR Color Gradients | `fx.vr.color_gradients` | VR Color Gradients | ✅ |
| VR Digital Glitch | `fx.vr.digital_glitch` | VR Digital Glitch | ✅ |
| VR Fractal Noise | `fx.vr.fractal_noise` | VR Fractal Noise | ✅ |
| VR Rotate Sphere | `fx.vr.rotate_sphere` | VR Rotate Sphere | ✅ |
| VR Plane to Sphere | `fx.vr.plane_to_sphere` | VR Plane to Sphere | ✅ |
| VR Projection | `fx.vr.projection` | VR Projection | ✅ |

### Technical

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Linear Overlay | `fx.linear.overlay` | — | CPU |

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
| Non-Additive Dissolve | `transition.non_additive_dissolve` | Non-Additive Dissolve | ✅ |
| Blur Dissolve | `transition.blur_dissolve` | Blur Dissolve | ✅ |
| Burn Alpha | `transition.burn_alpha` | Burn Alpha | ✅ |
| Dip to Color | `transition.dip_color` | Dip to Color | ✅ |
| Luma Fade | `transition.luma_fade` | Gradient Wipe | ✅ |
| Mosaic | `transition.mosaic` | Mosaic | ✅ |

### Wipe

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Wipe | `transition.wipe` | Wipe | ✅ |
| Clock Wipe | `transition.clock_wipe` | Clock Wipe | ✅ |
| Linear Wipe | `transition.linear_wipe` | Linear Wipe | ✅ |
| Neon Wipe | `transition.neon_wipe` | Neon Wipe | ✅ |
| Panel Wipe | `transition.panel_wipe` | Panel Wipe | ✅ |
| Plateau Wipe | `transition.plateau_wipe` | Plateau Wipe | ✅ |
| Radial Wipe | `transition.radial_wipe` | Radial Wipe | ✅ |
| Soft Wipe | `transition.soft_wipe` | Soft Wipe | ✅ |
| Star Wipe | `transition.star_wipe` | Star Wipe | ✅ |
| Stretch Wipe | `transition.stretch_wipe` | Stretch Wipe | ✅ |

### Lights & Blurs

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Light Cuts Slash | `transition.light_cuts_slash` | Light Cuts Slash | ✅ |
| Cross Zoom | `transition.cross_zoom` | Cross Zoom | ✅ |
| Burn Chroma | `transition.burn_chroma` | Burn Chroma | ✅ |
| Chroma Leaks | `transition.chroma_leaks` | Chroma Leaks | ✅ |
| Directional Blur | `transition.directional_blur` | Directional Blur | ✅ |
| Flare | `transition.flare` | Flare | ✅ |
| Flash | `transition.flash` | Flash | ✅ |
| Glow | `transition.glow` | Glow | ✅ |
| Lens Blur | `transition.lens_blur` | Lens Blur | ✅ |
| Light Leak | `transition.light_leak` | Light Leak | ✅ |
| Light Sweep | `transition.light_sweep` | Light Sweep | ✅ |
| Phosphor | `transition.phosphor` | Phosphor | ✅ |
| Radial Blur | `transition.radial_blur` | Radial Blur | ✅ |
| Ray | `transition.ray` | Ray | ✅ |
| Solarize | `transition.solarize` | Solarize | ✅ |
| Stripe | `transition.stripe` | Stripe | ✅ |
| Zoom Blur | `transition.zoom_blur` | Zoom Blur | ✅ |

### Slide

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Push | `transition.push` | Push | ✅ |
| Slide | `transition.slide` | Slide | ✅ |
| 3D Roll | `transition.roll_3d` | 3D Roll | ✅ |
| Film Roll | `transition.film_roll` | Film Roll | ✅ |
| Roll | `transition.roll` | Roll | ✅ |
| Split | `transition.split` | Split | ✅ |
| Stretch | `transition.stretch` | Stretch | ✅ |
| Whip | `transition.whip` | Whip | ✅ |

### Legacy

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Iris Round | `transition.iris_round` | Iris Round | ✅ |
| Barn Doors | `transition.barn_doors` | Barn Doors | ✅ |
| Iris Box | `transition.iris_box` | Iris Box | ✅ |
| Iris Cross | `transition.iris_cross` | Iris Cross | ✅ |
| Iris Diamond | `transition.iris_diamond` | Iris Diamond | ✅ |
| Band Slide | `transition.band_slide` | Band Slide | ✅ |
| Center Split | `transition.center_split` | Center Split | ✅ |
| Page Turn | `transition.page_turn` | Page Turn | ✅ |
| Band Wipe | `transition.band_wipe` | Band Wipe | ✅ |
| Checker Wipe | `transition.checker_wipe` | Checker Wipe | ✅ |
| Checkerboard | `transition.checkerboard` | CheckerBoard | ✅ |
| Inset | `transition.inset` | Inset | ✅ |
| Paint Splatter | `transition.paint_splatter` | Paint Splatter | ✅ |
| Pinwheel | `transition.pinwheel` | Pinwheel | ✅ |
| Random Blocks | `transition.random_blocks` | Random Blocks | ✅ |
| Random Wipe | `transition.random_wipe` | Random Wipe | ✅ |
| Spiral Boxes | `transition.spiral_boxes` | Spiral Boxes | ✅ |
| Wedge Wipe | `transition.wedge_wipe` | Wedge Wipe | ✅ |
| Zig-Zag Blocks | `transition.zigzag_blocks` | Zig-Zag Blocks | ✅ |

### Animation

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Block Motion | `transition.block_motion` | Cube Spin | ✅ |
| Flip Motion | `transition.flip_motion` | Flip Over | ✅ |
| Fold Motion | `transition.fold_motion` | Fold Up | ✅ |
| Pop Motion | `transition.pop_motion` | Pop Motion | ✅ |
| Pull Motion | `transition.pull_motion` | Pull Motion | ✅ |
| Spin Motion | `transition.spin_motion` | Spin Motion | ✅ |
| Spring Motion | `transition.spring_motion` | Spring Motion | ✅ |
| Travel Motion | `transition.travel_motion` | Travel Motion | ✅ |

### Grunge & Distort

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Chaos | `transition.chaos` | Chaos | ✅ |
| Earthquake | `transition.earthquake` | Earthquake | ✅ |
| Flicker | `transition.flicker` | Flicker | ✅ |
| Glass | `transition.glass` | Glass | ✅ |
| Glitch | `transition.glitch` | Glitch | ✅ |
| Grunge | `transition.grunge` | Grunge | ✅ |
| Kaleidoscope | `transition.kaleidoscope` | Kaleidoscope | ✅ |
| Liquid Distortion | `transition.liquid_distortion` | Liquid Distortion | ✅ |
| TV Power | `transition.tv_power` | TV Power | ✅ |
| VHS Damage | `transition.vhs_damage` | VHS Damage | ✅ |

### Immersive Video

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| VR Chroma Leaks | `transition.vr_chroma_leaks` | VR Chroma Leaks | ✅ |
| VR Gradient Wipe | `transition.vr_gradient_wipe` | VR Gradient Wipe | ✅ |
| VR Iris Wipe | `transition.vr_iris_wipe` | VR Iris Wipe | ✅ |
| VR Light Leaks | `transition.vr_light_leaks` | VR Light Leaks | ✅ |
| VR Light Rays | `transition.vr_light_rays` | VR Light Rays | ✅ |
| VR Mobius Zoom | `transition.vr_mobius_zoom` | VR Mobius Zoom | ✅ |
| VR Random Blocks | `transition.vr_random_blocks` | VR Random Blocks | ✅ |
| VR Spherical Blur | `transition.vr_spherical_blur` | VR Spherical Blur | ✅ |

### Smart Tools

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Motion Camera | `transition.motion_camera` | Motion Camera | ✅ |
| Shape Dissolve | `transition.shape_dissolve` | Shape Dissolve | ✅ |
| Shape Flow | `transition.shape_flow` | Shape Flow | ✅ |
| Motion Tween | `transition.motion_tween` | Motion Tween | CPU |

### Transformers

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| 3D Spin | `transition.spin_3d` | 3D Spin | ✅ |
| 3D Spinback | `transition.spinback_3d` | 3D Spinback | ✅ |
| Frame | `transition.frame` | Frame | ✅ |
| Louver | `transition.louver` | Venetian Blinds | ✅ |
| Mirror | `transition.mirror` | Mirror | ✅ |
| Page Peel | `transition.page_peel` | Page Peel | ✅ |
| Slice | `transition.slice` | Slice | ✅ |
| Wave | `transition.wave` | Wave | ✅ |

### Text

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Text Animator | `transition.text_animator` | Text Animator | CPU |
| Typewriter | `transition.typewriter` | Typewriter | CPU |

## المولّدات والتركيب

### Generate

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Solid | `source.solid` | Color Matte | ✅ |
| Gradient | `source.gradient` | — | CPU |
| External Input | `source.external` | — | CPU |
| Text (Arabic-ready) | `fx.generate.text` | Text | ✅ |

### Shape

| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |
|---|---|---|---|
| Circle | `shape.circle` | Circle | ✅ |
| Rectangle | `shape.rect` | — | ✅ |
| Shape | `shape.draw` | — | CPU |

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
| Dynamics Processing | `afx.dynamics_processing` | Dynamics Processing |
| Tube-modeled Compressor | `afx.tube_compressor` | Tube-modeled Compressor |

### Delay and Echo

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Delay | `afx.delay` | Delay |
| Analog Delay | `afx.analog_delay` | Analog Delay |

### Filter and EQ

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Parametric Equalizer | `afx.parametric_eq` | Parametric Equalizer |
| Highpass | `afx.highpass` | Highpass |
| Lowpass | `afx.lowpass` | Lowpass |
| Bandpass | `afx.bandpass` | Bandpass |
| Simple Notch Filter | `afx.notch` | Simple Notch Filter |
| Bass | `afx.bass` | Bass |
| Treble | `afx.treble` | Treble |
| Graphic Equalizer (10 Bands) | `afx.graphic_eq` | Graphic Equalizer (10 Bands) |
| Graphic Equalizer (20 Bands) | `afx.graphic_eq20` | Graphic Equalizer (20 Bands) |
| Graphic Equalizer (30 Bands) | `afx.graphic_eq30` | Graphic Equalizer (30 Bands) |
| Notch Filter | `afx.notch_filter` | Notch Filter |
| Scientific Filter | `afx.scientific_filter` | Scientific Filter |
| FFT Filter | `afx.fft_filter` | FFT Filter |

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
| Automatic Click Remover | `afx.click_remover` | Automatic Click Remover |

### Reverb

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Studio Reverb | `afx.studio_reverb` | Studio Reverb |
| Convolution Reverb | `afx.convolution_reverb` | Convolution Reverb |

### Special

| المؤثر | المعرّف (type) | يقابل في أدوبي |
|---|---|---|
| Distortion | `afx.distortion` | Distortion |
| Invert | `afx.invert` | Invert |
| Vocal Enhancer | `afx.vocal_enhancer` | Vocal Enhancer |
| Mastering | `afx.mastering` | Mastering |
| Guitar Suite | `afx.guitar_suite` | Guitar Suite |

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
