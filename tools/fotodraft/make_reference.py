#!/usr/bin/env python3
"""What Photoshop's own filters and adjustments make of a picture we know, to hold ours against.

  python3 tools/fotodraft/make_reference.py out.jsx      # one file for File > Scripts > Browse… in Photoshop
  foto-flat --reference "FotoDraft reference 1.psd" list.json    # (written beside out.jsx) says how far ours are

The script opens two pictures drawn here, runs each line of ITEMS on a copy of its picture, and leaves the copies as the
layers of two documents on the desktop with a list of what would not run. Nothing of Photoshop's is in the script, in the
pictures, or in this repository: only what we ask it to do, by the names its scripting guide gives.

An item: its name, the picture, what Photoshop is asked, what the engine is asked (None: not built yet, kept to build by).
"""
import base64, io, json, pathlib, sys

import numpy as np
from PIL import Image, ImageDraw


def colours():
    """256 x 160: every 8th step of red, green and blue, then the greys and each colour alone from 0 to 255."""
    a = np.zeros((160, 256, 3), np.uint8)
    for i in range(32768):
        r, g, b = i % 32, i // 32 % 32, i // 1024
        a[i // 256, i % 256] = [v * 255 // 31 for v in (r, g, b)]
    ramp = np.arange(256, dtype=np.uint8)
    a[128:136] = ramp[None, :, None]
    for c in range(3): a[136 + 8 * c:144 + 8 * c, :, c] = ramp
    return Image.fromarray(a)


def scene():
    """256 x 192: even sky, soft shapes, hard edges at many angles, thin lines, checks, grain and plain colours."""
    y, x = np.mgrid[0:192, 0:256].astype(float)
    a = np.stack([90 + x * 0.4 + y * 0.2, 130 + y * 0.3, 210 - y * 0.5], -1)
    for cx, cy, s, c in ((60, 50, 18, (255, 220, 120)), (190, 60, 26, (40, 90, 60)), (120, 130, 30, (220, 60, 90))):
        w = np.exp(-((x - cx) ** 2 + (y - cy) ** 2) / (2 * s * s))[..., None]
        a = a * (1 - w) + np.array(c) * w
    im = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
    d = ImageDraw.Draw(im)
    d.ellipse((90, 20, 130, 60), fill=(250, 250, 250)); d.rectangle((150, 100, 190, 140), fill=(20, 20, 30))
    d.polygon([(10, 180), (50, 100), (80, 175)], fill=(200, 40, 30)); d.line((0, 95, 255, 70), fill=(0, 0, 0), width=1)
    for i in range(8): d.line((200 + i * 6, 110, 200 + i * 6, 150), fill=(255, 255, 255), width=1 + i % 3)
    for i in range(48): d.rectangle((96 + i % 8 * 4, 150 + i // 8 * 4, 99 + i % 8 * 4, 153 + i // 8 * 4), fill=((255,) * 3, (0,) * 3)[(i + i // 8) % 2])
    for i, c in enumerate([(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (0, 255, 255), (255, 0, 255)]): d.rectangle((140 + i * 18, 160, 157 + i * 18, 180), fill=c)
    b = np.array(im).astype(int)
    n = np.zeros((40, 50), int); s = 12345
    for i in range(2000): s = (s * 1103515245 + 12345) & 0x7FFFFFFF; n[i // 50, i % 50] = (s >> 16) % 81 - 40
    b[4:44, 4:54] += n[..., None]
    return Image.fromarray(np.clip(b, 0, 255).astype(np.uint8))


def run(filter_, **v): return {'cmd': 'filter.run', 'args': {'type': filter_, **v}}
def adj(kind, **v): return {'cmd': 'image.adjust', 'args': {'type': kind, **v}}
def act(event, *values): return f'act({json.dumps(event)}, {json.dumps(values)})'  # values: key, kind, value
def px(k, v): return [k, 'px', v]
def num(k, v): return [k, 'int', v]
def real(k, v): return [k, 'real', v]
def pick(k, t, v): return [k, 'enum', t, v]
def on(k, v): return [k, 'bool', v]


C, S = 'colours', 'scene'
ITEMS = []
def item(name, chart, ps, foto): ITEMS.append({'name': name, 'chart': chart, 'ps': ps, 'foto': foto})

# ---- adjustments, on every colour
for b, c in ((-150, 0), (-100, 0), (-50, 0), (-20, 0), (20, 0), (50, 0), (100, 0), (150, 0), (0, -50), (0, -25), (0, 25), (0, 50), (0, 100), (60, 40), (-60, 40), (60, -40)):
    item(f'brightness {b} {c}', C, act('BrgC', num('Brgh', b), num('Cntr', c), on('useLegacy', False)), adj('brightness', brightness=b, contrast=c))
for b, c in ((40, 0), (0, 60), (-30, -40)): item(f'legacy {b} {c}', C, act('BrgC', num('Brgh', b), num('Cntr', c), on('useLegacy', True)), adj('brightness', legacy=1, brightness=b, contrast=c))
for v, s in ((50, 0), (100, 0), (-50, 0), (-100, 0), (0, 50), (0, 100), (0, -50), (40, 20)):
    item(f'vibrance {v} {s}', C, act('vibrance', num('vibrance', v), num('Strt', s)), adj('vibrance', vibrance=v, saturation=s))
for e, o, g in ((1, 0, 1), (-1, 0, 1), (0, 0.1, 1), (0, -0.1, 1), (0, 0, 2), (0, 0, 0.5), (0.7, 0.02, 1.2)):
    item(f'exposure {e} {o} {g}', C, act('exposure', real('exposure', e), real('offset', o), real('gammaCorrection', g)), adj('exposure', exposure=e, offset=o, gamma=g))
for h, s, l in ((30, 0, 0), (-90, 0, 0), (180, 0, 0), (0, 40, 0), (0, 100, 0), (0, -40, 0), (0, 0, 30), (0, 0, -30), (20, 30, 10)):
    item(f'hue {h} {s} {l}', C, f'hue({h}, {s}, {l}, false)', adj('hue', hue=h, saturation=s, lightness=l))
for h, s, l in ((0, 25, 0), (210, 60, 0), (40, 50, 20)): item(f'colorize {h} {s} {l}', C, f'hue({h}, {s}, {l}, true)', adj('hue', colorize=1, hue=h - 360 if h > 180 else h, saturation=s, lightness=l))
for part, at in (('shadows.', 0), ('', 1), ('highlights.', 2)):
    for keep in (1, 0):
        for v in ((60, 0, 0), (0, -60, 0), (0, 0, 100)):
            three = [[0, 0, 0] for _ in range(3)]; three[at] = list(v)
            item(f'balance {part or "midtones."}{v} {"keep" if keep else "free"}', C, f'L.adjustColorBalance({three[0]}, {three[1]}, {three[2]}, {"true" if keep else "false"})', adj('balance', luminosity=keep, **{part + n: k for n, k in zip(('red', 'green', 'blue'), v)}))
item('levels', C, 'L.adjustLevels(20, 220, 1.4, 10, 240)', adj('levels', black=20, white=220, gamma=1.4, outBlack=10, outWhite=240))
item('levels dark', C, 'L.adjustLevels(0, 255, 0.5, 0, 255)', adj('levels', gamma=0.5))
item('curves', C, 'L.adjustCurves([[0, 0], [64, 40], [190, 215], [255, 255]])', adj('curves', points=[[0, 0], [64, 40], [190, 215], [255, 255]]))
item('curves bent', C, 'L.adjustCurves([[0, 30], [100, 180], [160, 90], [255, 220]])', adj('curves', points=[[0, 30], [100, 180], [160, 90], [255, 220]]))
for rgb, d, keep in (((236, 138, 0), 25, 1), ((236, 138, 0), 80, 1), ((236, 138, 0), 80, 0), ((0, 109, 255), 50, 1)):
    item(f'photo filter {rgb} {d} {keep}', C, f'L.photoFilter(rgb{rgb}, {d}, {"true" if keep else "false"})', adj('filter', light='#%02X%02X%02X' % rgb, density=d, luminosity=keep))
item('black and white', C, act('BanW', num('Rd  ', 40), num('Yllw', 60), num('Grn ', 40), num('Cyn ', 60), num('Bl  ', 20), num('Mgnt', 80)), adj('bw'))
item('black and white strong', C, act('BanW', num('Rd  ', 150), num('Yllw', -50), num('Grn ', 100), num('Cyn ', -100), num('Bl  ', 200), num('Mgnt', 0)), adj('bw', reds=150, yellows=-50, greens=100, cyans=-100, blues=200, magentas=0))
for way in ('Rltv', 'Absl'):
    inks = {'reds': (-50, 30, 40, 20), 'greens': (60, 0, -40, 0), 'blues': (0, -60, 0, 30), 'whites': (0, 0, 30, 0), 'neutrals': (20, -10, 0, 10), 'blacks': (0, 0, 0, -40)}
    ids = {'reds': 'Rds ', 'greens': 'Grns', 'blues': 'Bls ', 'whites': 'Whts', 'neutrals': 'Ntrl', 'blacks': 'Blks'}
    item(f'selective {way}', C, f'selective({json.dumps(way)}, {json.dumps([[ids[k], *v] for k, v in inks.items()])})', adj('selective', absolute=int(way == 'Absl'), **{f'{k}.{n}': v for k, all4 in inks.items() for n, v in zip(('cyan', 'magenta', 'yellow', 'black'), all4)}))
item('mixer', C, 'L.mixChannels([[60, 50, -10, 5], [0, 80, 20, 0], [30, 0, 60, -5]], false)', adj('mixer', **{'red.red': 60, 'red.green': 50, 'red.blue': -10, 'red.constant': 5, 'green.green': 80, 'green.blue': 20, 'blue.red': 30, 'blue.blue': 60, 'blue.constant': -5}))
item('posterize 5', C, 'L.posterize(5)', adj('posterize', levels=5))
item('threshold 100', C, 'L.threshold(100)', adj('threshold', level=100))
item('desaturate', C, 'L.desaturate()', {'cmd': 'image.desaturate', 'args': {}})
item('equalize', S, 'L.equalize()', {'cmd': 'image.equalize', 'args': {}})
item('auto levels', S, 'L.autoLevels()', {'cmd': 'image.auto', 'args': {'how': 'tone'}})
item('auto contrast', S, 'L.autoContrast()', {'cmd': 'image.auto', 'args': {'how': 'contrast'}})
item('shadows highlights', S, act('adaptCorrect', ['sdwM', 'object', 'adaptCorrectTones', [['Amnt', 'percent', 50], ['Wdth', 'percent', 50], num('Rds ', 30)]], ['hglM', 'object', 'adaptCorrectTones', [['Amnt', 'percent', 30], ['Wdth', 'percent', 50], num('Rds ', 30)]], real('BlcC', 0.01), real('WhtC', 0.01), num('Cntr', 0), num('ClrC', 20)), None)

# ---- filters
for r in (0.5, 1, 2, 5, 20, 60): item(f'gaussian {r}', S, f'L.applyGaussianBlur({r})', run('gaussian', radius=r))
for r in (1, 5, 20): item(f'box {r}', S, act('boxblur', px('Rds ', r)), run('box', radius=r))
for a, d in ((0, 10), (30, 25), (90, 7)): item(f'motion {a} {d}', S, f'L.applyMotionBlur({a}, {d})', run('motion', angle=a, distance=d))
for how, ours in (('SPIN', 'spin'), ('ZOOM', 'zoom')): item(f'radial {ours}', S, f'L.applyRadialBlur(20, RadialBlurMethod.{how}, RadialBlurQuality.BEST)', run('radial', amount=20, method=ours, quality='best'))
for r, t in ((5, 15), (15, 40)): item(f'surface {r} {t}', S, act('surfaceBlur', px('Rds ', r), num('Thsh', t)), run('surface', radius=r, threshold=t))
item('smart blur', S, 'L.applySmartBlur(5, 30, SmartBlurQuality.HIGH, SmartBlurMode.NORMAL)', run('smart', radius=5, threshold=30))
item('smart blur edges', S, 'L.applySmartBlur(5, 30, SmartBlurQuality.HIGH, SmartBlurMode.EDGEONLY)', run('smart', radius=5, threshold=30, mode='edges'))
item('average', S, 'L.applyAverage()', run('average')); item('blur', S, 'L.applyBlur()', run('blurOnce')); item('blur more', S, 'L.applyBlurMore()', run('blurMore'))
item('sharpen', S, 'L.applySharpen()', run('sharpenOnce')); item('sharpen more', S, 'L.applySharpenMore()', run('sharpenMore')); item('sharpen edges', S, 'L.applySharpenEdges()', run('sharpenEdges'))
for a, r, t in ((100, 1.5, 0), (200, 5, 0), (150, 2, 20)): item(f'unsharp {a} {r} {t}', S, f'L.applyUnSharpMask({a}, {r}, {t})', {'cmd': 'filter.sharpen', 'args': {'amount': a / 100, 'radius': r}} if not t else None)
for a in (50, -50, 100): item(f'pinch {a}', S, f'L.applyPinch({a})', run('pinch', amount=a))
item('to polar', S, 'L.applyPolarCoordinates(PolarConversionType.RECTANGULARTOPOLAR)', run('polar', way='toPolar'))
item('from polar', S, 'L.applyPolarCoordinates(PolarConversionType.POLARTORECTANGULAR)', run('polar', way='toRectangle'))
for z in ('SMALL', 'MEDIUM', 'LARGE'): item(f'ripple {z.lower()}', S, f'L.applyRipple(200, RippleSize.{z})', run('ripple', amount=200, size=z.lower()))
for a, m, ours in ((100, 'NORMAL', 'normal'), (-60, 'NORMAL', 'normal'), (100, 'HORIZONTAL', 'across')): item(f'spherize {a} {ours}', S, f'L.applySpherize({a}, SpherizeMode.{m})', run('spherize', amount=a, mode=ours))
for a in (50, -200): item(f'twirl {a}', S, f'L.applyTwirl({a})', run('twirl', angle=a))
item('wave', S, 'L.applyWave(1, 40, 41, 10, 11, 100, 100, WaveType.SINE, UndefinedAreas.REPEATEDGEPIXELS, 0)', run('wave', generators=1, minLength=40, maxLength=41, minHeight=10, maxHeight=11))
for z, ours in (('PONDRIPPLES', 'pond'), ('OUTFROMCENTER', 'out'), ('AROUNDCENTER', 'around')): item(f'zigzag {ours}', S, f'L.applyZigZag(40, 5, ZigZagType.{z})', run('zigzag', amount=40, ridges=5, style=ours))
for a, k, ours, mono in ((12.5, 'UNIFORM', 'uniform', 0), (25, 'GAUSSIAN', 'gaussian', 1)): item(f'noise {ours}', S, f'L.applyAddNoise({a}, NoiseDistribution.{k}, {"true" if mono else "false"})', run('addNoise', amount=a, spread=ours, mono=mono))
item('despeckle', S, 'L.applyDespeckle()', run('despeckle'))
for r, t in ((2, 0), (4, 30)): item(f'dust {r} {t}', S, f'L.applyDustAndScratches({r}, {t})', run('dust', radius=r, threshold=t))
for r in (1, 3, 8): item(f'median {r}', S, f'L.applyMedianNoise({r})', run('median', radius=r))
item('halftone', S, act('ClrH', num('Rds ', 8), num('Ang1', 108), num('Ang2', 162), num('Ang3', 90), num('Ang4', 45)), run('halftone'))
item('crystallize', S, act('Crst', num('ClSz', 10)), run('crystallize', cell=10)); item('facet', S, act('Fct '), run('facet')); item('fragment', S, act('Frgm'), run('fragment'))
item('mezzotint', S, act('Mztn', pick('MztT', 'MztT', 'FnDt')), run('mezzotint', kind='fineDots'))
for z in (7, 20): item(f'mosaic {z}', S, act('Msc ', px('ClSz', z)), run('mosaic', cell=z))
item('pointillize', S, act('Pntl', num('ClSz', 5)), run('pointillize', cell=5))
item('clouds', S, 'L.applyClouds()', run('clouds')); item('difference clouds', S, 'L.applyDifferenceClouds()', run('differenceClouds')); item('fibers', S, act('Fbrs', num('Vrnc', 16), num('Strg', 4), num('RndS', 1)), run('fibers'))
for k, ours in (('Nrml', 'normal'), ('DrkO', 'darken'), ('LghO', 'lighten'), ('anisotropic', 'anisotropic')): item(f'diffuse {ours}', S, act('Dfs ', pick('Md  ', 'DfsM', k)), run('diffuse', mode=ours))
for a, h, m in ((135, 3, 100), (0, 1, 100), (45, 6, 250)): item(f'emboss {a} {h} {m}', S, act('Embs', num('Angl', a), num('Hght', h), num('Amnt', m)), run('emboss', angle=a, height=h, amount=m))
item('find edges', S, act('FndE'), run('findEdges')); item('solarize', S, act('Slrz'), run('solarize'))
item('tiles', S, act('Tls ', num('NmbT', 10), num('MxmO', 10), pick('FlCl', 'FlCl', 'FlBc')), run('tiles'))
for k, ours in (('Uppr', 'upper'), ('Lwr ', 'lower')): item(f'contour {ours}', S, act('TrcC', num('Lvl ', 128), pick('Edg ', 'CntE', k)), run('contour', edge=ours))
for k, ours in (('Wnd ', 'wind'), ('Blst', 'blast'), ('Stgr', 'stagger')): item(f'wind {ours}', S, act('Wnd ', pick('WndM', 'WndM', k), pick('Drct', 'Drct', 'Rght')), run('wind', method=ours, **{'from': 'left'}))
for r in (2, 10): item(f'high pass {r}', S, f'L.applyHighPass({r})', run('highPass', radius=r))
for r in (1, 5): item(f'maximum {r}', S, f'L.applyMaximum({r})', run('maximum', radius=r)); item(f'minimum {r}', S, f'L.applyMinimum({r})', run('minimum', radius=r))
for o, ours in (('WRAPAROUND', 'wrap'), ('REPEATEDGEPIXELS', 'repeat')): item(f'offset {ours}', S, f'L.applyOffset(30, -20, OffsetUndefinedAreas.{o})', run('offset', across=30, down=-20, outside=ours))
item('custom', S, 'L.applyCustomFilter([0,0,0,0,0, 0,0,-1,0,0, 0,-1,5,-1,0, 0,0,-1,0,0, 0,0,0,0,0], 1, 0)', None)
item('lens flare', S, 'L.applyLensFlare(100, [UnitValue(180, "px"), UnitValue(50, "px")], LensType.ZOOMLENS)', None)

# ---- the gallery, to build by
for name, event, values in (
        ('colored pencil', 'ClrP', dict(PncW=4, StrP=8, PprB=25)), ('cutout', 'Ct  ', dict(NmbL=4, EdgS=4, EdgF=2)), ('dry brush', 'DryB', dict(BrsS=2, BrsD=8, Txtr=1)),
        ('film grain', 'FlmG', {'Grn ': 4, 'HghA': 0, 'Intn': 10}), ('fresco', 'Frsc', dict(BrsS=2, BrsD=8, Txtr=1)), ('palette knife', 'PltK', dict(StrS=25, StDt=3, Sftn=0)),
        ('plastic wrap', 'PlsW', {'HghS': 15, 'Dtl ': 9, 'Smth': 7}), ('poster edges', 'PstE', dict(EdgT=2, EdgI=1, Pstr=2)), ('smudge stick', 'SmdS', dict(StrL=2, HghA=0, Intn=10)),
        ('sponge', 'Spng', dict(BrsS=2, Dfnt=12, Smth=5)), ('watercolor', 'Wtrc', dict(BrsD=9, ShdI=1, Txtr=1)), ('accented edges', 'AccE', dict(EdgW=2, EdgB=38, Smth=5)),
        ('angled strokes', 'AngS', dict(DrcB=50, StrL=15, Shrp=3)), ('crosshatch', 'Crsh', dict(StrL=9, Shrp=6, Strg=1)), ('dark strokes', 'DrkS', dict(Blnc=5, BlcI=6, WhtI=2)),
        ('ink outlines', 'InkO', dict(StrL=4, DrkI=20, LghI=10)), ('spatter', 'Spt ', dict(SprR=10, Smth=5)), ('sumi-e', 'Smie', dict(StrW=10, StrP=2, Cntr=16)),
        ('photocopy', 'Phtc', {'Dtl ': 7, 'Drkn': 8}), ('stamp', 'Stmp', dict(LghD=25, Smth=5)), ('chrome', 'Chrm', {'Dtl ': 4, 'Smth': 7}), ('glowing edges', 'GlwE', dict(EdgW=2, EdgB=6, Smth=5))):
    item(name, S, act(event, *([k, 'int', v] for k, v in values.items())), None)
item('diffuse glow', S, 'L.applyDiffuseGlow(6, 10, 15)', None); item('ocean ripple', S, 'L.applyOceanRipple(9, 9)', None)

SCRIPT = r'''#target photoshop
// FotoDraft: asks Photoshop to run its own filters on two small pictures and leaves the results as layers of two
// documents on the desktop. Made by tools/fotodraft/make_reference.py.
(function () {
    var PICTURES = @PICTURES@;
    var ITEMS = @ITEMS@;
    var LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    function id(s) { return s.length === 4 ? charIDToTypeID(s) : stringIDToTypeID(s); }
    function fill(d, values) {
        for (var i = 0; i < values.length; i++) {
            var v = values[i], k = id(v[0]);
            if (v[1] === "int") d.putInteger(k, v[2]);
            else if (v[1] === "real") d.putDouble(k, v[2]);
            else if (v[1] === "bool") d.putBoolean(k, v[2]);
            else if (v[1] === "px") d.putUnitDouble(k, id("#Pxl"), v[2]);
            else if (v[1] === "percent") d.putUnitDouble(k, id("#Prc"), v[2]);
            else if (v[1] === "enum") d.putEnumerated(k, id(v[2]), id(v[3]));
            else if (v[1] === "object") d.putObject(k, id(v[2]), fill(new ActionDescriptor(), v[3]));
        }
        return d;
    }
    function act(event, values) { executeAction(id(event), fill(new ActionDescriptor(), values), DialogModes.NO); }
    function hue(h, s, l, colorize) {
        var one = fill(new ActionDescriptor(), [["H   ", "int", h], ["Strt", "int", s], ["Lght", "int", l]]), list = new ActionList(), d = new ActionDescriptor();
        list.putObject(id("Hst2"), one);
        d.putBoolean(id("Clrz"), colorize);
        d.putList(id("Adjs"), list);
        executeAction(id("HStr"), d, DialogModes.NO);
    }
    function selective(way, inks) {
        var d = new ActionDescriptor(), list = new ActionList();
        for (var i = 0; i < inks.length; i++) {
            var one = new ActionDescriptor();
            one.putEnumerated(id("Clrs"), id("Clrs"), id(inks[i][0]));
            var names = ["Cyn ", "Mgnt", "Ylw ", "Blck"];
            for (var k = 0; k < 4; k++) if (inks[i][k + 1]) one.putUnitDouble(id(names[k]), id("#Prc"), inks[i][k + 1]);
            list.putObject(id("ClrC"), one);
        }
        d.putEnumerated(id("Mthd"), id("CrcM"), id(way));
        d.putList(id("ClrC"), list);
        executeAction(id("SlcC"), d, DialogModes.NO);
    }
    function rgb(r, g, b) { var c = new SolidColor(); c.rgb.red = r; c.rgb.green = g; c.rgb.blue = b; return c; }
    function bytes(text) {
        var out = [], held = 0, bits = 0;
        for (var i = 0; i < text.length; i++) {
            var v = LETTERS.indexOf(text.charAt(i));
            if (v < 0) continue;
            held = (held << 6 | v) & 0xFFFF; bits += 6;
            if (bits >= 8) { bits -= 8; out.push(String.fromCharCode(held >> bits & 255)); }
        }
        return out.join("");
    }
    var units = app.preferences.rulerUnits, dialogs = app.displayDialogs, said = [], front = app.foregroundColor, back = app.backgroundColor;
    app.preferences.rulerUnits = Units.PIXELS;
    app.displayDialogs = DialogModes.NO;
    app.foregroundColor = rgb(0, 0, 0);
    app.backgroundColor = rgb(255, 255, 255);
    try {
        var n = 0;
        for (var name in PICTURES) {
            n++;
            var file = new File(Folder.temp + "/fotodraft-" + name + ".png");
            file.encoding = "BINARY"; file.open("w"); file.write(bytes(PICTURES[name])); file.close();
            var doc = app.open(file);
            if (doc.activeLayer.isBackgroundLayer) doc.activeLayer.isBackgroundLayer = false;
            var first = doc.activeLayer;
            first.name = "chart";
            for (var i = 0; i < ITEMS.length; i++) {
                if (ITEMS[i][1] !== name) continue;
                doc.activeLayer = first;
                var L = first.duplicate();
                doc.activeLayer = L;
                L.name = ITEMS[i][0];
                try { eval(ITEMS[i][2]); } catch (e) { said.push(ITEMS[i][0] + ": " + e.message); L.remove(); }
            }
            var how = new PhotoshopSaveOptions();
            how.layers = true; how.embedColorProfile = false;
            doc.saveAs(new File(Folder.desktop + "/FotoDraft reference " + n + ".psd"), how, true);
            doc.close(SaveOptions.DONOTSAVECHANGES);
            file.remove();
        }
        var list = new File(Folder.desktop + "/FotoDraft reference.txt");
        list.encoding = "UTF-8"; list.open("w"); list.write("Photoshop " + app.version + "\n" + said.join("\n") + "\n"); list.close();
    } finally {
        app.preferences.rulerUnits = units; app.displayDialogs = dialogs; app.foregroundColor = front; app.backgroundColor = back;
    }
    alert("FotoDraft: done. The files are on the desktop: FotoDraft reference 1.psd, 2.psd and .txt");
})();
'''


def main():
    out = pathlib.Path(sys.argv[1])
    pictures = {}
    for name, made in ((C, colours()), (S, scene())):
        b = io.BytesIO(); made.save(b, 'PNG'); pictures[name] = base64.b64encode(b.getvalue()).decode()
        made.save(out.with_name(f'{name}.png'))
    names = [i['name'] for i in ITEMS]
    assert len(set(names)) == len(names)
    out.write_text(SCRIPT.replace('@PICTURES@', json.dumps(pictures)).replace('@ITEMS@', '[\n' + ',\n'.join('        ' + json.dumps([i['name'], i['chart'], i['ps']]) for i in ITEMS) + ']'))
    out.with_name('list.json').write_text(json.dumps([{k: i[k] for k in ('name', 'foto')} for i in ITEMS if i['foto']], indent=0))
    print(f'{out}: {len(ITEMS)} things to ask, {out.stat().st_size // 1024} KB')


if __name__ == '__main__':
    main()
