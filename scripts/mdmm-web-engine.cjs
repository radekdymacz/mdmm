// The browser page tests in Firefox or WebKit (the nearest thing to Safari) in place of Chromium. They ask Playwright for
// "chromium"; this stands in for the module and starts the other engine, without what only Chromium knows (its switches,
// permissions by name):
//   MDMM_ENGINE=webkit MDMM_PLAYWRIGHT=$PWD/scripts/mdmm-web-engine.cjs MDMM_PLAYWRIGHT_REAL=<playwright> node scripts/mdmm-web-kept-test.cjs
// A test that drives Chromium's own protocol (touch by CDP) stops there and says so.
const real = require(process.env.MDMM_PLAYWRIGHT_REAL || "playwright"), name = process.env.MDMM_ENGINE || "chromium";
const engine = real[name], known = { firefox: [], webkit: ["clipboard-read"], chromium: null }[name];
const only = o => { if (!o || !known) return o; const { permissions, ...rest } = o, p = (permissions || []).filter(x => known.includes(x)); if (name === "firefox") delete rest.isMobile; return p.length ? { ...rest, permissions: p } : rest; };
const launch = async o => {
	if (name === "chromium") return engine.launch(o);
	const { args, executablePath, ...rest } = o || {};
	const b = await engine.launch({ ...rest, ...(name === "firefox" ? { firefoxUserPrefs: { "media.autoplay.default": 0, "media.autoplay.blocking_policy": 0, "media.navigator.streams.fake": true, "media.navigator.permission.disabled": true } } : {}) });
	const ctx = b.newContext.bind(b), page = b.newPage.bind(b);
	b.newContext = x => ctx(only(x)); b.newPage = x => page(only(x));
	return b;
};
module.exports = { ...real, chromium: { launch, name: () => name } };
