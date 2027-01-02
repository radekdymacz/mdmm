"use strict";
/* What a MIDI port's messages do in the browser version: which track plays, one note once, the pedal, the counts.
   No browser and no desk in here, so scripts/mdmm-web-midi-test.mjs runs it alone.
     out = { machine(bytes)         a message for the machine as it came, by its channel
             track(status, a, b, t) one for a track itself, whatever its channel (the page's `midi` command)
             selected()             the synth track the page has chosen; null: every message goes by its channel
             now() }                milliseconds
   take(bytes, port) → { on, changed }: a key went down as { ch, note, vel }, and whether the keys held are others now. */
class MdmmMidiIn {
	static ECHO_MS = 40;		/* the same key again from another port within this time is the same key (a controller's second port, a DAW's output) */
	static CLOCK_MS = 1000;	/* a port's clock counts as gone after this time: another port's is taken then */

	constructor(out) {
		this.out = out;
		this.keys = new Map();		/* the keys down: number → { ch, note, port, t } (t: the track they play, null: by channel) */
		this.ringing = new Map();	/* keys let go while the pedal is down */
		this.recent = new Map();	/* when each key last went down, and from which port */
		this.pedal = null;		/* the port that holds the pedal of the selected track's mode down */
		this.pedals = new Map();	/* the channels on which the machine itself holds a pedal down → the port */
		this.clock = { port: null, at: -Infinity };
		this.counts = { inHost: { total: 0, types: {} }, outHost: { total: 0, types: {} } };
		this.last = "";
	}

	static type(status) {
		if (status >= 0xfa && status <= 0xfc) return "transport";
		if (status === 0xf8) return "clock";
		if (status >= 0xf0) return "sysex";
		return { 0x80: "note", 0x90: "note", 0xb0: "cc", 0xc0: "pc" }[status & 0xf0] || "other";
	}
	count(where, status) {
		const c = this.counts[where], k = MdmmMidiIn.type(status);
		c.total++; c.types[k] = (c.types[k] || 0) + 1;
	}

	get held() { return [...this.keys.values()].map(({ ch, note, t }) => t == null ? { ch, note } : { ch, note, t }); }

	take(d, port) {
		const nothing = { on: null, changed: false };
		if (!d.length || d[0] < 0x80 || d[0] === 0xf0 || d[0] === 0xfe) return nothing;
		this.count("inHost", d[0]);
		if (d[0] >= 0xf0) { if (this.leads(port)) this.out.machine(d); return nothing; }
		const kind = d[0] & 0xf0, ch = d[0] & 15, t = this.out.selected();
		if (kind === 0x90 && d[2] > 0) return this.down({ ch, note: d[1], vel: d[2], port, t });
		if (kind === 0x90 || kind === 0x80) return { on: null, changed: this.up(ch, d[1], port) };
		if (kind === 0xb0 && d[1] === 64) this.foot(d, ch, t, port);
		else if (t == null) this.out.machine(d);
		else if (kind === 0xb0 && (d[1] === 120 || d[1] === 123)) return { on: null, changed: this.release() };
		/* the bend and the wheel are the track's joystick; a controller's other knobs would turn whatever has their number */
		else if (kind === 0xe0 || (kind === 0xb0 && d[1] === 1)) this.out.track(kind, d[1], d[2], t);
		return nothing;
	}

	/* one clock at a time: two ports that send the same would run the machine at twice the tempo */
	leads(port) {
		const now = this.out.now(), c = this.clock;
		if (c.port !== port && now - c.at < MdmmMidiIn.CLOCK_MS) return false;
		this.clock = { port, at: now };
		return true;
	}

	/* by channel a key is its channel's; for the selected track the channel says nothing */
	number(ch, note, t) { return t == null ? 128 * ch + note : note - 128; }

	down({ ch, note, vel, port, t }) {
		const n = this.number(ch, note, t), now = this.out.now(), before = this.recent.get(n);
		const same = this.keys.get(n);
		if (same ? same.port !== port : before && before.port !== port && now - before.at < MdmmMidiIn.ECHO_MS) return { on: null, changed: false };
		this.recent.set(n, { port, at: now });
		if (t == null) this.out.machine([0x90 | ch, note, vel]);
		else {
			for (const old of [same, this.ringing.get(n)]) if (old) this.out.track(0x80, note, 0, old.t);
			this.ringing.delete(n);
			this.out.track(0x90, note, vel, t);
		}
		this.keys.set(n, { ch, note, port, t });
		return { on: { ch, note, vel }, changed: true };
	}

	/* a key ends where it began, whatever is selected by then */
	up(ch, note, port) {
		for (const t of [0, null]) {
			const n = this.number(ch, note, t), key = this.keys.get(n);
			if (!key || key.port !== port) continue;
			this.keys.delete(n);
			if (key.t == null) this.out.machine([0x80 | ch, note, 0]);
			else if (this.pedal !== null) this.ringing.set(n, key);
			else this.out.track(0x80, note, 0, key.t);
			return true;
		}
		return false;
	}

	/* the pedal comes up wherever it went down, whatever mode the keyboard is in by then */
	foot(d, ch, t, port) {
		const on = d[2] >= 64;
		if (t == null || (!on && this.pedals.has(ch))) {
			this.out.machine(d);
			on ? this.pedals.set(ch, port) : this.pedals.delete(ch);
		}
		if (t != null || (!on && this.pedal !== null)) this.sustain(on ? port : null);
	}

	sustain(port) {
		this.pedal = port;
		if (port !== null) return;
		for (const key of this.ringing.values()) this.out.track(0x80, key.note, 0, key.t);
		this.ringing.clear();
	}

	/* every key up: all notes off, or a port that went away with keys down (port given: only its own) */
	release(port) {
		const mine = [...this.keys.values()].filter(k => port === undefined || k.port === port);
		if (port === undefined || port === this.pedal) this.sustain(null);
		for (const [ch, by] of this.pedals) if (port === undefined || by === port) { this.out.machine([0xb0 | ch, 64, 0]); this.pedals.delete(ch); }
		for (const [n, k] of this.ringing) if (k.port === port) { this.out.track(0x80, k.note, 0, k.t); this.ringing.delete(n); }
		for (const k of mine) this.up(k.ch, k.note, k.port);
		return mine.length > 0;
	}
}
/* What goes out to a MIDI port: the notes sounding there end when another port is chosen, the port is turned off or the page
   goes (otherwise they sound on for ever at the other end).
   send(bytes) → whether the port took them; to(port): the port from now on, null for none; quiet(): every note off */
class MdmmMidiOut {
	constructor() { this.port = null; this.on = new Map(); }
	send(bytes) {
		if (!this.port) return false;
		try { this.port.send(bytes); } catch (_) { return false; /* it went away */ }
		const kind = bytes[0] & 0xf0, key = (bytes[0] & 15) * 128 + bytes[1];
		if (kind === 0x90 && bytes[2] > 0) this.on.set(key, (this.on.get(key) || 0) + 1);
		else if (kind === 0x80 || kind === 0x90) { const n = this.on.get(key) || 0; n > 1 ? this.on.set(key, n - 1) : this.on.delete(key); }
		return true;
	}
	quiet() {
		for (const [key, n] of this.on) for (let i = 0; i < n; i++) try { this.port.send([0x80 | key >> 7, key & 127, 0]); } catch (_) { /* it went away */ }
		this.on.clear();
	}
	to(port) { if (port === this.port) return; this.quiet(); this.port = port; }
}
if (typeof module !== "undefined") module.exports = { MdmmMidiIn, MdmmMidiOut };
