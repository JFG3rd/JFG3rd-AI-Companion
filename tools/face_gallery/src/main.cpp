// Expression gallery: the head's real FaceEngine and ExpressionMixer on the
// Mac. Every mood (settled, as on the robot after a few seconds) and a few
// extra frames (half blink, wink, glance) on three looks, written as PNGs to
// out/ with an index.html to compare them. Nothing here is a copy of the face
// code: change the firmware's face, run this again, look.
#include <M5GFX.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ExpressionMixer.h"
#include "FaceEngine.h"

using face::Mood;

namespace {

struct Look {
    const char* id;
    const char* name;
    FaceStyle style;
};

std::vector<Look> looks()
{
    Look classic{"classic", "Classic", FaceStyle{}};

    FaceStyle person;
    person.shape      = FaceShape::Oval;
    person.hair       = HairStyle::Long;
    person.face       = 0xF2C9A0;
    person.background = 0x1B2433;
    person.hair_color = 0x5A3825;
    person.pupils     = 0x2B1A10;
    person.features   = 0x5A3A28;
    person.lashes     = true;
    person.lips_set   = true;
    person.lips       = 0xD0506A;

    FaceStyle helmet;
    helmet.shape      = FaceShape::Helmet;
    helmet.nose       = NoseShape::None;
    helmet.face       = 0x05080B;
    helmet.background = 0x000000;
    helmet.eyes       = 0x4FE3F0;
    helmet.pupils     = 0x4FE3F0;
    helmet.features   = 0x22346B;
    helmet.lips_set   = true;
    helmet.lips       = 0x4FE3F0;

    return {classic, {"person", "Person (oval, long hair)", person}, {"helmet", "Robot helmet", helmet}};
}

const char* kMoodNames[] = {"neutral", "happy", "sad", "surprised", "curious", "thinking", "sleepy", "excited", "angry"};

// The mood as it looks once it has settled (springs and easing run 2.5 s).
face::FaceParams settled(Mood m, float gaze_x = 0.0f)
{
    face::ExpressionMixer mixer;
    uint32_t now = 0;
    mixer.update(now);
    mixer.setMood(m, 1.0f);
    mixer.setGaze(gaze_x, 0.0f);
    for (int i = 0; i < 125; ++i) {
        now += 20;
        mixer.update(now);
    }
    return mixer.params();
}

bool writePng(M5Canvas& screen, const std::string& path)
{
    size_t len = 0;
    void* png  = screen.createPng(&len, 0, 0, screen.width(), screen.height());
    if (!png) return false;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::free(png);
        return false;
    }
    std::fwrite(png, 1, len, f);
    std::fclose(f);
    std::free(png);
    return true;
}

}  // namespace

int main()
{
    std::system("mkdir -p out");
    M5Canvas screen;  // stands in for the head's 320x240 display
    screen.setColorDepth(16);
    if (!screen.createSprite(320, 240)) {
        std::fprintf(stderr, "no memory for the screen canvas\n");
        return 1;
    }
    FaceEngine engine;
    if (!engine.begin(screen)) {
        std::fprintf(stderr, "FaceEngine did not start\n");
        return 1;
    }

    struct Extra {
        const char* id;
        const char* name;
        Mood mood;
        float gaze_x;
        float left_closure, right_closure;
    };
    const Extra extras[] = {
        {"blink", "half blink", Mood::Neutral, 0.0f, 0.5f, 0.5f},
        {"wink", "wink (happy)", Mood::Happy, 0.0f, 1.0f, 0.0f},
        {"glance", "glance to its left", Mood::Neutral, -0.8f, 0.0f, 0.0f},
    };

    // Links back to the robot's pages (the gallery itself is a file on the Mac),
    // small pictures, and a click shows one large.
    std::string html =
        "<!doctype html><meta charset=utf-8><title>Face gallery</title>"
        "<style>body{font:14px system-ui;background:#111;color:#ddd;margin:16px}"
        "nav a{color:#4fc3f7;margin-right:16px;text-decoration:none}nav a:hover{text-decoration:underline}"
        "table{border-collapse:collapse}td{padding:4px;text-align:center;vertical-align:top;font-size:12px}"
        "img{width:144px;border-radius:6px;display:block;cursor:zoom-in}th{text-align:left;padding:10px 4px 2px}"
        "#big{position:fixed;inset:0;background:rgba(0,0,0,.85);display:none;align-items:center;"
        "justify-content:center;flex-direction:column;cursor:zoom-out}#big img{width:min(640px,90vw);cursor:zoom-out}"
        "</style>"
        "<nav><a href='http://jfgpirobot1.local:8080/'>&larr; Control panel</a>"
        "<a href='http://stackchan-d4d44d.local/'>Head's page</a>"
        "<a href='http://stackchan-body-6fcb.local/'>Body's page</a></nav>"
        "<h1>Face gallery</h1><p>The head's FaceEngine on the Mac: every mood at full intensity, settled. "
        "Click a face to see it large.</p>"
        "<div id=big onclick=\"this.style.display='none'\"><img id=bigimg><p id=bigcap></p></div>"
        "<script>function big(i){bigimg.src=i.src;bigcap.textContent=i.alt;"
        "document.getElementById('big').style.display='flex'}</script><table>";
    int written = 0;
    for (const Look& look : looks()) {
        engine.setStyle(look.style);
        html += "<tr><th colspan=12>" + std::string(look.name) + "</th></tr><tr>";
        int col = 0;
        auto shot = [&](const std::string& id, const std::string& label, const face::FaceParams& p) {
            engine.render(p, 0.0f, true);
            const std::string file = std::string(look.id) + "_" + id + ".png";
            if (writePng(screen, "out/" + file)) ++written;
            html += "<td><img src='" + file + "' alt='" + std::string(look.name) + ": " + label +
                    "' onclick='big(this)'>" + label + "</td>";
            if (++col % 12 == 0) html += "</tr><tr>";
        };
        for (int m = 0; m < face::kMoodCount; ++m) {
            shot(kMoodNames[m], kMoodNames[m], settled(static_cast<Mood>(m)));
        }
        for (const Extra& e : extras) {
            face::FaceParams p = settled(e.mood, e.gaze_x);
            p.left.closure     = e.left_closure;
            p.right.closure    = e.right_closure;
            shot(e.id, e.name, p);
        }
        html += "</tr>";
    }
    html += "</table>";
    FILE* f = std::fopen("out/index.html", "w");
    if (f) {
        std::fputs(html.c_str(), f);
        std::fclose(f);
    }
    std::printf("wrote %d images and out/index.html\n", written);
    return written > 0 ? 0 : 1;
}
