# FX boards and the engine

Made by `tools/draftui/extract_fx.py` from the 83 FX-* boards (one template) and the engine's `effects.list`.

- In the engine: **83** of 83
- Not in the engine yet: **0**

## In the engine

| Board | Engine type | Board rows |
|---|---|---|
| Additive Dissolve (Video Transitions › Dissolve) | `transition.additive_dissolve` | Duration, Alignment, Start, End, Show Actual Sources, Reverse |
| Alpha Glow (Video Effects › Stylize) | `filter.glow` | Glow, Brightness, Start Colour, End Colour, Use End Colour, Fade Out |
| Auto Reframe (Video Effects › Transform) | `fx.transform.auto_reframe` | Motion Preset, Aspect, Reframe Offset, Reframe Scale, Reframe Rotation, Analyze again |
| Basic 3D (Video Effects › Perspective) | `fx.perspective.basic_3d` | Swivel, Tilt, Distance to Image, Show Specular Highlight, Draw Preview Wireframe |
| Bevel Alpha (Video Effects › Perspective) | `fx.perspective.bevel_alpha` | Edge Thickness, Light Angle, Light Colour, Light Intensity |
| Black & White (Video Effects › Image Control) | `fx.image.black_white` | This effect has no settings. Use Opacity and blend in Effect Controls to mix it. |
| Brightness & Contrast (Video Effects › Adjust) | `fx.color.brightness_contrast` | Brightness, Contrast |
| Camera Blur (Video Effects › Blur & Sharpen) | `fx.blur.camera_blur` | Percent Blur |
| Change to Colour (Video Effects › Color Correction) | `fx.color.change_to_color` | From, To, Change, Change By, Hue Tolerance, Softness, View Correction Matte |
| Channel Mixer (Audio Effects › Stereo Imagery) | `fx.channel.channel_mixer` | L from L, L from R, R from L, R from R, Invert Left, Invert Right |
| Circle (Video Effects › Generate) | `shape.circle` | Center, Radius, Edge, Feather Outer Edge, Invert Circle, Colour, Opacity, Blending Mode |
| Clip Name (Video Effects › Video) | `fx.video.clip_name` | Position, Alignment, Size, Opacity, Display |
| Colour Balance (RGB) (Video Effects › Color Correction) | `fx.color.color_balance` | Red, Green, Blue |
| Colour Pass (Video Effects › Color Correction) | `fx.color.color_pass` | Colour, Similarity, Reverse |
| Constant Gain (Audio Transitions › Crossfade) | `atrans.constant_gain` | Duration, Alignment |
| Constant Power (Audio Transitions › Crossfade) | `atrans.constant_power` | Duration, Alignment |
| Corner Pin (Video Effects › Distort) | `fx.perspective.corner_pin` | Upper Left, Upper Right, Lower Left, Lower Right |
| Crop (Video Effects › Transform) | `fx.transform.crop` | Left, Top, Right, Bottom, Zoom, Feather Edges |
| Cross Dissolve (Video Transitions › Dissolve) | `transition.dissolve` | Duration, Alignment, Start, End, Show Actual Sources, Reverse, Anti-aliasing Quality |
| Cross Zoom (Video Transitions › Zoom) | `transition.cross_zoom` | Duration, Alignment, Start, End, Show Actual Sources, Reverse, Center, Zoom |
| DeEsser (Audio Effects › Amplitude and Compression) | `afx.deesser` | Mode, Threshold, Center Frequency, Bandwidth, Output |
| DeHum (Audio Effects › Noise Reduction › Restoration) | `afx.hum_remover` | Frequency, Number of harmonics, Gain |
| DeNoise (Audio Effects › Noise Reduction › Restoration) | `afx.denoise` | Amount, Processing focus, Gain, Output noise only |
| DeReverb (Audio Effects › Noise Reduction › Restoration) | `afx.dereverb` | Amount, Processing focus, Gain, Auto gain |
| Delay (Audio Effects › Delay and Echo) | `afx.delay` | Delay Time, Feedback, Mix |
| Dip to Black (Video Transitions › Dissolve) | `transition.dip_black` | Duration, Alignment, Start, End, Show Actual Sources, Reverse |
| Dip to White (Video Transitions › Dissolve) | `transition.dip_white` | Duration, Alignment, Start, End, Show Actual Sources, Reverse |
| Directional Blur (Video Effects › Blur & Sharpen) | `fx.blur.directional` | Direction, Blur Length |
| Drop Shadow (Video Effects › Perspective) | `fx.perspective.drop_shadow` | Shadow Colour, Opacity, Direction, Distance, Softness, Shadow Only |
| Dynamics (Audio Effects › Amplitude and Compression) | `afx.dynamics` | AutoGate, Enabled, Threshold, Compressor, Enabled, Threshold, Ratio, Attack, Release, Auto, Makeup, Limiter, Enabled, Threshold, Soft Clip |
| Echo (Video Effects › Time) | `fx.time.echo` | Echo Time (seconds), Number of Echoes, Starting Intensity, Decay, Echo Operator |
| Emboss (Video Effects › Stylize) | `fx.stylize.emboss` | Direction, Relief, Contrast, Blend With Original |
| Enhance Speech (Audio Effects › Noise Reduction › Restoration) | `afx.enhance_speech` | Enhance, Enhanced on this computer · 1 min 40 s, Mix Amount, Reduce background, Keep breaths |
| Exponential Fade (Audio Transitions › Crossfade) | `atrans.exponential_fade` | Duration, Alignment |
| Extract (Video Effects › Adjust) | `fx.adjust.extract` | Black Input Level, White Input Level, Softness, Invert |
| Film Dissolve (Video Transitions › Dissolve) | `transition.film_dissolve` | Duration, Alignment, Start, End, Show Actual Sources, Reverse |
| Film Grain (Video Effects › Noise & Grain) | `fx.noise.film_grain` | Amount, Size, Softness, Saturation |
| Find Edges (Video Effects › Stylize) | `fx.stylize.find_edges` | Invert, Blend With Original |
| 4-Colour Gradient (Video Effects › Generate) | `fx.generate.four_color_gradient` | Positions & Colours, Point 1, Colour 1, Point 2, Colour 2, Point 3, Colour 3, Point 4, Colour 4, Blend, Jitter, Opacity, Blending Mode |
| Gamma Correction (Video Effects › Image Control) | `fx.image.gamma_correction` | Gamma |
| Gaussian Blur (Video Effects › Blur & Sharpen) | `filter.blur` | Blurriness, Blur Dimensions, Repeat Edge Pixels |
| Gradient (Video Effects › Generate) | `source.gradient` | Start of Ramp, Start Colour, End of Ramp, End Colour, Ramp Shape, Ramp Scatter, Blend With Original |
| Hard Limiter (Audio Effects › Amplitude and Compression) | `afx.hard_limiter` | Maximum Amplitude, Input Boost, Look-ahead Time, Release Time, Link Channels |
| Horizontal Flip (Video Effects › Transform) | `fx.transform.flip` | This effect has no settings. |
| Invert (Video Effects › Channel) | `fx.channel.invert` | Channel, Blend With Original |
| Iris Round (Video Transitions › Iris) | `transition.iris_round` | Duration, Alignment, Start, End, Show Actual Sources, Reverse, Center, Border Width, Border Colour |
| Lens Distortion (Video Effects › Distort) | `fx.distort.lens_distortion` | Curvature, Vertical Decentering, Horizontal Decentering, Vertical Prism FX, Horizontal Prism FX, Fill Alpha, Fill Colour |
| Lens Flare (Video Effects › Generate) | `fx.generate.lens_flare` | Flare Center, Flare Brightness, Lens Type, Blend With Original |
| Levels (Video Effects › Adjust) | `fx.adjust.levels` | Channel, Black Input Level, White Input Level, Black Output Level, White Output Level, Gamma |
| Light Cuts Slash (Video Transitions › Light Cuts) | `transition.light_cuts_slash` | Duration, Alignment, Start, End, Show Actual Sources, Reverse, Angle, Slash Count, Slash Width, Edge Glow, Colour |
| Linear Wipe (Video Effects › Transition) | `fx.transition.linear_wipe` | Transition Completion, Wipe Angle, Feather |
| Luma Key (Video Effects › Keying) | `fx.keying.luma_key` | Threshold, Cutoff |
| Lumetri Color (Video Effects › Color Correction) | `fx.color.lumetri_basic` | Basic Correction, Input LUT, Temperature, Tint, Exposure, Contrast, Highlights, Shadows, Whites, Blacks, Saturation, Creative, Look, Intensity, Curves, Color Wheels & Match, Shadows, HSL Secondary, Vignette, Amount |
| Median (Video Effects › Noise & Grain) | `fx.noise.median` | Radius, Operate on Alpha Channel |
| Mirror (Video Effects › Distort) | `fx.distort.mirror` | Reflection Center, Reflection Angle |
| Morph Cut (Video Transitions › Dissolve) | `transition.morph_cut` | Analysing in background · 68 %, Duration, Alignment |
| Mosaic (Video Effects › Stylize) | `fx.stylize.mosaic` | Horizontal Blocks, Vertical Blocks, Sharp Colours |
| Multiband Compressor (Audio Effects › Amplitude and Compression) | `afx.multiband_compressor` | Presets, Band 1 · 0–120 Hz, Band 2 · 120 Hz–2 kHz, Band 3 · 2–10 kHz, Band 4 · 10 kHz +, Output Gain, Limiter, Brickwall Limiter |
| Noise (Video Effects › Noise & Grain) | `fx.noise.noise` | Amount of Noise, Use Colour Noise, Clip Result Values |
| Object Mask (Video Effects › Keying) | `fx.keying.object_mask` | Object, Select object, Track, Tracked 412 of 412 frames, Mask Feather, Mask Expansion, Mask Opacity, Inverted |
| Offset (Video Effects › Distort) | `fx.distort.offset` | Shift Center To, Blend With Original |
| Parametric Equalizer (Audio Effects › Filter and EQ) | `afx.parametric_eq` | Presets, Bands, Low Shelf, Band 1, Band 2, Band 3, Band 4, High Shelf, Master Gain, Constant Q |
| Pitch Shifter (Audio Effects › Time and Pitch) | `afx.pitch_shifter` | Semi-tones, Cents, Ratio, Precision, Pitch Settings, Use Appropriate Defaults |
| Posterize Time (Video Effects › Time) | `fx.time.posterize_time` | Frame Rate |
| Posterize (Video Effects › Stylize) | `fx.stylize.posterize` | Level |
| ProcAmp (Video Effects › Adjust) | `fx.adjust.proc_amp` | Brightness, Contrast, Hue, Saturation, Split Screen, Split Percent |
| Push (Video Transitions › Slide) | `transition.push` | Duration, Alignment, Start, End, Show Actual Sources, Reverse, Direction |
| Radial Wipe (Video Effects › Transition) | `fx.transition.radial_wipe` | Transition Completion, Start Angle, Wipe Center, Wipe, Feather |
| Replicate (Video Effects › Stylize) | `fx.stylize.replicate` | Count |
| Sharpen (Video Effects › Blur & Sharpen) | `fx.blur.sharpen` | Sharpen Amount |
| Slide (Video Transitions › Slide) | `transition.slide` | Duration, Alignment, Start, End, Show Actual Sources, Reverse, Direction, Border Width, Border Colour |
| Strobe Light (Video Effects › Stylize) | `fx.stylize.strobe_light` | Strobe Colour, Blend With Original, Strobe Duration (secs), Strobe Period (secs), Random Strobe Probability, Strobe, Strobe Operator |
| Studio Reverb (Audio Effects › Reverb) | `afx.studio_reverb` | Presets, Room Size, Decay, Early Reflections, Width, High Frequency Cut, Low Frequency Cut, Damping, Diffusion, Dry, Wet |
| Timecode (Video Effects › Video) | `fx.video.timecode` | Position, Size, Opacity, Field Symbol, Format, Timecode Source, Time Display, Offset |
| Tint (Video Effects › Color Correction) | `fx.color.tint` | Map Black To, Map White To, Amount to Tint |
| Track Matte Key (Video Effects › Keying) | `fx.keying.track_matte_key` | Matte, Composite Using, Reverse |
| Transform (Video Effects › Distort) | `filter.transform` | Anchor Point, Position, Uniform Scale, Scale, Skew, Skew Axis, Rotation, Opacity, Use Composition’s Shutter Angle, Shutter Angle |
| Ultra Key (Video Effects › Keying) | `fx.keying.chroma_key` | Output, Setting, Key Colour, Matte Generation, Transparency, Highlight, Shadow, Tolerance, Pedestal, Matte Cleanup, Choke, Soften, Contrast, Mid Point, Spill Suppression, Desaturate, Range, Spill, Luma, Colour Correction, Saturation, Hue, Luminance |
| Unsharp Mask (Video Effects › Blur & Sharpen) | `fx.blur.unsharp_mask` | Amount, Radius, Threshold |
| Vertical Flip (Video Effects › Transform) | `fx.transform.flip` | This effect has no settings. |
| Warp Stabilizer (Video Effects › Distort) | `fx.distort.warp_stabilizer` | Analyze, Analysing in background (step 1 of 2) · 42 %, Stabilization, Result, Smoothness, Method, Preserve Scale, Framing, Auto-scale, Maximum Scale, Action-Safe Margin, Advanced, Detailed Analysis, Rolling Shutter Ripple |
| Wave Warp (Video Effects › Distort) | `fx.distort.wave_warp` | Wave Type, Wave Height, Wave Width, Direction, Wave Speed, Pinning, Phase, Antialiasing |
| Wipe (Video Transitions › Wipe) | `transition.wipe` | Duration, Alignment, Start, End, Show Actual Sources, Reverse, Direction, Border Width, Border Colour |

## Not in the engine yet

| Board | Folder | Board rows |
|---|---|---|
