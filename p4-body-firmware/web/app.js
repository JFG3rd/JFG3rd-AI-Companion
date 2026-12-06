/* Shared front-end for every device-console page: theme toggle, navigation,
 * browser-clock push, board name.
 *
 * Copied from SpectraLab-P4 (Apache-2.0, commit 9cf6571); navigation cut down
 * to the body's two pages.
 *
 * Served from flash as a C array (see tools/gen_web_assets.py), so keep it
 * small and dependency-free — there is no bundler and no CDN reachable from
 * the device's own access point.
 */

/* ── dark / light toggle ─────────────────────────────────────────── */

/* Colours: Auto (follows the system), Light or Dark. The button cycles through them; the choice is
   remembered in this browser ("theme"; an older "light" or "dark" still counts). */
var THEMES = ["auto", "light", "dark"];
var THEME_LABELS = { auto: "\u25D0 Auto", light: "\u2600\uFE0F Light", dark: "\uD83C\uDF19 Dark" };

function themeChoice() {
    var t = null;
    try { t = localStorage.getItem("theme"); } catch (e) {}
    return THEMES.indexOf(t) >= 0 ? t : "auto";
}

function applyTheme() {
    var choice = themeChoice();
    var dark = choice === "dark" || (choice === "auto" && window.matchMedia &&
               window.matchMedia("(prefers-color-scheme: dark)").matches);
    document.body.classList.toggle("dark-mode", dark);
    document.documentElement.style.colorScheme = dark ? "dark" : "light";
    var b = document.getElementById("themeToggle");
    if (b) { b.textContent = THEME_LABELS[choice]; b.title = "Colours: " + choice + " (tap to change)"; }
}

function toggleTheme() {
    var next = THEMES[(THEMES.indexOf(themeChoice()) + 1) % THEMES.length];
    try { localStorage.setItem("theme", next); } catch (e) {}
    applyTheme();
}

document.addEventListener("DOMContentLoaded", applyTheme);
if (window.matchMedia) {  // Auto follows the system as it changes
    var themeQuery = window.matchMedia("(prefers-color-scheme: dark)");
    if (themeQuery.addEventListener) themeQuery.addEventListener("change", applyTheme);
}

/* ── the login (M1.4) ────────────────────────────────────────────── */

/* Any answer "log in first" (the login ended, or Log out everywhere): to the login page, back here after. */
(function () {
    var plain = window.fetch.bind(window);
    window.fetch = function (url, opts) {
        return plain(url, opts).then(function (r) {
            if (r.status === 401 && String(url).indexOf("/api/camera") < 0 && String(url).indexOf("/api/ota") < 0) {
                location.assign("/login?next=" + encodeURIComponent(location.pathname));
            }
            return r;
        });
    };
})();

/* ── navigation ──────────────────────────────────────────────────── */

var SL_NAV = [
    { href: "/",                 label: "Body" },
    { href: "/wifi-setup.html",  label: "Network" }
];

/* The rest of the robot, from /api/status: the head (it subscribes to our radar
 * frames, so we know its address) and the Pi's control panel. */
var SL_ROBOT = [];

/* Rendered into <nav id="slNav"> on every page. The active entry is matched on
 * the path alone, so a query string or a trailing index.html still highlights. */
function renderNav() {
    var host = document.getElementById("slNav");
    if (!host) return;
    var here = window.location.pathname;
    if (here === "/index.html") here = "/";
    host.innerHTML = "";
    SL_NAV.concat(SL_ROBOT).forEach(function (item) {
        var a = document.createElement("a");
        a.href = item.href;
        a.textContent = item.label + (item.ext ? " \u2197" : "");
        a.className = "sl-nav-link" + (item.href === here ? " active" : "");
        host.appendChild(a);
    });
}
document.addEventListener("DOMContentLoaded", renderNav);

function robotLinks(s) {
    var links = [];
    if (s.auth === "shared") {
        // Paired: through /sso/go, so the login comes along (one login for all three pages).
        links.push({ href: "/sso/go?to=head", label: "Head", ext: true });
        links.push({ href: "/sso/go?to=panel", label: "Control panel", ext: true });
    } else {
        if (s.radar && s.radar.head_ip) links.push({ href: "http://" + s.radar.head_ip + "/", label: "Head", ext: true });
        if (s.pi_host) links.push({ href: "http://" + s.pi_host + ":" + (8080) + "/", label: "Control panel", ext: true });
    }
    links.push({ href: "/logout", label: "Log out" });
    if (JSON.stringify(links) !== JSON.stringify(SL_ROBOT)) {
        SL_ROBOT = links;
        renderNav();
    }
}

/* ── clock ───────────────────────────────────────────────────────── */

/* Tell the device what time it is. The board has no RTC and may have no route
 * to an NTP server — in access-point mode it certainly does not. The firmware
 * ignores this once SNTP has supplied a clock, so a skewed browser cannot
 * degrade a good sync. Runs on every page precisely because you cannot predict
 * which one someone opens first. */
function postBrowserClock() {
    fetch("/api/time", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ epoch: Math.floor(Date.now() / 1000) })
    }).catch(function () { /* offline or busy: not worth reporting */ });
}
document.addEventListener("DOMContentLoaded", postBrowserClock);

/* ── helpers shared by the pages ─────────────────────────────────── */

/* Status line writer. Every page used to re-implement this against its own
 * element id; pass the id instead. */
function slStatus(id, msg, kind) {
    var el = document.getElementById(id);
    if (!el) return;
    el.textContent = msg;
    el.className = "flash-stats" + (kind ? " " + kind : "");
}

/* Fetch /api/status once and hand it to a callback. */
function slFetchStatus(cb) {
    fetch("/api/status").then(function (r) { return r.json(); })
        .then(cb).catch(function () {});
}

/* Put the device name (e.g. "StackChan Body 1A2B") in the page title and any
 * [data-board] element, so two bodies on one LAN can be told apart. */
document.addEventListener("DOMContentLoaded", function () {
    slFetchStatus(function (s) {
        robotLinks(s);
        if (!s.board) return;
        document.querySelectorAll("[data-board]").forEach(function (el) {
            el.textContent = s.board;
        });
        document.title = document.title.replace(/StackChan Body/, s.board);
    });
});
