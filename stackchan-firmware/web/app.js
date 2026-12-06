/* The head's shared front-end for its pages other than the main one (today:
 * the Wi-Fi page from shared/web/): theme toggle, navigation, board name.
 * The body serves its own /app.js with the same functions; the shared Wi-Fi
 * page only relies on toggleTheme(), <nav id="slNav"> and [data-board].
 * Baked into the firmware by tools/gen_web_assets.py. */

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

/* Navigation: this head's pages, then the body's console and the Pi's control
 * panel from /api/status (links), as on the head's main page. */
function renderNav(s) {
    var host = document.getElementById("slNav");
    if (!host) return;
    var here = window.location.pathname === "/index.html" ? "/" : window.location.pathname;
    var items = [{ href: "/", label: "Head" }, { href: "/wifi-setup.html", label: "Network" }];
    if (s && s.links && s.links.body) items.push({ href: s.links.body, label: "Body", ext: true });
    if (s && s.links && s.links.panel) items.push({ href: s.links.panel, label: "Control panel", ext: true });
    host.innerHTML = "";
    items.forEach(function (it) {
        var a = document.createElement("a");
        a.href = it.href;
        a.textContent = it.label + (it.ext ? " ↗" : "");
        a.className = "sl-nav-link" + (it.href === here ? " active" : "");
        host.appendChild(a);
    });
}

/* M1.4: "log in first": to the login page, back here after. */
(function () {
    var plain = window.fetch.bind(window);
    window.fetch = function (url, opts) {
        return plain(url, opts).then(function (r) {
            if (r.status === 401) location.assign("/login?next=" + encodeURIComponent(location.pathname));
            return r;
        });
    };
})();

document.addEventListener("DOMContentLoaded", function () {
    renderNav(null);
    fetch("/api/status").then(function (r) { return r.json(); }).then(function (s) {
        renderNav(s);
        if (!s.board) return;
        document.querySelectorAll("[data-board]").forEach(function (el) { el.textContent = s.board; });
        document.title = document.title.replace(/StackChan/, s.board);
    }).catch(function () {});
});
