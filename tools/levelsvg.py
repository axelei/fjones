"""A level as an SVG to look around in a browser: levelpreview.py --svg.

One file with everything in it. On the left a search box and lists (start, exit,
cards, switches, doors, lifts...); on the right the plan, which the wheel zooms
and the mouse drags. Every entry, sector and trigger is a link: clicking it
goes there, marks it and says what it is and what it is tied to. The address
says where you are, so level15.svg#S212 (or #T17, #exit) opens right there.
"""

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "levelgen"))
import reach  # noqa: E402

TRIGGERS = ("switch", "button", "shoot", "walk", "rewalk", "teleport", "monsterteleport",
            "monsterteleport_once", "tolines")


def inside_point(m, si):
    """A point of sector si to hang its number on."""
    x0, y0, x1, y1 = m.bbox[si]
    middle = ((x0 + x1) / 2, (y0 + y1) / 2)
    best = None
    for i in range(8):
        for j in range(8):
            x, y = x0 + (x1 - x0) * (i + 0.5) / 8, y0 + (y1 - y0) * (j + 0.5) / 8
            if m.sector_at(x, y) == si:
                d = (x - middle[0]) ** 2 + (y - middle[1]) ** 2
                if best is None or d < best[0]:
                    best = (d, x, y)
    if m.sector_at(*middle) == si or best is None:
        return middle
    return best[1], best[2]


def level_data(src):
    """What the page needs to know, as plain lists."""
    defaults = src.get("defaults", {})
    m = reach.Map(src)
    sectors, edges = [], []
    for i, s in enumerate(src["sectors"]):
        full = {**defaults, **s}
        rings = [full["poly"]] + [h["poly"] if isinstance(h, dict) else h for h in full.get("holes", [])]
        x0, y0, x1, y1 = m.bbox[i]
        cx, cy = inside_point(m, i)
        info = {k: full[k] for k in ("floor", "ceil", "floortex", "type", "tag", "lock", "damage", "secret",
                                     "hidden", "breakable", "remote", "to") if full.get(k) not in (None, False, "")}
        info.update(sky=full.get("ceiltex") == "sky", box=[x0, y0, x1, y1], at=[round(cx), round(cy)],
                    near=sorted(m.neigh[i]), rings=[[[p[0], p[1]] for p in r] for r in rings])
        sectors.append(info)
        for ring in rings:
            for k, p in enumerate(ring):
                at = p[2] if len(p) > 2 else {}
                q = ring[(k + 1) % len(ring)]
                for kind in TRIGGERS:
                    if kind in at:
                        edges.append({"kind": kind, "tag": at[kind], "action": at.get("action"),
                                      "lock": at.get("lock"), "s": i, "a": [p[0], p[1]], "b": [q[0], q[1]]})
    for line in src.get("lines", []):
        a, b = line["a"], line["b"]
        for kind in TRIGGERS:
            if kind in line:
                edges.append({"kind": kind, "tag": line[kind], "action": line.get("action"), "lock": None,
                              "s": m.sector_at((a[0] + b[0]) / 2, (a[1] + b[1]) / 2), "a": a, "b": b})
    things = [{"type": t["type"], "x": t["x"], "y": t["y"], "s": m.sector_at(t["x"], t["y"]),
               "tag": t.get("tag")} for t in src.get("things", [])]
    return {"name": src.get("name", ""), "sectors": sectors, "edges": edges, "things": things}


STYLE = """
svg { background:#181a1e; }
#panel { font:13px Consolas, monospace; color:#dde; background:#22252b; height:100%; overflow:auto;
         box-sizing:border-box; padding:8px; user-select:text; }
#panel h1 { font-size:16px; margin:0 0 6px; }
#panel h2 { font-size:13px; margin:10px 0 2px; color:#9ab; cursor:pointer; }
#panel a { color:#8cf; cursor:pointer; text-decoration:underline; }
#panel input { width:100%; box-sizing:border-box; font:inherit; padding:4px; }
#info { background:#2d3139; padding:6px; margin:6px 0; white-space:pre-wrap; }
#map { cursor:grab; }
.sec { stroke:#0c0c0e; stroke-width:1; vector-effect:non-scaling-stroke; }
.sec:hover { filter:brightness(1.35); cursor:pointer; }
.trig { stroke-width:4; vector-effect:non-scaling-stroke; cursor:pointer; }
.num { fill:#f4f4f4; stroke:#000; stroke-width:0.18em; paint-order:stroke; text-anchor:middle;
       dominant-baseline:middle; pointer-events:none; font-family:Consolas, monospace; }
.thing { stroke:#000; stroke-width:1; vector-effect:non-scaling-stroke; cursor:pointer; }
.mark { fill:none; stroke:#fff; stroke-width:5; vector-effect:non-scaling-stroke; pointer-events:none; }
.tied { fill:none; stroke:#f4c; stroke-width:4; stroke-dasharray:8 5; vector-effect:non-scaling-stroke;
        pointer-events:none; }
.jump { stroke:#3ef; stroke-width:3; stroke-dasharray:10 7; vector-effect:non-scaling-stroke;
        pointer-events:none; animation:flow 0.7s linear infinite; }
.jump.monster { stroke:#f96; }
.end { fill:none; stroke:#3ef; stroke-width:3; vector-effect:non-scaling-stroke; pointer-events:none; }
.end.monster { stroke:#f96; }
@keyframes flow { to { stroke-dashoffset:-17; } } /* the dashes run from origin to destination */
"""

SCRIPT = r"""
const NS = 'http://www.w3.org/2000/svg';
const map = document.getElementById('map'), layer = document.getElementById('over');
const panel = document.getElementById('panel'), info = document.getElementById('info');
const S = D.sectors, E = D.edges, T = D.things;
const COLORS = {switch:'#f4c', button:'#f4c', shoot:'#fa3', walk:'#7e7', rewalk:'#7e7', teleport:'#3ef',
    monsterteleport:'#c74', monsterteleport_once:'#c74', tolines:'#3ef'};
const CARDS = {redcard:'#e62828', yellowcard:'#f0dc28', bluecard:'#466ef5'};
const MONSTERS = 'zombie cop dog cyborg cyborgred gazer beast beastgrey goblin goblinred charger turret turretsmg turretgren demon'.split(' ');

function el(parent, name, attrs, title) {
    const e = document.createElementNS(NS, name);
    for (const k in attrs) e.setAttribute(k, attrs[k]);
    if (title) el(e, 'title', {}).textContent = title;
    parent.appendChild(e);
    return e;
}
const path = s => s.rings.map(r => 'M' + r.map(p => p[0] + ' ' + -p[1]).join('L') + 'Z').join('');
const heights = S.map(s => s.floor || 0), lo = Math.min(...heights), hi = Math.max(...heights);
function color(s) {
    if (s.damage) return '#be3228';
    if (s.type === 'door') return {red:'#c83c32', yellow:'#d2be32', blue:'#3c5ad2'}[s.lock] || '#e19632';
    if (s.type === 'lift') return '#3cbed2';
    if (s.type === 'floor' || s.type === 'ceiling') return '#a064d2';
    const v = 70 + 120 * (hi === lo ? .5 : ((s.floor || 0) - lo) / (hi - lo));
    return s.sky ? `rgb(${v * .76},${v * 1.05},${v * .84})` : `rgb(${v * .95},${v},${v * 1.05})`;
}
function describe(i) {
    const s = S[i];
    let t = `S${i}  floor ${s.floor}  ceiling ${s.ceil}`;
    if (s.type) t += `  ${s.lock ? s.lock + ' ' : ''}${s.remote ? 'remote ' : ''}${s.type}`;
    if (s.tag) t += `  T${s.tag}`;
    if (s.damage) t += `  damage ${s.damage}`;
    if (s.secret) t += '  secret';
    return t;
}
const isTele = e => /teleport|tolines/.test(e.kind) || e.action === 'teleport';
const isMonsters = e => e.kind.startsWith('monster');
const mid = e => [(e.a[0] + e.b[0]) / 2, (e.a[1] + e.b[1]) / 2];
const boxAround = (x, y, r) => [x - r, y - r, x + r, y + r];

/* the plan */
const gSec = el(map, 'g', {}), gTrig = el(map, 'g', {}), gThing = el(map, 'g', {}), gNum = el(map, 'g', {});
map.appendChild(layer);
S.forEach((s, i) => {
    el(gSec, 'path', {d:path(s), fill:color(s), 'fill-rule':'evenodd', class:'sec', 'data-go':'S' + i}, describe(i));
    const w = s.box[2] - s.box[0], h = s.box[3] - s.box[1];
    const size = Math.max(2, Math.min(22, w / 4, h / 1.6));
    el(gNum, 'text', {x:s.at[0], y:-s.at[1], 'font-size':size, class:'num'}).textContent = 'S' + i;
});
E.forEach((e, n) => el(gTrig, 'line', {x1:e.a[0], y1:-e.a[1], x2:e.b[0], y2:-e.b[1], stroke:COLORS[e.kind],
    class:'trig', 'data-go':'E' + n}, `${e.kind} T${e.tag} ${e.action || ''} (S${e.s})`));
T.forEach((t, n) => {
    if (t.type === 'teleportdest') { /* a diamond, not a dot */
        el(gThing, 'path', {d:`M${t.x} ${-t.y - 14}l14 14l-14 14l-14 -14Z`, fill:'#3ef', class:'thing', 'data-go':'O' + n},
           `teleport destination (S${t.s}${t.s === null || !S[t.s].tag ? '' : ' T' + S[t.s].tag})`);
        return;
    }
    const special = t.type === 'player' || t.type === 'exit' || t.type in CARDS;
    const fill = t.type === 'player' ? '#3cff5a' : t.type === 'exit' ? '#fff' : CARDS[t.type]
        || (MONSTERS.includes(t.type) ? '#eb3232' : '#999');
    const r = special ? 13 : MONSTERS.includes(t.type) ? 9 : 5;
    el(gThing, 'circle', {cx:t.x, cy:-t.y, r, fill, class:'thing', 'data-go':'O' + n}, `${t.type} (S${t.s})`);
    if (special) el(gNum, 'text', {x:t.x, y:-t.y - 22, 'font-size':20, class:'num'}).textContent =
        t.type === 'player' ? 'START' : t.type === 'exit' ? 'EXIT' : t.type.replace('card', ' card').toUpperCase();
});

/* moving about */
let view = [0, 0, 100, 100];
const apply = () => map.setAttribute('viewBox', view.join(' '));
function show(box, least) {
    const w = Math.max(box[2] - box[0], least), h = Math.max(box[3] - box[1], least);
    view = [(box[0] + box[2] - w) / 2, -(box[1] + box[3] + h) / 2, w, h];
    apply();
}
const all = S.reduce((a, s) => [Math.min(a[0], s.box[0]), Math.min(a[1], s.box[1]),
    Math.max(a[2], s.box[2]), Math.max(a[3], s.box[3])], [1e9, 1e9, -1e9, -1e9]);
function toMap(ev) {
    const p = new DOMPoint(ev.clientX, ev.clientY).matrixTransform(map.getScreenCTM().inverse());
    return [p.x, p.y];
}
map.addEventListener('wheel', ev => {
    ev.preventDefault();
    const [x, y] = toMap(ev), k = ev.deltaY > 0 ? 1.2 : 1 / 1.2;
    view = [x - (x - view[0]) * k, y - (y - view[1]) * k, view[2] * k, view[3] * k];
    apply();
}, {passive:false});
let drag = null, moved = false;
map.addEventListener('pointerdown', ev => { drag = [ev.clientX, ev.clientY]; moved = false; });
window.addEventListener('pointerup', () => { drag = null; });
window.addEventListener('pointermove', ev => {
    if (!drag) return;
    const dx = ev.clientX - drag[0], dy = ev.clientY - drag[1];
    if (!moved && Math.abs(dx) + Math.abs(dy) < 4) return;
    moved = true;
    const m = map.getScreenCTM();
    view[0] -= dx / m.a; view[1] -= dy / m.d;
    drag = [ev.clientX, ev.clientY];
    apply();
});

/* links */
const link = (go, text) => `<a data-go="${go}">${text}</a>`;
const sec = i => i === null ? '?' : link('S' + i, 'S' + i);
const tagged = tag => S.map((s, i) => [s, i]).filter(p => p[0].tag === tag).map(p => p[1]);
const list = a => a.map(sec).join(' ') || '-';
function mark(i, cls) { el(layer, 'path', {d:path(S[i]), class:cls}); }
function markEdge(e, cls) { el(layer, 'line', {x1:e.a[0], y1:-e.a[1], x2:e.b[0], y2:-e.b[1], class:cls}); }
function join(boxes) {
    return boxes.reduce((a, b) => [Math.min(a[0], b[0]), Math.min(a[1], b[1]), Math.max(a[2], b[2]), Math.max(a[3], b[3])]);
}
const edgeBox = e => boxAround((e.a[0] + e.b[0]) / 2, (e.a[1] + e.b[1]) / 2, 8);
const triggerLine = (e, n) => `${link('E' + n, e.kind)} T${e.tag} ${e.action || ''}${e.lock ? ' (' + e.lock + ' card)' : ''} in ${sec(e.s)}`;

/* Where a teleporter line sends: the destinations in a sector of its tag, or the other lines of it. */
function destinations(e) {
    if (e.kind === 'tolines')
        return E.filter(o => o !== e && o.tag === e.tag).map(mid);
    const d = T.filter(t => t.type === 'teleportdest' && t.s !== null && S[t.s].tag === e.tag);
    return d.length ? [[d[0].x, d[0].y]] : [];
}
/* Draws origin -> destination for these teleporter lines, one arrow to a pad; returns what it covers. */
function jumps(edges) {
    const pads = new Map();
    edges.filter(isTele).forEach(e => {
        const key = e.kind + ' ' + e.tag + ' ' + e.s;
        if (!pads.has(key)) pads.set(key, []);
        pads.get(key).push(e);
    });
    const boxes = [];
    pads.forEach(lines => {
        const e = lines[0], cls = isMonsters(e) ? ' monster' : '';
        const from = lines.map(mid).reduce((a, p) => [a[0] + p[0] / lines.length, a[1] + p[1] / lines.length], [0, 0]);
        destinations(e).forEach(to => {
            el(layer, 'line', {x1:from[0], y1:-from[1], x2:to[0], y2:-to[1], class:'jump' + cls});
            el(layer, 'circle', {cx:from[0], cy:-from[1], r:12, class:'end' + cls});
            el(layer, 'path', {d:`M${to[0]} ${-to[1] - 22}l22 22l-22 22l-22 -22Z`, class:'end' + cls});
            boxes.push(boxAround(from[0], from[1], 40), boxAround(to[0], to[1], 40));
        });
    });
    return boxes;
}
/* The teleporter lines that arrive in sector i. */
const arriving = i => S[i].tag && T.some(t => t.type === 'teleportdest' && t.s === i)
    ? E.filter(e => isTele(e) && e.kind !== 'tolines' && e.tag === S[i].tag) : [];

function go(name, stay) {
    layer.textContent = '';
    let box = null, text = '', least = 600, m;
    if ((m = /^S(\d+)$/i.exec(name)) && S[+m[1]]) {
        const i = +m[1], s = S[i];
        mark(i, 'mark');
        box = s.box;
        text = describe(i) + `\nat ${s.at[0]}, ${s.at[1]}\nnext to: ${list(s.near)}`;
        E.forEach((e, n) => { if (e.s === i) { markEdge(e, 'tied'); text += `\nhas ${triggerLine(e, n)} → ${list(tagged(e.tag))}`; } });
        if (s.tag) {
            E.forEach((e, n) => { if (e.tag === s.tag && !isTele(e)) { markEdge(e, 'tied'); text += `\nmoved by ${triggerLine(e, n)}`; } });
            E.forEach((e, n) => { if (e.tag === s.tag && isTele(e)) { markEdge(e, 'tied'); text += `\nreached by ${triggerLine(e, n)}`; } });
        }
        const here = T.filter(t => t.s === i).map(t => t.type);
        if (here.length) text += '\nholds: ' + here.join(', ');
        const hops = jumps(E.filter(e => e.s === i).concat(arriving(i)));
        if (hops.length) box = join([box].concat(hops));
    } else if ((m = /^T(\d+)$/i.exec(name))) {
        const tag = +m[1], ss = tagged(tag), es = E.filter(e => e.tag === tag);
        ss.forEach(i => mark(i, 'mark'));
        es.forEach(e => markEdge(e, 'tied'));
        const hops = jumps(es);
        if (ss.length || es.length) box = join(ss.map(i => S[i].box).concat(es.map(edgeBox), hops));
        text = `T${tag}\nmoves or receives: ${list(ss)}`;
        E.forEach((e, n) => { if (e.tag === tag) text += '\n' + triggerLine(e, n); });
    } else if ((m = /^E(\d+)$/i.exec(name)) && E[+m[1]]) {
        const e = E[+m[1]], ss = tagged(e.tag);
        markEdge(e, 'mark');
        ss.forEach(i => mark(i, 'tied'));
        const hops = jumps(E.filter(o => o.kind === e.kind && o.tag === e.tag && o.s === e.s));
        box = hops.length ? join([edgeBox(e)].concat(hops)) : edgeBox(e);
        text = `${triggerLine(e, +m[1])}\nat ${Math.round((e.a[0] + e.b[0]) / 2)}, ${Math.round((e.a[1] + e.b[1]) / 2)}\n`
             + `${isTele(e) ? 'sends to' : 'moves'} (${link('T' + e.tag, 'T' + e.tag)}): ${list(ss)}`;
    } else if ((m = /^O(\d+)$/i.exec(name)) && T[+m[1]]) {
        const t = T[+m[1]];
        el(layer, 'circle', {cx:t.x, cy:-t.y, r:24, class:'mark'});
        box = boxAround(t.x, t.y, 8);
        text = `${t.type} at ${t.x}, ${t.y} in ${sec(t.s)}` + (t.tag ? `  ${link('T' + t.tag, 'T' + t.tag)}` : '');
        if (t.type === 'teleportdest' && t.s !== null) {
            const from = arriving(t.s), hops = jumps(from);
            if (hops.length) box = join([box].concat(hops));
            E.forEach((e, n) => { if (from.includes(e) && from.findIndex(o => o.s === e.s && o.kind === e.kind) === from.indexOf(e))
                text += '\nreached from ' + triggerLine(e, n); });
        }
    } else if ((m = /^(-?\d+)[ ,]+(-?\d+)$/.exec(name))) {
        el(layer, 'circle', {cx:+m[1], cy:-m[2], r:24, class:'mark'});
        box = boxAround(+m[1], +m[2], 8);
        text = `point ${m[1]}, ${m[2]}`;
    } else {
        const what = name.toLowerCase().replace(/\s+/g, '');
        const kind = {start:'player', red:'redcard', yellow:'yellowcard', blue:'bluecard'}[what] || what;
        const found = T.map((t, n) => [t, n]).filter(p => p[0].type === kind);
        if (found.length === 1) return go('O' + found[0][1], stay);
        if (found.length) {
            found.forEach(p => el(layer, 'circle', {cx:p[0].x, cy:-p[0].y, r:24, class:'mark'}));
            box = join(found.map(p => boxAround(p[0].x, p[0].y, 8)));
            text = `${found.length} × ${kind}: ` + found.map((p, k) => link('O' + p[1], k + 1)).join(' ');
        } else text = 'nothing called "' + name + '"';
    }
    info.innerHTML = text;
    if (box) show(box, least);
    if (!stay) history.replaceState(null, '', '#' + name);
}

document.addEventListener('click', ev => {
    const target = ev.target.closest('[data-go]');
    if (target && !(moved && map.contains(target))) go(target.getAttribute('data-go'));
    moved = false;
});
const search = document.getElementById('search');
search.addEventListener('keydown', ev => { if (ev.key === 'Enter' && search.value.trim()) go(search.value.trim()); });

/* the lists */
function section(title, rows) {
    if (!rows.length) return '';
    return `<details ${/Start|Cards|Switches/.test(title) ? 'open="open"' : ''}><summary>${title} (${rows.length})</summary>`
        + rows.map(r => `<div>${r}</div>`).join('') + '</details>';
}
const things = pick => T.map((t, n) => [t, n]).filter(p => pick(p[0]));
const sectors = pick => S.map((s, i) => [s, i]).filter(p => pick(p[0]));
const kinds = k => E.map((e, n) => [e, n]).filter(p => k.includes(p[0].kind));
/* (a switch several edges wide is one row) */
const rowsOf = k => kinds(k).filter((p, n, a) => a.findIndex(q => q[0].kind === p[0].kind && q[0].tag === p[0].tag
    && q[0].s === p[0].s) === n).map(p => triggerLine(p[0], p[1]) + ' → ' + list(tagged(p[0].tag)));
document.getElementById('lists').innerHTML =
    section('Start and exit', things(t => t.type === 'player' || t.type === 'exit' || t.type === 'demon')
        .map(p => `${link('O' + p[1], p[0].type === 'player' ? 'start' : p[0].type)} in ${sec(p[0].s)}`)) +
    section('Cards', things(t => t.type in CARDS).map(p => `${link('O' + p[1], p[0].type)} in ${sec(p[0].s)}`)) +
    section('Switches and buttons', rowsOf(['switch', 'button', 'shoot'])) +
    section('Teleporters', rowsOf(['teleport', 'tolines']).concat(
        rowsOf(['switch', 'button', 'walk', 'rewalk']).filter(r => / teleport/.test(r)))) +
    section('Monster teleporters', rowsOf(['monsterteleport', 'monsterteleport_once'])) +
    section('Walk-over lines', rowsOf(['walk', 'rewalk'])) +
    section('Locked doors', sectors(s => s.lock).map(p => `${sec(p[1])} ${p[0].lock}`)) +
    section('Lifts', sectors(s => s.type === 'lift').map(p => sec(p[1]) + (p[0].tag ? ' T' + p[0].tag : ''))) +
    section('Doors and moving floors', sectors(s => s.type && s.type !== 'lift').map(p => `${sec(p[1])} ${p[0].type}${p[0].tag ? ' T' + p[0].tag : ''}`)) +
    section('Secrets', sectors(s => s.secret).map(p => sec(p[1]))) +
    section('Hazard floors', sectors(s => s.damage).map(p => `${sec(p[1])} damage ${p[0].damage}`));

document.getElementById('fit').addEventListener('click', () => { layer.textContent = ''; info.textContent = ''; show(all, 0); });
window.addEventListener('hashchange', () => go(decodeURIComponent(location.hash.slice(1)), true));
/* the plan takes what the panel leaves */
const size = () => map.setAttribute('width', Math.max(100, document.documentElement.clientWidth - 340));
window.addEventListener('resize', size);
size();
show(all, 0);
if (location.hash.length > 1) go(decodeURIComponent(location.hash.slice(1)), true);
"""


def render(path, out):
    src = json.loads(Path(path).read_text(encoding="utf-8"))
    data = level_data(src)
    title = f"{Path(path).stem}: {data['name']}".replace("&", "&amp;").replace("<", "&lt;")
    blob = json.dumps(data, separators=(",", ":")).replace("]]>", "]]]]><![CDATA[>")
    svg = f"""<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" width="100%" height="100%">
<title>{title}</title>
<style>{STYLE}</style>
<svg id="map" x="340" y="0" width="100%" height="100%" preserveAspectRatio="xMidYMid meet"><g id="over"/></svg>
<foreignObject x="0" y="0" width="340" height="100%">
<div xmlns="http://www.w3.org/1999/xhtml" id="panel">
<h1>{title}</h1>
<input id="search" placeholder="S212, T17, exit, red, turkey, 192 288"/>
<div><a id="fit">whole map</a></div>
<div id="info"></div>
<div id="lists"></div>
</div>
</foreignObject>
<script><![CDATA[
const D = {blob};
{SCRIPT}]]></script>
</svg>
"""
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(svg, encoding="utf-8")
