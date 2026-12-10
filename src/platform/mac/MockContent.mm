#include "platform/mac/MockContent.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace fd {
namespace {

// Drawing in points with a top-left origin, into a premultiplied RGBA8 bitmap at `scale`.
struct Painter {
    Bitmap bmp;
    CGContextRef ctx = nullptr;
    NSGraphicsContext* ns = nil;
    float w = 0, h = 0;   // points

    Painter(int pw, int ph, float scale) {
        bmp.width = std::max(pw, 1);
        bmp.height = std::max(ph, 1);
        bmp.pixels.assign(size_t(bmp.width) * bmp.height * 4, 0);
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        ctx = CGBitmapContextCreate(bmp.pixels.data(), bmp.width, bmp.height, 8, bmp.width * 4, cs,
                                    uint32_t(kCGImageAlphaPremultipliedLast) | uint32_t(kCGBitmapByteOrder32Big));
        CGColorSpaceRelease(cs);
        w = bmp.width / scale;
        h = bmp.height / scale;
        CGContextTranslateCTM(ctx, 0, bmp.height);
        CGContextScaleCTM(ctx, scale, -scale);
        CGContextSetShouldAntialias(ctx, true);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        ns = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:YES];
        [NSGraphicsContext saveGraphicsState];
        [NSGraphicsContext setCurrentContext:ns];
    }
    ~Painter() {
        [NSGraphicsContext restoreGraphicsState];
        CGContextRelease(ctx);
    }
    Bitmap take() { CGContextFlush(ctx); return std::move(bmp); }

    static NSColor* col(unsigned hex, float a = 1.0f) {
        return [NSColor colorWithSRGBRed:((hex >> 16) & 0xff) / 255.0 green:((hex >> 8) & 0xff) / 255.0
                                    blue:(hex & 0xff) / 255.0 alpha:a];
    }
    void rect(float x, float y, float rw, float rh, unsigned c, float a = 1.0f) {
        [col(c, a) setFill];
        NSRectFillUsingOperation(NSMakeRect(x, y, rw, rh), NSCompositingOperationSourceOver);
    }
    void round(float x, float y, float rw, float rh, float r, unsigned c, float a = 1.0f) {
        [col(c, a) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x, y, rw, rh) xRadius:r yRadius:r] fill];
    }
    void circle(float cx, float cy, float r, unsigned c) {
        [col(c) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx - r, cy - r, 2 * r, 2 * r)] fill];
    }
    static NSFont* font(float size, NSFontWeight weight, bool mono) {
        return mono ? [NSFont monospacedSystemFontOfSize:size weight:weight] : [NSFont systemFontOfSize:size weight:weight];
    }
    // single line, baseline-free: (x, y) is the top-left of the line box
    float text(NSString* s, float x, float y, float size, unsigned c, NSFontWeight weight = NSFontWeightRegular,
               bool mono = false, float a = 1.0f) {
        NSDictionary* attrs = @{ NSFontAttributeName : font(size, weight, mono), NSForegroundColorAttributeName : col(c, a) };
        [s drawAtPoint:NSMakePoint(x, y) withAttributes:attrs];
        return [s sizeWithAttributes:attrs].width;
    }
    // wrapped paragraph inside a box; returns the height used
    float para(NSString* s, float x, float y, float bw, float size, unsigned c, float lineH = 1.45f,
               NSFontWeight weight = NSFontWeightRegular) {
        NSMutableParagraphStyle* ps = [[NSMutableParagraphStyle alloc] init];
        ps.lineHeightMultiple = lineH;
        NSDictionary* attrs = @{ NSFontAttributeName : font(size, weight, false), NSForegroundColorAttributeName : col(c),
                                 NSParagraphStyleAttributeName : ps };
        NSRect r = [s boundingRectWithSize:NSMakeSize(bw, 10000) options:NSStringDrawingUsesLineFragmentOrigin
                                attributes:attrs];
        [s drawWithRect:NSMakeRect(x, y, bw, r.size.height) options:NSStringDrawingUsesLineFragmentOrigin
             attributes:attrs];
        return float(r.size.height);
    }
};

struct Palette {
    unsigned bg, panel, line, text, dim, accent, select;
};
Palette palette(bool dark) {
    if (dark) return { 0x16151c, 0x1e1d26, 0x2c2a36, 0xe8e6f0, 0x8f8ca0, 0x8f7bff, 0x2b2840 };
    return { 0xffffff, 0xf4f4f7, 0xe3e3ea, 0x1d1d22, 0x6c6c78, 0x2f74f0, 0xe2ebfd };
}

void terminal(Painter& p, bool dark) {
    unsigned bg = dark ? 0x101015 : 0x1d1f27;
    p.rect(0, 0, p.w, p.h, bg);
    struct Seg { NSString* s; unsigned c; };
    std::vector<std::vector<Seg>> lines = {
        { { @"user@filament", 0x7ee787 }, { @" ~/projects/filament-desktop", 0x79c0ff }, { @" (main)", 0xd2a8ff } },
        { { @"$ ", 0x8b949e }, { @"ls", 0xe6edf3 } },
        { { @"assets  ", 0x79c0ff }, { @"build  ", 0x79c0ff }, { @"cmake  ", 0x79c0ff }, { @"materials  ", 0x79c0ff },
          { @"scripts  ", 0x79c0ff }, { @"src  ", 0x79c0ff }, { @"CMakeLists.txt  README.md", 0xe6edf3 } },
        { { @"$ ", 0x8b949e }, { @"cmake --build build", 0xe6edf3 } },
        { { @"[1/14] ", 0x8b949e }, { @"matc water_surface.mat", 0xe6edf3 } },
        { { @"[2/14] ", 0x8b949e }, { @"matc content.mat", 0xe6edf3 } },
        { { @"[9/14] ", 0x8b949e }, { @"Building CXX object src/scene/WindowLayer.cpp.o", 0xe6edf3 } },
        { { @"[14/14] ", 0x8b949e }, { @"Linking CXX executable FilamentDesktop.app", 0xe6edf3 } },
        { { @"$ ", 0x8b949e }, { @"git log --oneline -3", 0xe6edf3 } },
        { { @"b23645e ", 0xf2cc60 }, { @"Separate themed backgrounds: underwater and retrowave", 0xe6edf3 } },
        { { @"14cb41a ", 0xf2cc60 }, { @"Stop tracking reference images", 0xe6edf3 } },
        { { @"d135da5 ", 0xf2cc60 }, { @"Dark mode, Linux icons, smoother desktop switch", 0xe6edf3 } },
        { { @"$ ", 0x8b949e }, { @"uname -a", 0xe6edf3 } },
        { { @"Linux filament 6.12.4 #1 SMP PREEMPT_DYNAMIC x86_64 GNU/Linux", 0xe6edf3 } },
        { { @"$ ", 0x8b949e } },
    };
    float y = 10, lh = 19;
    for (size_t i = 0; i < lines.size() && y < p.h - lh; ++i) {
        float x = 14;
        for (auto const& sg : lines[i]) x += p.text(sg.s, x, y, 13, sg.c, NSFontWeightRegular, true);
        if (i + 1 == lines.size()) p.rect(x, y + 2, 8, 15, 0xe6edf3, 0.85f);   // cursor
        y += lh;
    }
}

void files(Painter& p, Palette const& c) {
    p.rect(0, 0, p.w, p.h, c.bg);
    float sw = 190;
    p.rect(0, 0, sw, p.h, c.panel);
    p.rect(sw, 0, 1, p.h, c.line);
    NSArray* places = @[ @"Recent", @"Starred", @"Home", @"Documents", @"Downloads", @"Music", @"Pictures", @"Videos", @"Trash" ];
    float y = 14;
    for (NSUInteger i = 0; i < places.count; ++i) {
        if (i == 2) p.round(8, y - 4, sw - 16, 28, 7, c.select);
        p.round(20, y + 3, 14, 12, 3, i == 2 ? c.accent : c.dim, i == 2 ? 1.0f : 0.6f);
        p.text(places[i], 44, y + 1, 13, i == 2 ? c.text : c.dim, i == 2 ? NSFontWeightSemibold : NSFontWeightRegular);
        y += 32;
    }
    // path bar
    p.round(sw + 14, 10, p.w - sw - 28, 30, 8, c.panel);
    p.text(@"Home  ›  projects  ›  filament-desktop", sw + 28, 16, 13, c.text, NSFontWeightMedium);
    // column headers
    float x0 = sw + 20, y0 = 56;
    p.text(@"Name", x0, y0, 12, c.dim, NSFontWeightSemibold);
    p.text(@"Size", p.w - 250, y0, 12, c.dim, NSFontWeightSemibold);
    p.text(@"Modified", p.w - 150, y0, 12, c.dim, NSFontWeightSemibold);
    p.rect(sw, y0 + 22, p.w - sw, 1, c.line);
    struct Row { NSString* name; NSString* size; NSString* date; unsigned color; bool folder; };
    Row rows[] = {
        { @"assets", @"4 items", @"Today", 0x5aa0f2, true },      { @"build", @"31 items", @"Today", 0x5aa0f2, true },
        { @"cmake", @"3 items", @"Yesterday", 0x5aa0f2, true },   { @"materials", @"14 items", @"Today", 0x5aa0f2, true },
        { @"scripts", @"1 item", @"Mon", 0x5aa0f2, true },        { @"src", @"6 items", @"Today", 0x5aa0f2, true },
        { @"CMakeLists.txt", @"3.1 kB", @"Today", 0x9aa1b1, false },
        { @"README.md", @"6.8 kB", @"Today", 0x9aa1b1, false },   { @".gitignore", @"62 bytes", @"Today", 0x9aa1b1, false },
        { @"sand.jpg", @"291 kB", @"Today", 0xe0b25c, false },
    };
    y = y0 + 32;
    int i = 0;
    for (auto const& r : rows) {
        if (y > p.h - 28) break;
        if (i == 3) p.rect(sw, y - 5, p.w - sw, 30, c.select);
        if (r.folder) p.round(x0, y + 2, 18, 14, 3, r.color);
        else p.round(x0 + 3, y, 13, 17, 2, r.color);
        p.text(r.name, x0 + 30, y, 13, c.text);
        p.text(r.size, p.w - 250, y, 13, c.dim);
        p.text(r.date, p.w - 150, y, 13, c.dim);
        y += 30;
        ++i;
    }
}

void editor(Painter& p, bool dark) {
    unsigned bg = dark ? 0x15141b : 0x1e1e24, side = dark ? 0x1b1a22 : 0x24242b, tab = dark ? 0x201f28 : 0x2a2a32;
    p.rect(0, 0, p.w, p.h, bg);
    float sw = 200;
    p.rect(0, 0, sw, p.h, side);
    p.text(@"EXPLORER", 16, 12, 11, 0x8f8ca0, NSFontWeightSemibold);
    NSArray* tree = @[ @"▾ src", @"   ▸ app", @"   ▸ compositor", @"   ▾ scene", @"      Background.cpp", @"      Dock.cpp",
                       @"      WindowLayer.cpp", @"      Gfx.cpp", @"▸ materials", @"  CMakeLists.txt", @"  README.md" ];
    float y = 38;
    for (NSUInteger i = 0; i < tree.count; ++i) {
        if (i == 6) p.rect(0, y - 3, sw, 22, 0x2f2b4a);
        p.text(tree[i], 12, y, 13, i == 6 ? 0xffffff : 0xb8b5c8);
        y += 22;
    }
    p.rect(sw, 0, p.w - sw, 34, tab);
    p.rect(sw, 0, 170, 34, bg);
    p.rect(sw, 32, 170, 2, 0x8f7bff);
    p.text(@"WindowLayer.cpp", sw + 16, 9, 13, 0xe8e6f0);
    struct Tok { NSString* s; unsigned c; };
    std::vector<std::vector<Tok>> code = {
        { { @"// A settled window's content plane is exactly 1:1 with device pixels.", 0x6a9955 } },
        { { @"float", 0x569cd6 }, { @" s = (screen.distance - z) / (screen.distance + front);", 0xd4d4d4 } },
        { { @"float", 0x569cd6 }, { @" zf = z + s * front;", 0xd4d4d4 } },
        { { @"float3", 0x4ec9b0 }, { @" at = screen.toWorld(cx, cy, zf);", 0xd4d4d4 } },
        { },
        { { @"if", 0xc586c0 }, { @" (", 0xd4d4d4 }, { @"Texture", 0x4ec9b0 }, { @"* tex = mBackend->contentTexture(id)) {", 0xd4d4d4 } },
        { { @"    v.miContent->setParameter(", 0xd4d4d4 }, { @"\"image\"", 0xce9178 }, { @", tex, sampler);", 0xd4d4d4 } },
        { { @"    gfx.setVisible(v.content, ", 0xd4d4d4 }, { @"true", 0x569cd6 }, { @");", 0xd4d4d4 } },
        { { @"}", 0xd4d4d4 } },
        { },
        { { @"// snap the content's top-left corner to a device pixel", 0x6a9955 } },
        { { @"auto", 0x569cd6 }, { @" snap = [&](", 0xd4d4d4 }, { @"float", 0x569cd6 }, { @" v) { ", 0xd4d4d4 },
          { @"return", 0xc586c0 }, { @" std::round(v * dpr) / dpr; };", 0xd4d4d4 } },
        { { @"r.x = snap(r.x);", 0xd4d4d4 } },
        { { @"r.y = snap(r.y);", 0xd4d4d4 } },
        { },
        { { @"return", 0xc586c0 }, { @" r;", 0xd4d4d4 } },
    };
    y = 48;
    for (size_t i = 0; i < code.size() && y < p.h - 20; ++i) {
        p.text([NSString stringWithFormat:@"%3zu", i + 120], sw + 12, y, 13, 0x5f5c70, NSFontWeightRegular, true);
        float x = sw + 56;
        for (auto const& t : code[i]) x += p.text(t.s, x, y, 13, t.c, NSFontWeightRegular, true);
        y += 20;
    }
}

void browser(Painter& p, Palette const& c, NSString* url) {
    p.rect(0, 0, p.w, p.h, c.bg);
    p.rect(0, 0, p.w, 46, c.panel);
    p.rect(0, 46, p.w, 1, c.line);
    p.circle(22, 23, 8, c.dim);
    p.circle(48, 23, 8, c.line);
    p.round(70, 9, p.w - 90, 28, 14, c.bg);
    p.text(url, 88, 15, 13, c.text);
    float x = std::max(40.0f, (p.w - 680) * 0.5f), bw = std::min(680.0f, p.w - 80), y = 80;
    p.text(@"Wayland", x, y, 34, c.text, NSFontWeightBold);
    y += 54;
    y += p.para(@"Wayland is a replacement for the X11 window system protocol and architecture with the aim to be "
                @"easier to develop, extend, and maintain. A compositor is the display server, the window manager "
                @"and the compositing manager in one.",
                x, y, bw, 16, c.text);
    y += 18;
    p.text(@"Clients render into their own buffers", x, y, 21, c.text, NSFontWeightSemibold);
    y += 36;
    y += p.para(@"A client draws its window into a buffer and hands it to the compositor, which then decides where "
                @"and how to show it: here, on the front face of a glass slab, pixel for pixel. Input goes the other "
                @"way, translated into surface-local coordinates.",
                x, y, bw, 16, c.dim);
    y += 18;
    p.round(x, y, bw, 84, 10, c.panel);
    p.text(@"wl_surface.attach(buffer, 0, 0)", x + 18, y + 18, 14, c.accent, NSFontWeightRegular, true);
    p.text(@"wl_surface.commit()", x + 18, y + 46, 14, c.accent, NSFontWeightRegular, true);
}

void music(Painter& p, bool dark) {
    unsigned bg = 0x121212, panel = 0x181818;
    p.rect(0, 0, p.w, p.h, bg);
    p.rect(0, 0, 210, p.h, 0x000000);
    NSArray* nav = @[ @"Home", @"Search", @"Your Library", @"", @"Liked Songs", @"Night Drive", @"Synthwave Classics", @"Deep Focus" ];
    float y = 20;
    for (NSUInteger i = 0; i < nav.count; ++i) {
        p.text(nav[i], 22, y, 14, i == 0 ? 0xffffff : 0xb3b3b3, i < 3 ? NSFontWeightSemibold : NSFontWeightRegular);
        y += 32;
    }
    p.text(@"Good evening", 236, 22, 26, 0xffffff, NSFontWeightBold);
    unsigned covers[][2] = { { 0xff2a6d, 0x7a1cac }, { 0x05d9e8, 0x005678 }, { 0xf9c80e, 0xf86624 },
                             { 0x1fb954, 0x0b3d20 }, { 0x9d4edd, 0x240046 }, { 0xff9e00, 0xff0054 } };
    NSArray* names = @[ @"Midnight Highway", @"Ocean Glass", @"Sunset Grid", @"Daily Mix 1", @"Neon Dreams", @"Outrun" ];
    float tx = 236, ty = 72, tw = std::max(150.0f, (p.w - 236 - 24 - 32) / 3.0f);
    for (int i = 0; i < 6; ++i) {
        float cx = tx + (i % 3) * (tw + 16), cy = ty + (i / 3) * 70;
        if (cy + 56 > p.h - 80) break;
        p.round(cx, cy, tw, 56, 6, panel);
        NSGradient* g = [[NSGradient alloc] initWithStartingColor:Painter::col(covers[i][0])
                                                      endingColor:Painter::col(covers[i][1])];
        [g drawInRect:NSMakeRect(cx, cy, 56, 56) angle:45];
        p.text(names[i], cx + 70, cy + 18, 14, 0xffffff, NSFontWeightSemibold);
    }
    p.rect(0, p.h - 72, p.w, 72, panel);
    p.text(@"Sunset Grid", 24, p.h - 52, 14, 0xffffff, NSFontWeightSemibold);
    p.text(@"Retrowave Collective", 24, p.h - 32, 12, 0xb3b3b3);
    float bx = p.w * 0.5f;
    p.circle(bx, p.h - 46, 16, 0xffffff);
    p.round(bx - 160, p.h - 18, 320, 4, 2, 0x4d4d4d);
    p.round(bx - 160, p.h - 18, 120, 4, 2, 0xffffff);
}

void notes(Painter& p, Palette const& c, NSString* app) {
    p.rect(0, 0, p.w, p.h, c.bg);
    float sw = 220;
    p.rect(0, 0, sw, p.h, c.panel);
    p.rect(sw, 0, 1, p.h, c.line);
    p.text(app, 18, 14, 15, c.text, NSFontWeightBold);
    NSArray* items = @[ @"Getting started", @"Compositor notes", @"Wayland protocols", @"Rendering", @"Input routing", @"Ideas" ];
    float y = 52;
    for (NSUInteger i = 0; i < items.count; ++i) {
        if (i == 1) p.round(8, y - 5, sw - 16, 28, 7, c.select);
        p.text(items[i], 20, y, 13, i == 1 ? c.text : c.dim, i == 1 ? NSFontWeightSemibold : NSFontWeightRegular);
        y += 30;
    }
    float x = sw + 40, bw = std::min(620.0f, p.w - sw - 80);
    y = 34;
    p.text(@"Compositor notes", x, y, 28, c.text, NSFontWeightBold);
    y += 52;
    y += p.para(@"Window content is drawn on a flat plane facing the screen, mapped one to one onto device pixels, so "
                @"text stays as sharp as the client rendered it. The 3D slab only frames it.", x, y, bw, 15, c.text);
    y += 16;
    NSArray* bullets = @[ @"Settled windows: no tilt, snapped to whole pixels.", @"Content skips tone mapping, bloom and supersampling.",
                          @"Glass cubes still refract a copy of it.", @"Input arrives in surface-local coordinates." ];
    for (NSString* b in bullets) {
        p.circle(x + 4, y + 10, 2.5f, c.accent);
        y += p.para(b, x + 16, y, bw - 16, 15, c.text) + 6;
    }
}

} // namespace

Bitmap drawTitleStrip(std::string const& title, int width, int height, float scale, bool dark) {
    @autoreleasepool {
        Painter p(width, height, scale);
        unsigned bg = dark ? 0x0b0a10 : 0xe6e3ee, text = dark ? 0xffffff : 0x1a1a21, line = dark ? 0x1c1a24 : 0xd9d6e2;
        p.rect(0, 0, p.w, p.h, bg);
        p.rect(0, p.h - 1, p.w, 1, line);
        const unsigned lights[3] = { 0xff5f57, 0xfebc2e, 0x28c840 };
        for (int i = 0; i < 3; ++i) p.circle(18.0f + 20.0f * float(i), p.h * 0.5f, 6.0f, lights[i]);
        NSString* t = [NSString stringWithUTF8String:title.c_str()];
        NSDictionary* attrs = @{ NSFontAttributeName : [NSFont systemFontOfSize:13 weight:NSFontWeightSemibold] };
        float tw = float([t sizeWithAttributes:attrs].width);
        p.text(t, (p.w - tw) * 0.5f, p.h * 0.5f - 8.0f, 13, text, NSFontWeightSemibold);
        return p.take();
    }
}

Bitmap drawMockApp(AppContentSpec const& s) {
    @autoreleasepool {
        Painter p(s.width, s.height, s.scale);
        Palette c = palette(s.dark);
        NSImage* shot = s.screenshot.empty() ? nil
            : [[NSImage alloc] initWithContentsOfFile:[NSString stringWithUTF8String:s.screenshot.c_str()]];
        if (shot) {
            // a real screenshot: fill the surface, cropping what doesn't fit
            NSSize is = shot.size;
            float k = std::max(p.w / float(is.width), p.h / float(is.height));
            float iw = is.width * k, ih = is.height * k;
            [shot drawInRect:NSMakeRect((p.w - iw) * 0.5, (p.h - ih) * 0.5, iw, ih) fromRect:NSZeroRect
                   operation:NSCompositingOperationCopy fraction:1.0 respectFlipped:YES hints:nil];
            return p.take();
        }
        std::string const& id = s.appId;
        if (id == "ghostty") terminal(p, s.dark);
        else if (id == "files" || id == "trash") files(p, c);
        else if (id == "vscode") editor(p, s.dark);
        else if (id == "chrome") browser(p, c, @"wayland.freedesktop.org");
        else if (id == "firefox") browser(p, c, @"https://wayland.freedesktop.org/architecture.html");
        else if (id == "spotify") music(p, s.dark);
        else notes(p, c, [NSString stringWithUTF8String:s.title.c_str()]);
        return p.take();
    }
}

} // namespace fd
