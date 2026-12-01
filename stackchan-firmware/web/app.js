/* The head's shared front-end for its pages other than the main one (today:
 * the Wi-Fi page from shared/web/): theme toggle, navigation, board name.
 * The body serves its own /app.js with the same functions; the shared Wi-Fi
 * page only relies on toggleTheme(), <nav id="slNav"> and [data-board].
 * Baked into the firmware by tools/gen_web_assets.py. */

function applyTheme(dark) {
    document.body.classList.toggle("dark-mode", dark);
    document.documentElement.style.colorScheme = dark ? "dark" : "light";
    var b = document.getElementById("themeToggle");
    if (b) b.textContent = dark ? "☀️ Light Mode" : "🌙 Dark Mode";
}

function toggleTheme() {
    var dark = !document.body.classList.contains("dark-mode");
    try { localStorage.setItem("theme", dark ? "dark" : "light"); } catch (e) {}
    applyTheme(dark);
}

(function () {
    var saved = null;
    try { saved = localStorage.getItem("theme"); } catch (e) {}
    var dark = saved ? (saved === "dark")
        : (window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches);
    document.addEventListener("DOMContentLoaded", function () { applyTheme(dark); });
})();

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

document.addEventListener("DOMContentLoaded", function () {
    renderNav(null);
    fetch("/api/status").then(function (r) { return r.json(); }).then(function (s) {
        renderNav(s);
        if (!s.board) return;
        document.querySelectorAll("[data-board]").forEach(function (el) { el.textContent = s.board; });
        document.title = document.title.replace(/StackChan/, s.board);
    }).catch(function () {});
});
