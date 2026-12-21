# The effects family: the boards' effects and the engine's

Made by `tools/draftui/gen_fx_names.py` from the audit test's own output - the parameters the engine
really reports for each effect type (`clip.get`) against the rows each board draws. Nothing here is
typed by hand. Every row below is drawn today as a disabled control, because the panel matches a board
row to an engine parameter by its label and no pair exists for it.

## DeEsser (`afx.deesser`)

- Board rows with nothing behind them (5): Mode, Threshold, Center Frequency, Bandwidth, Output
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Delay (`afx.delay`)

- Board rows with nothing behind them (3): Delay Time, Feedback, Mix
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## DeNoise (`afx.denoise`)

- Board rows with nothing behind them (4): Amount, Processing focus, Gain, Output noise only
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## DeReverb (`afx.dereverb`)

- Board rows with nothing behind them (4): Amount, Processing focus, Gain, Auto gain
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Dynamics (`afx.dynamics`)

- Board rows with nothing behind them (12): Enabled, Threshold, Enabled, Threshold, Ratio, Attack, Release, Auto, Makeup, Enabled, Threshold, Soft Clip
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Enhance Speech (`afx.enhance_speech`)

- Board rows with nothing behind them (5): Enhance, Enhanced on this computer · 1 min 40 s, Mix Amount, Reduce background, Keep breaths
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Hard Limiter (`afx.hard_limiter`)

- Board rows with nothing behind them (5): Maximum Amplitude, Input Boost, Look-ahead Time, Release Time, Link Channels
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## DeHum (`afx.hum_remover`)

- Board rows with nothing behind them (3): Frequency, Number of harmonics, Gain
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Multiband Compressor (`afx.multiband_compressor`)

- Board rows with nothing behind them (8): Presets, Band 1 · 0–120 Hz, Band 2 · 120 Hz–2 kHz, Band 3 · 2–10 kHz, Band 4 · 10 kHz +, Output Gain, Limiter, Brickwall Limiter
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Parametric Equalizer (`afx.parametric_eq`)

- Board rows with nothing behind them (9): Presets, Low Shelf, Band 1, Band 2, Band 3, Band 4, High Shelf, Master Gain, Constant Q
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Pitch Shifter (`afx.pitch_shifter`)

- Board rows with nothing behind them (5): Semi-tones, Cents, Ratio, Precision, Use Appropriate Defaults
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Studio Reverb (`afx.studio_reverb`)

- Board rows with nothing behind them (11): Presets, Room Size, Decay, Early Reflections, Width, High Frequency Cut, Low Frequency Cut, Damping, Diffusion, Dry, Wet
- The engine's parameters (0): -
- Which it is: **the engine reports no parameters for this effect**.

## Gaussian Blur (`filter.blur`)

- Board rows with nothing behind them (2): Blur Dimensions, Repeat Edge Pixels
- The engine's parameters (1): Blurriness
- Which it is: **the engine has different parameters**.

## Alpha Glow (`filter.glow`)

- Board rows with nothing behind them (6): Glow, Brightness, Start Colour, End Colour, Use End Colour, Fade Out
- The engine's parameters (3): Intensity, Radius, Threshold
- Which it is: **the engine has different parameters**.

## Transform (`filter.transform`)

- Board rows with nothing behind them (5): Uniform Scale, Skew, Skew Axis, Use Composition’s Shutter Angle, Shutter Angle
- The engine's parameters (5): Anchor Point, Opacity, Position, Rotation, Scale
- Which it is: **the engine has some of them**.

## Levels (`fx.adjust.levels`)

- Board rows with nothing behind them (5): Channel, Black Input Level, White Input Level, Black Output Level, White Output Level
- The engine's parameters (5): Gamma, Input Black, Input White, Output Black, Output White
- Which it is: **the engine has some of them**.

## Invert (`fx.channel.invert`)

- Board rows with nothing behind them (1): Channel
- The engine's parameters (1): Blend With Original
- Which it is: **the engine has different parameters**.

## Colour Balance (RGB) (`fx.color.color_balance`)

- Board rows with nothing behind them (3): Red, Green, Blue
- The engine's parameters (9): highlight Blue Balance, highlight Green Balance, highlight Red Balance, midtone Blue Balance, midtone Green Balance, midtone Red Balance, shadow Blue Balance, shadow Green Balance, shadow Red Balance
- Which it is: **the engine has some of them**.

## Lumetri Color (`fx.color.lumetri_basic`)

- Board rows with nothing behind them (4): Input LUT, Look, Intensity, Amount
- The engine's parameters (10): Blacks, Contrast, Exposure, Highlights, Saturation, Shadows, Temperature, Tint, Vibrance, Whites
- Which it is: **the engine has different parameters**.

## Lens Distortion (`fx.distort.lens_distortion`)

- Board rows with nothing behind them (6): Vertical Decentering, Horizontal Decentering, Vertical Prism FX, Horizontal Prism FX, Fill Alpha, Fill Colour
- The engine's parameters (1): Curvature
- Which it is: **the engine has different parameters**.

## Offset (`fx.distort.offset`)

- Board rows with nothing behind them (1): Blend With Original
- The engine's parameters (1): Shift Center To
- Which it is: **the engine has different parameters**.

## Warp Stabilizer (`fx.distort.warp_stabilizer`)

- Board rows with nothing behind them (2): Analyze, Analysing in background (step 1 of 2) · 42 %
- The engine's parameters (9): Action-Safe Margin, Detailed Analysis, Framing, Maximum Scale, Method, Preserve Scale, Result, Rolling Shutter Ripple, Smoothness
- Which it is: **the engine has different parameters**.

## Wave Warp (`fx.distort.wave_warp`)

- Board rows with nothing behind them (4): Wave Type, Pinning, Phase, Antialiasing
- The engine's parameters (4): Direction, Wave Height, Wave Speed, Wave Width
- Which it is: **the engine has some of them**.

## 4-Colour Gradient (`fx.generate.four_color_gradient`)

- Board rows with nothing behind them (6): Colour 1, Colour 2, Colour 3, Colour 4, Jitter, Blending Mode
- The engine's parameters (10): Blend, Color 1, Color 2, Color 3, Color 4, Opacity, Point 1, Point 2, Point 3, Point 4
- Which it is: **the engine has some of them**.

## Lens Flare (`fx.generate.lens_flare`)

- Board rows with nothing behind them (1): Lens Type
- The engine's parameters (3): Blend With Original, Flare Brightness, Flare Center
- Which it is: **the engine has different parameters**.

## Ultra Key (`fx.keying.chroma_key`)

- Board rows with nothing behind them (18): Output, Setting, Key Colour, Transparency, Highlight, Shadow, Pedestal, Choke, Soften, Contrast, Mid Point, Desaturate, Range, Spill, Luma, Saturation, Hue, Luminance
- The engine's parameters (4): Key Color, Edge Softness, Spill Suppression, Tolerance
- Which it is: **the engine has some of them**.

## Object Mask (`fx.keying.object_mask`)

- Board rows with nothing behind them (1): Tracked 412 of 412 frames
- The engine's parameters (7): Inverted, Mask Expansion, Mask Feather, Mask Opacity, Object, Select object, Track
- Which it is: **the engine has different parameters**.

## Noise (`fx.noise.noise`)

- Board rows with nothing behind them (2): Use Colour Noise, Clip Result Values
- The engine's parameters (3): Amount of Noise, Animated, Use Color Noise
- Which it is: **the engine has some of them**.

## Emboss (`fx.stylize.emboss`)

- Board rows with nothing behind them (1): Contrast
- The engine's parameters (3): Blend With Original, Direction, Relief
- Which it is: **the engine has different parameters**.

## Mosaic (`fx.stylize.mosaic`)

- Board rows with nothing behind them (1): Sharp Colours
- The engine's parameters (2): Horizontal Blocks, Vertical Blocks
- Which it is: **the engine has different parameters**.

## Strobe Light (`fx.stylize.strobe_light`)

- Board rows with nothing behind them (4): Strobe Colour, Random Strobe Probability, Strobe, Strobe Operator
- The engine's parameters (4): Blend With Original, Strobe Color, Strobe Duration (secs), Strobe Period (secs)
- Which it is: **the engine has some of them**.

## Crop (`fx.transform.crop`)

- Board rows with nothing behind them (2): Zoom, Feather Edges
- The engine's parameters (5): Bottom, Edge Feather, Left, Right, Top
- Which it is: **the engine has some of them**.

## Circle (`shape.circle`)

- Board rows with nothing behind them (6): Edge, Feather Outer Edge, Invert Circle, Colour, Opacity, Blending Mode
- The engine's parameters (3): Center, Fill, Radius
- Which it is: **the engine has different parameters**.

## The three kinds, counted in rows

| what the engine reports | rows |
|---|---|
| the engine reports no parameters for this effect | 74 |
| the engine has some of them | 49 |
| the engine has different parameters | 32 |

The owner decides, per effect, whether the engine grows the parameters the board describes, or the
board is re-specified to what the engine does. Neither is a naming fix, and a mapping table that paired
these rows would make controls live that do nothing.
