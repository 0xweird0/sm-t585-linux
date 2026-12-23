// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
(function (root) {
"use strict";

function makePalette(samples, colours = 256) {
	const n = new Float64Array(32768), sum = [0, 1, 2].map(() => new Float64Array(32768));
	for (const d of samples)
		for (let i = 0; i < d.length; i += 4) {
			const k = d[i] >> 3 << 10 | d[i + 1] >> 3 << 5 | d[i + 2] >> 3;
			n[k]++; sum[0][k] += d[i]; sum[1][k] += d[i + 1]; sum[2][k] += d[i + 2];
		}
	const pts = [];
	for (let k = 0; k < 32768; k++)
		if (n[k]) pts.push({ c: [sum[0][k] / n[k], sum[1][k] / n[k], sum[2][k] / n[k]], w: Math.sqrt(n[k]) });

	const measure = list => {
		let best = 0, axis = 0;
		for (let a = 0; a < 3; a++) {
			let w = 0, s = 0, q = 0;
			for (const p of list) { w += p.w; s += p.w * p.c[a]; q += p.w * p.c[a] * p.c[a]; }
			const v = q - s * s / w;
			if (v > best) { best = v; axis = a; }
		}
		return { list, best: list.length > 1 ? best : 0, axis };
	};
	const boxes = [measure(pts)];
	while (boxes.length < colours - 1) {
		let b = 0;
		boxes.forEach((x, i) => { if (x.best > boxes[b].best) b = i; });
		if (boxes[b].best <= 0) break;
		const { list, axis } = boxes[b];
		list.sort((x, y) => x.c[axis] - y.c[axis]);
		const half = list.reduce((s, p) => s + p.w, 0) / 2;
		let cut = 0, acc = 0;
		while (cut < list.length - 1 && acc < half) acc += list[cut++].w;
		boxes[b] = measure(list.slice(0, cut));
		boxes.push(measure(list.slice(cut)));
	}
	let pal = boxes.filter(b => b.list.length).map(b => mean(b.list));
	for (let round = 0; round < 3; round++) {
		const group = pal.map(() => []);
		for (const p of pts) group[nearest(pal, p.c[0], p.c[1], p.c[2])].push(p);
		pal = pal.map((c, i) => group[i].length ? mean(group[i]) : c);
	}
	pal = [[0, 0, 0]].concat(pal.map(c => c.map(Math.round)));
	while (pal.length < 256) pal.push([0, 0, 0]);
	return pal;
}

function mean(list) {
	const s = [0, 0, 0];
	let w = 0;
	for (const p of list) { w += p.w; for (let a = 0; a < 3; a++) s[a] += p.w * p.c[a]; }
	return s.map(v => v / w);
}

function nearest(pal, r, g, b) {
	let best = 0, dist = 1e9;
	for (let i = 0; i < pal.length; i++) {
		const x = pal[i][0] - r, y = pal[i][1] - g, z = pal[i][2] - b, d = x * x + y * y + z * z;
		if (d < dist) { dist = d; best = i; }
	}
	return best;
}

const BAYER = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5].map(v => (v - 7.5) / 16);
function mapper(pal, w, hold = 0, dither = 0) {
	const seen = new Int16Array(262144).fill(-1), limit = hold * hold;
	const clamp = v => v < 0 ? 0 : v > 255 ? 255 : v;
	let old = null;
	return (rgba, first) => {
		const out = new Uint8Array(rgba.length / 4), keep = limit && !first && old;
		for (let i = 0, p = 0; i < out.length; i++, p += 4) {
			let r = rgba[p], g = rgba[p + 1], b = rgba[p + 2];
			if (keep) {
				const c = pal[old[i]], x = c[0] - r, y = c[1] - g, z = c[2] - b;
				if (x * x + y * y + z * z <= limit) { out[i] = old[i]; continue; }
			}
			if (dither && r + g + b > 12) {
				const d = BAYER[(i / w & 3) << 2 | i % w & 3] * dither;
				r = clamp(r + d); g = clamp(g + d); b = clamp(b + d);
			}
			const k = r >> 2 << 12 | g >> 2 << 6 | b >> 2;
			if (seen[k] < 0)
				seen[k] = nearest(pal, (k >> 12) * 255 / 63, (k >> 6 & 63) * 255 / 63, (k & 63) * 255 / 63);
			out[i] = seen[k];
		}
		old = out;
		return out;
	};
}

function encoder(pal, w, hold, dither) {
	const map = mapper(pal, w, hold, dither);
	let old = null;
	return (rgba, first) => {
		const now = map(rgba, first);
		let d = now;
		if (!first) { d = new Uint8Array(now.length); for (let i = 0; i < d.length; i++) d[i] = now[i] ^ old[i]; }
		old = now;
		return lz4(d);
	};
}

function lz4(src) {
	const n = src.length, out = new Uint8Array(n + Math.ceil(n / 255) + 16);
	const head = new Int32Array(65536).fill(-1), prev = new Int32Array(n), TRIES = 24;
	const hash = i => Math.imul(src[i] | src[i + 1] << 8 | src[i + 2] << 16 | src[i + 3] << 24, 2654435761) >>> 16;
	const add = i => { const h = hash(i); prev[i] = head[h]; head[h] = i; };
	let o = 0, lit = 0, i = 0;
	const extra = v => { for (v -= 15; v >= 255; v -= 255) out[o++] = 255; out[o++] = v; };
	const literals = (end, low) => {
		const c = end - lit;
		out[o++] = Math.min(c, 15) << 4 | low;
		if (c >= 15) extra(c);
		out.set(src.subarray(lit, end), o);
		o += c;
	};
	const lastStart = n - 12, lastMatch = n - 5;

	while (i < lastStart) {
		let len = 0, off = 0;
		for (let c = head[hash(i)], t = TRIES; c >= 0 && i - c < 65536 && t; c = prev[c], t--) {
			if (src[c + len] !== src[i + len]) continue;
			let k = 0;
			while (i + k < lastMatch && src[c + k] === src[i + k]) k++;
			if (k > len) { len = k; off = i - c; }
			if (len > 512) break;
		}
		add(i);
		if (len < 4) { i++; continue; }
		literals(i, Math.min(len - 4, 15));
		out[o++] = off & 255; out[o++] = off >> 8;
		if (len - 4 >= 15) extra(len - 4);
		const step = len > 512 ? 64 : 1;
		for (let k = i + step; k < i + len && k < lastStart; k += step) add(k);
		i += len;
		lit = i;
	}
	literals(n, 0);
	return out.slice(0, o);
}

function pack(a) {
	const { w, h, fps, loop, stages, blobs, pal, glyphs } = a;
	if (blobs.length !== stages.length * loop) throw Error("wrong number of frames");
	const glyphLen = glyphs.reduce((s, g) => s + g.data.length, 0);
	let at = 64 + 1024 + stages.length * 12 + 4 + 44 + glyphLen;
	at += -at & 3;
	const table = at, data = table + (blobs.length + 1) * 4;
	const total = blobs.reduce((s, b) => s + b.length, data);
	const out = new Uint8Array(total), v = new DataView(out.buffer);

	out.set(new TextEncoder().encode("GTXCHG1"), 0);
	out.set(new TextEncoder().encode(a.name).slice(0, 23), 8);
	[w, h, Math.max(1, Math.floor(1200 / w)), fps, stages.length, loop, a.color,
	 (a.left ? 1 : 0) | (a.percent ? 2 : 0) | (a.effect || 0) << 8 | (a.breathe ? 65536 : 0) | (a.touch ? 131072 : 0) | (a.speed ? 262144 : 0)].forEach((x, i) => v.setUint32(32 + i * 4, x, true));
	pal.forEach((c, i) => v.setUint32(64 + i * 4, c[0] << 16 | c[1] << 8 | c[2], true));
	let p = 1088;
	for (const s of stages)
		for (const x of [s.pct, s.x, s.y]) { v.setInt32(p, Math.round(x), true); p += 4; }
	v.setUint32(p, glyphs[0].h, true); p += 4;
	for (const g of glyphs) { v.setUint32(p, g.w, true); p += 4; }
	for (const g of glyphs) { out.set(g.data, p); p += g.data.length; }
	let pos = data;
	blobs.forEach((b, i) => { v.setUint32(table + i * 4, pos, true); out.set(b, pos); pos += b.length; });
	v.setUint32(table + blobs.length * 4, pos, true);
	return out;
}

root.Anim = { makePalette, mapper, encoder, lz4, pack };
if (typeof module !== "undefined") module.exports = root.Anim;
})(globalThis);
