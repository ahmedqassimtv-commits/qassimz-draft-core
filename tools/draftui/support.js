// Board runtime for the FilmDraft Pro 2027 design boards (*.dc.html), so they lay out in a plain browser the way the
// design canvas shows them: runs the board's Component script, fills {{...}}, <sc-for>, <sc-if>, and turns
// <dc-import name="Icon"> / <dc-import name="Photo"> into the package's icons and photos.
// window.__duiIcons (glyph -> SVG text) and window.__duiPhotos (folder URL) are set by the extractor.
(function () {
  class DCLogic {
    constructor(p) { this.props = p || {}; this.state = {}; }
    setState(s) { Object.assign(this.state, typeof s === 'function' ? s(this.state) : s); }
  }
  window.DCLogic = DCLogic;

  const kebab = (g) => String(g).replace(/([a-z0-9])([A-Z])/g, '$1-$2').replace(/([A-Z])([A-Z][a-z])/g, '$1-$2').toLowerCase();
  const evalIn = (expr, scope) => {
    try { return new Function(...Object.keys(scope), 'return (' + expr + ');')(...Object.values(scope)); }
    catch (e) { return undefined; }
  };
  const interp = (str, scope) => {
    const whole = str.match(/^\s*\{\{([\s\S]*?)\}\}\s*$/);
    if (whole) return evalIn(whole[1], scope);
    return str.replace(/\{\{([\s\S]*?)\}\}/g, (_, e) => { const v = evalIn(e, scope); return v == null || v === false ? '' : String(v); });
  };

  function icon(attrs) {
    const size = attrs.size || '16';
    const svg = (window.__duiIcons || {})[kebab(attrs.glyph)] || (window.__duiIcons || {})[attrs.glyph] || '';
    const span = document.createElement('span');
    span.setAttribute('style', `display:inline-flex;width:${size}px;height:${size}px;flex-shrink:0;line-height:0`);
    span.innerHTML = svg.replace(/<svg\b/, `<svg width="${size}" height="${size}"`);
    const s = span.querySelector('svg');
    if (s) { s.style.width = size + 'px'; s.style.height = size + 'px'; s.style.display = 'block'; }
    return span;
  }

  function photo(attrs) {
    const div = document.createElement('div');
    div.setAttribute('style', `position:relative;width:100%;aspect-ratio:${attrs.ratio || '16 / 9'};overflow:hidden;line-height:0`);
    const img = document.createElement('img');
    const scene = { title: 'desert' }[attrs.scene] || attrs.scene || 'felucca';  // the title card is the desert frame
    img.src = (window.__duiPhotos || '') + scene + '.jpg';
    img.setAttribute('style', `width:100%;height:100%;object-fit:cover;display:block;filter:${attrs.filter || 'none'}`);
    div.appendChild(img);
    return div;
  }

  function expand(node, scope, out) {
    if (node.nodeType === 3) { out.push(document.createTextNode(interp(node.textContent, scope))); return; }
    if (node.nodeType !== 1) return;
    const tag = node.tagName.toLowerCase();
    if (tag === 'sc-for') {
      const list = interp(node.getAttribute('list') || '', scope) || [];
      const as = node.getAttribute('as') || 'item';
      (Array.isArray(list) ? list : []).forEach((item, index) => {
        const s = Object.assign({}, scope, { [as]: item, index });
        for (const c of node.childNodes) expand(c, s, out);
      });
      return;
    }
    if (tag === 'sc-if') {
      if (interp(node.getAttribute('value') || '', scope)) for (const c of node.childNodes) expand(c, scope, out);
      return;
    }
    if (tag === 'dc-import') {
      const attrs = {};
      for (const a of node.attributes) attrs[a.name] = interp(a.value, scope);
      out.push(attrs.name === 'Photo' ? photo(attrs) : icon(attrs));
      return;
    }
    if (tag === 'script' && node.hasAttribute('data-dc-script')) return;
    const svgNs = 'http://www.w3.org/2000/svg';
    const el = node.namespaceURI === svgNs || node.closest && node.closest('svg') ? document.createElementNS(svgNs, node.tagName)
                                                                              : document.createElement(node.tagName.toLowerCase());
    for (const a of node.attributes) {
      const v = interp(a.value, scope);
      if (v !== '' && v != null && v !== false) el.setAttribute(a.name, v === true ? '' : v);
    }
    const kids = [];
    for (const c of node.childNodes) expand(c, scope, kids);
    kids.forEach((k) => el.appendChild(k));
    out.push(el);
  }

  function run() {
    const script = document.querySelector('script[data-dc-script]');
    let vals = {};
    if (script) {
      try {
        const props = JSON.parse(script.getAttribute('data-props') || '{}');
        const Comp = new Function('DCLogic', script.textContent + '\nreturn typeof Component !== "undefined" ? Component : null;')(DCLogic);
        if (Comp) {
          const c = new Comp(props);
          const v = typeof c.renderVals === 'function' ? c.renderVals() : {};
          vals = Object.assign({}, props, c.state || {}, v || {});
        }
      } catch (e) { window.__duiError = String(e); }
    }
    const root = document.querySelector('x-dc') || document.body;
    root.querySelectorAll('helmet').forEach((h) => { [...h.children].forEach((c) => document.head.appendChild(c)); h.remove(); });
    const out = [];
    for (const c of [...root.childNodes]) expand(c, vals, out);
    root.replaceChildren(...out);
    window.__duiReady = true;
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', run); else run();
})();
