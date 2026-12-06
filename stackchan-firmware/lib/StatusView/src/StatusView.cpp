#include "StatusView.h"

#include <esp_log.h>

static const char* TAG = "StatusView";

namespace {
constexpr int kTextW   = 176;  // left text column width
constexpr int kLineH   = 17;
constexpr int kPlotPad = 6;

uint16_t radarColor(const char* status)
{
    if (status[0] == 'O') return TFT_GREEN;   // OK
    if (status[0] == 'S') return TFT_YELLOW;  // STALE
    return TFT_RED;                           // NO_DATA
}
}  // namespace

bool StatusView::begin(M5GFX& display, float plot_range_mm)
{
    _display       = &display;
    _plot_range_mm = plot_range_mm;
    _canvas.setPsram(true);
    _canvas.setColorDepth(16);
    _ok = _canvas.createSprite(display.width(), display.height()) != nullptr;
    if (!_ok) {
        ESP_LOGW(TAG, "16-bit canvas allocation failed, trying 8-bit");
        _canvas.setColorDepth(8);
        _ok = _canvas.createSprite(display.width(), display.height()) != nullptr;
    }
    if (!_ok) {
        ESP_LOGE(TAG, "canvas allocation failed; status screen disabled");
    }
    return _ok;
}

void StatusView::render(const StatusModel& m)
{
    if (!_ok) {
        return;
    }
    _canvas.fillScreen(TFT_BLACK);
    drawText(m);
    drawPlot(m);
    _canvas.pushSprite(_display, 0, 0);
}

void StatusView::drawText(const StatusModel& m)
{
    auto& c = _canvas;
    c.setFont(&fonts::Font2);
    c.setTextSize(1);
    int y     = 2;
    auto line = [&](uint16_t color) {
        c.setTextColor(color, TFT_BLACK);
        c.setCursor(2, y);
        y += kLineH;
    };

    line(TFT_WHITE);
    c.printf("StackChan M1 v%s", m.firmware);

    if (m.ota) {
        line(TFT_MAGENTA);
        c.printf("OTA UPDATE %u%%", m.ota_progress);
    }
    if (m.pairing_code && m.pairing_code[0]) {
        line(TFT_CYAN);
        c.printf("PAIRING CODE %s", m.pairing_code);
        line(TFT_CYAN);
        c.print("accept on Companion Control");
    }

    line(m.wifi ? TFT_GREEN : TFT_RED);
    if (m.wifi) {
        c.printf("WiFi OK %ddBm", static_cast<int>(m.rssi));
    } else {
        c.print("WiFi CONNECTING");
    }
    line(TFT_LIGHTGREY);
    c.printf("IP %s", m.ip);

    line(m.session ? TFT_GREEN : (m.ws ? TFT_YELLOW : TFT_RED));
    if (!m.ws) {
        c.print("Pi DISCONNECTED");
    } else if (m.rtt_ms >= 0) {
        c.printf("Pi %s %ldms", m.session ? "OK" : "WS", static_cast<long>(m.rtt_ms));
    } else {
        c.printf("Pi %s rtt --", m.session ? "OK" : "WS");
    }

    line(radarColor(m.radar_status));
    c.printf("RADAR %s %.1fHz", m.radar_status, m.radar_hz);
    line(TFT_LIGHTGREY);
    c.printf("ok %lu bad %lu", static_cast<unsigned long>(m.radar_valid), static_cast<unsigned long>(m.radar_invalid));
    line(TFT_LIGHTGREY);
    c.printf("rx %luB rs %lu", static_cast<unsigned long>(m.radar_bytes), static_cast<unsigned long>(m.radar_resyncs));

    line(TFT_WHITE);
    if (m.active >= 0) {
        c.printf("targets %u act #%d", m.target_count, m.active);
        line(TFT_GREEN);
        c.printf("X%+d Y%d mm", m.targets[m.active].x_mm, m.targets[m.active].y_mm);
    } else {
        c.printf("targets %u act --", m.target_count);
        line(TFT_DARKGREY);
        c.print("X -- Y --");
    }

    line(m.selftest ? TFT_MAGENTA : TFT_CYAN);
    c.print(m.selftest ? "SELFTEST" : m.owner);
    line(TFT_LIGHTGREY);
    if (m.head_commanded) {
        c.printf("hd Y%+.1f P%+.1f", m.head_yaw, m.head_pitch);
    } else {
        c.printf("hd hold %s", m.torque ? "" : "(limp)");
    }
}

void StatusView::drawPlot(const StatusModel& m)
{
    auto& c        = _canvas;
    const int x0   = kTextW;
    const int w    = c.width() - x0;
    const int cx   = x0 + w / 2;
    const int cy   = c.height() - kPlotPad;
    const float s  = static_cast<float>(cy - kPlotPad) / _plot_range_mm;  // px per mm

    c.setClipRect(x0, 0, w, c.height());
    c.drawFastVLine(x0, 0, c.height(), TFT_DARKGREY);

    // LD2450 field of view is roughly +/-60 deg. Range rings every metre.
    for (float r = 1000.0f; r <= _plot_range_mm + 1.0f; r += 1000.0f) {
        const int rp = static_cast<int>(r * s);
        c.drawArc(cx, cy, rp, rp, 210, 330, TFT_DARKGREY);
    }
    const int reach = static_cast<int>(_plot_range_mm * s);
    c.drawLine(cx, cy, cx - static_cast<int>(reach * 0.866f), cy - reach / 2, TFT_DARKGREY);
    c.drawLine(cx, cy, cx + static_cast<int>(reach * 0.866f), cy - reach / 2, TFT_DARKGREY);
    c.fillTriangle(cx - 5, cy + 4, cx + 5, cy + 4, cx, cy - 4, TFT_WHITE);  // the sensor

    c.setFont(&fonts::Font0);
    for (int i = 0; i < 3; ++i) {
        const StatusTarget& t = m.targets[i];
        if (!t.valid) {
            continue;
        }
        int px = cx + static_cast<int>(m.radar_x_sign * t.x_mm * s);
        int py = cy - static_cast<int>(t.y_mm * s);
        // A target beyond the plot (e.g. more than ~2 m to the side) is pinned to its edge,
        // drawn as a ring, instead of disappearing.
        const int left = x0 + 7, right = c.width() - 7, top = 7, bottom = cy;
        const bool pinned = px < left || px > right || py < top || py > bottom;
        px = px < left ? left : (px > right ? right : px);
        py = py < top ? top : (py > bottom ? bottom : py);
        if (pinned) {
            c.drawCircle(px, py, 6, i == m.active ? TFT_GREEN : TFT_CYAN);
        } else if (i == m.active) {
            c.fillCircle(px, py, 6, TFT_GREEN);
        } else {
            c.drawCircle(px, py, 5, TFT_CYAN);
        }
        c.setTextColor(TFT_WHITE);
        c.setCursor(px + 8, py - 3);
        c.print(i);
    }
    c.setTextColor(TFT_DARKGREY);
    c.setCursor(x0 + 3, 3);
    c.printf("%.0fm  +x>", _plot_range_mm / 1000.0f);
    c.clearClipRect();
}
