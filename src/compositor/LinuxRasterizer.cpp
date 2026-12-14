#include "LinuxRasterizer.h"

#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <librsvg/rsvg.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fd {
namespace fs = std::filesystem;
namespace {

// A Cairo ARGB32 canvas (premultiplied, BGRA in memory on little-endian) in points.
struct Canvas {
    cairo_surface_t* surface = nullptr;
    cairo_t* cr = nullptr;
    int width = 0, height = 0;
    Canvas(int w, int h, float scale = 1.0f) : width(std::max(w, 1)), height(std::max(h, 1)) {
        surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
        cr = cairo_create(surface);
        cairo_scale(cr, scale, scale);
    }
    ~Canvas() {
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
    }
    // -> premultiplied RGBA, top row first
    Bitmap take() {
        cairo_surface_flush(surface);
        Bitmap b;
        b.width = width;
        b.height = height;
        b.pixels.resize(size_t(width) * height * 4);
        uint8_t const* src = cairo_image_surface_get_data(surface);
        int stride = cairo_image_surface_get_stride(surface);
        for (int y = 0; y < height; ++y) {
            uint8_t const* s = src + size_t(y) * stride;
            uint8_t* d = b.pixels.data() + size_t(y) * width * 4;
            for (int x = 0; x < width; ++x, s += 4, d += 4) {
                d[0] = s[2];
                d[1] = s[1];
                d[2] = s[0];
                d[3] = s[3];
            }
        }
        return b;
    }
};

void setColor(cairo_t* cr, RGBA c) { cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a); }
void setHex(cairo_t* cr, unsigned hex, double a = 1.0) {
    cairo_set_source_rgba(cr, ((hex >> 16) & 0xff) / 255.0, ((hex >> 8) & 0xff) / 255.0, (hex & 0xff) / 255.0, a);
}

void roundedRect(cairo_t* cr, double x, double y, double w, double h, double r) {
    r = std::min({ r, w * 0.5, h * 0.5 });
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

std::vector<std::string> dataDirs() {
    std::vector<std::string> dirs;
    std::string home = getenv("XDG_DATA_HOME") ? getenv("XDG_DATA_HOME")
                       : getenv("HOME")        ? std::string(getenv("HOME")) + "/.local/share"
                                               : "";
    if (!home.empty()) dirs.push_back(home);
    std::stringstream ss(getenv("XDG_DATA_DIRS") ? getenv("XDG_DATA_DIRS") : "/usr/local/share:/usr/share");
    for (std::string d; std::getline(ss, d, ':');)
        if (!d.empty()) dirs.push_back(d);
    dirs.push_back("/run/current-system/sw/share");
    return dirs;
}

// SF Symbols used by the shell -> freedesktop / Adwaita symbolic icons
char const* linuxSymbolName(std::string const& sf) {
    static const std::map<std::string, char const*> map = {
        { "waveform.path.ecg", "utilities-system-monitor-symbolic" },
        { "wifi", "network-wireless-signal-excellent-symbolic" },
        { "magnifyingglass", "system-search-symbolic" },
        { "moon.fill", "weather-clear-night-symbolic" },
        { "sun.max.fill", "weather-clear-symbolic" },
        { "battery.100percent", "battery-level-100-symbolic" },
        { "battery.75percent", "battery-level-70-symbolic" },
        { "battery.50percent", "battery-level-50-symbolic" },
        { "battery.25percent", "battery-level-20-symbolic" },
        { "battery.0percent", "battery-level-0-symbolic" },
        { "battery.100percent.bolt", "battery-level-100-charged-symbolic" },
        { "xmark", "window-close-symbolic" },
        { "minus", "window-minimize-symbolic" },
        { "plus", "list-add-symbolic" },
        { "arrow.up.left.and.arrow.down.right", "view-fullscreen-symbolic" },
        { "bluetooth", "bluetooth-active-symbolic" },
        { "speaker.wave.2", "audio-volume-high-symbolic" },
        { "terminal.fill", "utilities-terminal-symbolic" },
        { "folder.fill", "folder-symbolic" },
        { "trash.fill", "user-trash-symbolic" },
        { "gearshape.fill", "emblem-system-symbolic" },
        { "gearshape", "emblem-system-symbolic" },
        { "globe.americas.fill", "web-browser-symbolic" },
        { "music.note", "audio-x-generic-symbolic" },
    };
    auto it = map.find(sf);
    return it != map.end() ? it->second : "application-x-executable-symbolic";
}

class LinuxRasterizer final : public Rasterizer {
public:
    Bitmap text(std::string const& utf8, TextStyle const& style, float scale) override {
        // measure at the final scale, in points
        Canvas probe(1, 1);
        PangoLayout* layout = makeLayout(probe.cr, utf8, style, scale);
        PangoRectangle ink, logical;
        pango_layout_get_pixel_extents(layout, &ink, &logical);
        float tw = logical.width / scale, th = logical.height / scale;
        const float px = 2.0f + style.padX, py = 2.0f + style.padY;
        float W = tw + px * 2, H = th + py * 2;
        Canvas cv(int(std::ceil(W * scale)), int(std::ceil(H * scale)));
        g_object_unref(layout);
        if (style.background.a > 0.0f) {
            cairo_save(cv.cr);
            cairo_scale(cv.cr, scale, scale);
            roundedRect(cv.cr, 1, 1, W - 2, H - 2, std::min((H - 2) * 0.5f, 10.0f));
            setColor(cv.cr, style.background);
            cairo_fill(cv.cr);
            cairo_restore(cv.cr);
        }
        layout = makeLayout(cv.cr, utf8, style, scale);
        setColor(cv.cr, style.color);
        cairo_move_to(cv.cr, std::round(px * scale - logical.x), std::round(py * scale - logical.y));
        pango_cairo_show_layout(cv.cr, layout);
        g_object_unref(layout);
        return cv.take();
    }

    Bitmap symbol(std::string const& name, float pointSize, int weight, RGBA color, float scale) override {
        std::string path = findSymbol(linuxSymbolName(name));
        if (path.empty()) return {};
        float size = pointSize * 1.15f;   // SF Symbols are drawn a little larger than their point size
        const float pad = 2.0f;
        int side = int(std::ceil((size + pad * 2) * scale));
        Canvas cv(side, side);
        cairo_push_group(cv.cr);
        drawSvg(cv.cr, path, pad * scale, pad * scale, size * scale, size * scale);
        cairo_pattern_t* shape = cairo_pop_group(cv.cr);
        setColor(cv.cr, color);
        cairo_mask(cv.cr, shape);   // tinted: the icon's alpha in the requested colour
        cairo_pattern_destroy(shape);
        return cv.take();
    }

    Bitmap appIcon(AppInfo const& app, int px) override {
        std::string path = findIcon(app.iconPath);
        if (!path.empty()) {
            Canvas cv(px, px);
            if (path.size() > 4 && path.compare(path.size() - 4, 4, ".svg") == 0) {
                drawSvg(cv.cr, path, 0, 0, px, px);
                return cv.take();
            }
            if (Bitmap b = image(path, px); !b.empty()) return b;
        }
        // generated art: a gradient squircle-ish tile with the app's initial
        Canvas cv(px, px);
        double s = px;
        roundedRect(cv.cr, s * 0.03, s * 0.03, s * 0.94, s * 0.94, s * 0.22);
        cairo_pattern_t* g = cairo_pattern_create_linear(0, 0, 0, s);
        cairo_pattern_add_color_stop_rgb(g, 0, ((app.colorA >> 16) & 0xff) / 255.0, ((app.colorA >> 8) & 0xff) / 255.0,
                                         (app.colorA & 0xff) / 255.0);
        cairo_pattern_add_color_stop_rgb(g, 1, ((app.colorB >> 16) & 0xff) / 255.0, ((app.colorB >> 8) & 0xff) / 255.0,
                                         (app.colorB & 0xff) / 255.0);
        cairo_set_source(cv.cr, g);
        cairo_fill(cv.cr);
        cairo_pattern_destroy(g);
        TextStyle ts;
        ts.size = float(s) * 0.42f;
        ts.weight = 700;
        ts.color = { 1, 1, 1, 1 };
        Bitmap letter = text(app.name.empty() ? "?" : app.name.substr(0, 1), ts, 1.0f);
        Bitmap tile = cv.take();
        blit(tile, letter, (px - letter.width) / 2, (px - letter.height) / 2);
        return tile;
    }

    Bitmap titleStrip(std::string const& title, int width, int height, float scale, bool dark) override {
        Canvas cv(width, height, scale);
        double w = width / scale, h = height / scale;
        setHex(cv.cr, dark ? 0x0b0a10 : 0xe6e3ee);
        cairo_paint(cv.cr);
        setHex(cv.cr, dark ? 0x1c1a24 : 0xd9d6e2);
        cairo_rectangle(cv.cr, 0, h - 1, w, 1);
        cairo_fill(cv.cr);
        Bitmap strip = cv.take();
        TextStyle ts;
        ts.size = 13.0f;
        ts.weight = 600;
        ts.monospacedDigits = false;
        ts.color = dark ? RGBA{ 1, 1, 1, 1 } : RGBA{ 0.1f, 0.1f, 0.13f, 1 };
        Bitmap t = text(title, ts, scale);
        if (t.width < width - 168 * scale) blit(strip, t, (width - t.width) / 2, (height - t.height) / 2);
        const char* glyphs[] = { "×", "↙", "−" };
        for (int i = 0; i < 3; ++i) {
            Bitmap icon = text(glyphs[i], ts, scale);
            blit(strip, icon, width - int((18 + 25*i)*scale) - icon.width/2, (height-icon.height)/2);
        }
        return strip;
    }

    Bitmap image(std::string const& path, int maxPx) override {
        GError* err = nullptr;
        GdkPixbuf* pb = gdk_pixbuf_new_from_file(path.c_str(), &err);
        if (!pb) {
            if (err) g_error_free(err);
            return {};
        }
        int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
        float k = std::min(1.0f, float(maxPx) / float(std::max(w, h)));
        if (k < 1.0f) {
            GdkPixbuf* scaled = gdk_pixbuf_scale_simple(pb, std::max(1, int(w * k)), std::max(1, int(h * k)),
                                                        GDK_INTERP_HYPER);
            g_object_unref(pb);
            pb = scaled;
            w = gdk_pixbuf_get_width(pb);
            h = gdk_pixbuf_get_height(pb);
        }
        // straight RGB(A) -> premultiplied RGBA
        Bitmap b;
        b.width = w;
        b.height = h;
        b.pixels.resize(size_t(w) * h * 4);
        int nc = gdk_pixbuf_get_n_channels(pb), stride = gdk_pixbuf_get_rowstride(pb);
        guchar const* src = gdk_pixbuf_read_pixels(pb);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                guchar const* s = src + size_t(y) * stride + size_t(x) * nc;
                uint8_t a = nc == 4 ? s[3] : 255;
                uint8_t* d = b.pixels.data() + (size_t(y) * w + x) * 4;
                d[0] = uint8_t(s[0] * a / 255);
                d[1] = uint8_t(s[1] * a / 255);
                d[2] = uint8_t(s[2] * a / 255);
                d[3] = a;
            }
        g_object_unref(pb);
        return b;
    }

    bool writePng(std::string const& path, int w, int h, uint8_t const* rgba) override {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
        uint8_t* dst = cairo_image_surface_get_data(s);
        int stride = cairo_image_surface_get_stride(s);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                uint8_t const* p = rgba + (size_t(y) * w + x) * 4;
                uint8_t* d = dst + size_t(y) * stride + size_t(x) * 4;
                d[0] = p[2];
                d[1] = p[1];
                d[2] = p[0];
                d[3] = 255;
            }
        cairo_surface_mark_dirty(s);
        bool ok = cairo_surface_write_to_png(s, path.c_str()) == CAIRO_STATUS_SUCCESS;
        cairo_surface_destroy(s);
        return ok;
    }

private:
    PangoLayout* makeLayout(cairo_t* cr, std::string const& utf8, TextStyle const& style, float scale) {
        PangoLayout* layout = pango_cairo_create_layout(cr);
        PangoFontDescription* desc = pango_font_description_from_string("Inter, Cantarell, DejaVu Sans, sans-serif");
        pango_font_description_set_absolute_size(desc, style.size * scale * PANGO_SCALE);
        pango_font_description_set_weight(desc, PangoWeight(std::clamp(style.weight, 100, 900)));
        pango_layout_set_font_description(layout, desc);
        pango_font_description_free(desc);
        if (style.monospacedDigits) {
            PangoAttrList* attrs = pango_attr_list_new();
            pango_attr_list_insert(attrs, pango_attr_font_features_new("tnum"));
            pango_layout_set_attributes(layout, attrs);
            pango_attr_list_unref(attrs);
        }
        pango_layout_set_text(layout, utf8.c_str(), -1);
        return layout;
    }

    static void drawSvg(cairo_t* cr, std::string const& path, double x, double y, double w, double h) {
        GError* err = nullptr;
        RsvgHandle* svg = rsvg_handle_new_from_file(path.c_str(), &err);
        if (!svg) {
            if (err) g_error_free(err);
            return;
        }
        RsvgRectangle vp{ x, y, w, h };
        rsvg_handle_render_document(svg, cr, &vp, nullptr);
        g_object_unref(svg);
    }

    // premultiplied "over"
    static void blit(Bitmap& dst, Bitmap const& src, int ox, int oy) {
        for (int y = 0; y < src.height; ++y) {
            int dy = y + oy;
            if (dy < 0 || dy >= dst.height) continue;
            for (int x = 0; x < src.width; ++x) {
                int dx = x + ox;
                if (dx < 0 || dx >= dst.width) continue;
                uint8_t const* s = src.pixels.data() + (size_t(y) * src.width + x) * 4;
                uint8_t* d = dst.pixels.data() + (size_t(dy) * dst.width + dx) * 4;
                int inv = 255 - s[3];
                for (int c = 0; c < 4; ++c) d[c] = uint8_t(s[c] + d[c] * inv / 255);
            }
        }
    }

    std::string findSymbol(std::string const& name) {
        if (mSymbols.empty()) {
            for (std::string const& d : dataDirs()) {
                fs::path dir = fs::path(d) / "icons/Adwaita/symbolic";
                std::error_code ec;
                if (!fs::is_directory(dir, ec)) continue;
                for (auto const& e : fs::recursive_directory_iterator(dir, ec))
                    if (e.path().extension() == ".svg") mSymbols.emplace(e.path().stem().string(), e.path().string());
            }
            if (mSymbols.empty()) mSymbols.emplace("", "");   // searched, nothing found
        }
        auto it = mSymbols.find(name);
        return it != mSymbols.end() ? it->second : "";
    }

    // an icon file path, or a theme icon name (hicolor / Adwaita / pixmaps; largest wins)
    std::string findIcon(std::string const& icon) {
        if (icon.empty()) return "";
        std::error_code ec;
        if (icon.find('/') != std::string::npos) return fs::exists(icon, ec) ? icon : "";
        for (std::string const& d : dataDirs()) {
            for (char const* theme : { "hicolor", "Adwaita" }) {
                fs::path base = fs::path(d) / "icons" / theme;
                fs::path svg = base / "scalable/apps" / (icon + ".svg");
                if (fs::exists(svg, ec)) return svg.string();
                for (char const* size : { "512x512", "256x256", "128x128", "96x96", "64x64", "48x48" }) {
                    fs::path png = base / size / "apps" / (icon + ".png");
                    if (fs::exists(png, ec)) return png.string();
                }
            }
            fs::path pix = fs::path(d) / "pixmaps" / (icon + ".png");
            if (fs::exists(pix, ec)) return pix.string();
        }
        return "";
    }

    std::map<std::string, std::string> mSymbols;
};

} // namespace

std::unique_ptr<Rasterizer> createLinuxRasterizer() { return std::make_unique<LinuxRasterizer>(); }

} // namespace fd
