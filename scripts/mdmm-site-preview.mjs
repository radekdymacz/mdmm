#!/usr/bin/env node
// The site on this computer only (127.0.0.1), as the host serves it: site/public with its _headers, _redirects and 404 page.
//   node scripts/mdmm-site-preview.mjs                 the editors with our own sounds (site/public/play/app/, as published)
//   node scripts/mdmm-site-preview.mjs --pages DIR     the editors from DIR instead, for example a pair with the original
//                                                      demo songs. They are read where they are, never copied into the site
//   --port N   default 8794
//   --lan      also https on this computer's address in the home network, port N+1, to look at it on a phone or tablet.
//              https because browsers give a page sound (AudioWorklet) only there or on localhost. The certificate is our
//              own, kept in ~/.cache/mdmm-site-preview/, so the browser warns once. Everyone in that network can open it
import { execFileSync } from "node:child_process";
import crypto from "node:crypto";
import fs from "node:fs";
import http from "node:http";
import https from "node:https";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { APP, ASSETS, PAGES, hasOriginal } from "./mdmm-site-play.mjs";

const PUBLIC = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../site/public");
let pages = "", port = 8794, lan = false;
for (const a = process.argv.slice(2); a.length;) {
	const x = a.shift();
	if (x === "--pages" && a.length) pages = path.resolve(a.shift());
	else if (x === "--port" && a.length) port = +a.shift();
	else if (x === "--lan") lan = true;
	else { console.error("usage: node scripts/mdmm-site-preview.mjs [--pages DIR] [--port N] [--lan]"); process.exit(2); }
}
const editor = id => (pages ? [PAGES[id], ASSETS[id]].map(f => path.join(pages, f)) : []).concat(path.join(APP, id + ".html")).find((f, i, a) => i === a.length - 1 || fs.existsSync(f));
for (const id of Object.keys(PAGES)) if (!fs.existsSync(editor(id))) {
	console.error(`${editor(id)} is missing${pages ? "" : ": node scripts/mdmm-site-play.mjs put DIR"}`);
	process.exit(1);
}

const TYPES = { html: "text/html; charset=utf-8", css: "text/css; charset=utf-8", js: "text/javascript; charset=utf-8", json: "application/json", xml: "application/xml",
	txt: "text/plain; charset=utf-8", svg: "image/svg+xml", png: "image/png", jpg: "image/jpeg", webp: "image/webp", avif: "image/avif", pdf: "application/pdf" };
const lines = f => fs.readFileSync(path.join(PUBLIC, f), "utf8").split("\n").filter(l => l.trim() && !l.startsWith("#"));

/* _headers: every rule that matches adds its headers, "! Name" takes one away again */
function headersFor(url) {
	const out = {};
	let on = false;
	for (const l of lines("_headers")) {
		if (!/^\s/.test(l)) { const r = l.trim(); on = r.endsWith("*") ? url.startsWith(r.slice(0, -1)) : r === url; continue; }
		if (!on) continue;
		const off = l.trim().match(/^! *(.+)$/);
		if (off) { delete out[off[1].toLowerCase()]; continue; }
		const at = l.indexOf(":"), name = l.slice(0, at).trim().toLowerCase(), value = l.slice(at + 1).trim();
		out[name] = out[name] ? out[name] + ", " + value : value;
	}
	return out;
}

/* the address -> a file, or a redirect (html_handling "auto-trailing-slash") */
function find(url) {
	const own = Object.keys(PAGES).find(id => url === "/play/app/" + id);
	if (own) return { file: editor(own), type: "html" };
	const file = path.join(PUBLIC, url), is = f => fs.existsSync(f) && fs.statSync(f).isFile();
	if (!file.startsWith(PUBLIC + path.sep) || /^\/_(headers|redirects)$/.test(url) || (url.startsWith("/play/app/") && url !== "/play/app/phone-sw.js")) return null;
	if (url.endsWith("/")) return is(path.join(file, "index.html")) ? { file: path.join(file, "index.html"), type: "html" } : null;
	if (is(file) && !file.endsWith(".html")) return { file, type: path.extname(file).slice(1) };
	if (is(path.join(file, "index.html"))) return { to: url + "/" };
	return is(file + ".html") ? { file: file + ".html", type: "html" } : null;
}

const serve = (req, res) => {
	let url, query = "";
	try { const u = new URL(req.url, "http://x"); url = decodeURIComponent(u.pathname); query = u.search; } catch { res.writeHead(400).end(); return; }
	const rule = lines("_redirects").map(l => l.trim().split(/\s+/)).find(r => r[0] === url);
	if (rule) { res.writeHead(+rule[2] || 302, { location: rule[1] }).end(); return; }
	const hit = find(url);
	if (hit?.to) { res.writeHead(307, { location: hit.to + query }).end(); return; }
	const file = hit ? hit.file : path.join(PUBLIC, "404.html"), body = fs.readFileSync(file);
	const etag = `"${crypto.createHash("sha1").update(body).digest("hex")}"`;
	const head = { "cache-control": "public, max-age=0, must-revalidate", "content-type": TYPES[hit ? hit.type : "html"] || "application/octet-stream", ...headersFor(url), etag };
	if (/^\/(shots|assets|design)\//.test(url) || url === "/config.js") head["cache-control"] = "no-cache";	/* a page being worked on */
	if (hit && req.headers["if-none-match"] === etag) { res.writeHead(304, head).end(); return; }
	res.writeHead(hit ? 200 : 404, { ...head, "content-length": body.length }).end(req.method === "HEAD" ? undefined : body);
};
const failed = e => { console.error(e.message); process.exit(1); };
http.createServer(serve).listen(port, "127.0.0.1", () => {
	const original = Object.keys(PAGES).some(id => hasOriginal(fs.readFileSync(editor(id))));
	console.log(`http://127.0.0.1:${port}/  editors: ${pages || APP}${original ? "  (with the original machines' data: never publish)" : "  (our own sounds)"}`);
}).on("error", failed);

/* a certificate for one address, made once and used again until it is nearly over */
function certificate(ip) {
	const dir = path.join(os.homedir(), ".cache/mdmm-site-preview"), key = path.join(dir, ip + ".key"), cert = path.join(dir, ip + ".crt");
	const good = () => fs.existsSync(key) && fs.existsSync(cert) && new Date(new crypto.X509Certificate(fs.readFileSync(cert)).validTo) - Date.now() > 864e5;
	if (!good()) {
		fs.mkdirSync(dir, { recursive: true, mode: 0o700 });
		execFileSync("openssl", ["req", "-x509", "-newkey", "rsa:2048", "-nodes", "-sha256", "-days", "90", "-subj", "/CN=MDMM site preview",
			"-addext", `subjectAltName=IP:${ip}`, "-addext", "extendedKeyUsage=serverAuth", "-keyout", key, "-out", cert], { stdio: "ignore" });
		fs.chmodSync(key, 0o600);
	}
	return { key: fs.readFileSync(key), cert: fs.readFileSync(cert) };
}
if (lan) {
	const nets = os.networkInterfaces(), ip = ["en0", "en1", ...Object.keys(nets)].flatMap(n => nets[n] || [])
		.find(a => a.family === "IPv4" && !a.internal && /^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.)/.test(a.address))?.address;
	if (!ip) failed(new Error("--lan: this computer has no address in a home network"));
	https.createServer(certificate(ip), serve).listen(port + 1, ip, () => console.log(`https://${ip}:${port + 1}/  for a phone or tablet in the same network`)).on("error", failed);
}
