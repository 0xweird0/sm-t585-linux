// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 0xweird0
 * https://github.com/0xweird0/sm-t585-linux
 */
importScripts("anim.js");
let enc;
onmessage = e => {
	const m = e.data;
	if (m.setup) { m.setup.pal && (enc = Anim.encoder(m.setup.pal, m.setup.w, m.setup.hold, m.setup.dither)); return; }
	const blob = enc(new Uint8ClampedArray(m.rgba), m.first);
	postMessage({ id: m.id, blob }, [blob.buffer]);
};
