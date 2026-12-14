#include "shell/Rasterizer.h"
#include "MockContent.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>

#include <algorithm>
#include <cmath>

namespace fd {
namespace {

NSFontWeight toNSWeight(int w) {
    if (w <= 150) return NSFontWeightUltraLight;
    if (w <= 250) return NSFontWeightThin;
    if (w <= 350) return NSFontWeightLight;
    if (w <= 450) return NSFontWeightRegular;
    if (w <= 550) return NSFontWeightMedium;
    if (w <= 650) return NSFontWeightSemibold;
    if (w <= 750) return NSFontWeightBold;
    if (w <= 850) return NSFontWeightHeavy;
    return NSFontWeightBlack;
}

NSColor* toNSColor(RGBA c) { return [NSColor colorWithSRGBRed:c.r green:c.g blue:c.b alpha:c.a]; }

CGColorRef cgColor(unsigned hex, float alpha = 1.0f) {
    return CGColorCreateSRGB(((hex >> 16) & 0xff) / 255.0, ((hex >> 8) & 0xff) / 255.0, (hex & 0xff) / 255.0, alpha);
}

// A CGBitmapContext whose memory we own; rows are stored top-down.
struct Canvas {
    Bitmap bmp;
    CGContextRef ctx = nullptr;
    Canvas(int w, int h) {
        bmp.width = std::max(w, 1);
        bmp.height = std::max(h, 1);
        bmp.pixels.assign(size_t(bmp.width) * bmp.height * 4, 0);
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        ctx = CGBitmapContextCreate(bmp.pixels.data(), bmp.width, bmp.height, 8, bmp.width * 4, cs,
                                    uint32_t(kCGImageAlphaPremultipliedLast) | uint32_t(kCGBitmapByteOrder32Big));
        CGColorSpaceRelease(cs);
        CGContextSetShouldAntialias(ctx, true);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    }
    ~Canvas() { CGContextRelease(ctx); }
    template <typename F> void withAppKit(F&& f) {
        NSGraphicsContext* g = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
        [NSGraphicsContext saveGraphicsState];
        [NSGraphicsContext setCurrentContext:g];
        f();
        [NSGraphicsContext restoreGraphicsState];
    }
    Bitmap take() { CGContextFlush(ctx); return std::move(bmp); }
};

NSImage* symbolImage(std::string const& name, float pointSize, int weight) {
    NSImage* img = [NSImage imageWithSystemSymbolName:[NSString stringWithUTF8String:name.c_str()]
                             accessibilityDescription:nil];
    if (!img) return nil;
    NSImageSymbolConfiguration* cfg =
        [NSImageSymbolConfiguration configurationWithPointSize:pointSize weight:toNSWeight(weight)];
    return [img imageWithSymbolConfiguration:cfg];
}

// Draws `img` (a template symbol) into rect, coloured by the current fill via source-in.
void drawTintedSymbol(Canvas& cv, NSImage* img, CGRect r, CGColorRef color) {
    // Render the template into its own layer so source-in only affects the symbol.
    CGContextBeginTransparencyLayer(cv.ctx, nullptr);
    cv.withAppKit([&] {
        [img drawInRect:NSRectFromCGRect(r) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
               fraction:1.0];
    });
    CGContextSetBlendMode(cv.ctx, kCGBlendModeSourceIn);
    CGContextSetFillColorWithColor(cv.ctx, color);
    CGContextFillRect(cv.ctx, r);
    CGContextSetBlendMode(cv.ctx, kCGBlendModeNormal);
    CGContextEndTransparencyLayer(cv.ctx);
}

CGRect fitRect(NSSize s, CGRect box) {
    float k = std::min(box.size.width / s.width, box.size.height / s.height);
    float w = s.width * k, h = s.height * k;
    return CGRectMake(CGRectGetMidX(box) - w * 0.5, CGRectGetMidY(box) - h * 0.5, w, h);
}

CGPathRef shapePath(IconShape shape, CGRect r) {
    CGMutablePathRef p = CGPathCreateMutable();
    float cx = CGRectGetMidX(r), cy = CGRectGetMidY(r), s = r.size.width;
    switch (shape) {
        case IconShape::RoundedSquare:
        case IconShape::Bare:
            CGPathAddRoundedRect(p, nullptr, r, s * 0.23, s * 0.23);
            break;
        case IconShape::Circle:
            CGPathAddEllipseInRect(p, nullptr, r);
            break;
        case IconShape::Hexagon: {
            // rounded hexagon: polygon with arcs at the corners
            float R = s * 0.5f, rr = s * 0.09f;
            CGPoint pts[6];
            for (int i = 0; i < 6; ++i) {
                float a = float(M_PI) / 6.0f + i * float(M_PI) / 3.0f;
                pts[i] = CGPointMake(cx + R * std::cos(a), cy + R * std::sin(a));
            }
            CGPoint mid = CGPointMake((pts[5].x + pts[0].x) * 0.5, (pts[5].y + pts[0].y) * 0.5);
            CGPathMoveToPoint(p, nullptr, mid.x, mid.y);
            for (int i = 0; i < 6; ++i) {
                CGPoint a = pts[i], b = pts[(i + 1) % 6];
                CGPathAddArcToPoint(p, nullptr, a.x, a.y, b.x, b.y, rr);
            }
            CGPathCloseSubpath(p);
            break;
        }
        case IconShape::Squircle: {
            const int n = 96;
            for (int i = 0; i <= n; ++i) {
                float t = float(i) / n * 2.0f * float(M_PI);
                float c = std::cos(t), sn = std::sin(t);
                float x = std::copysign(std::pow(std::abs(c), 2.0f / 5.0f), c);
                float y = std::copysign(std::pow(std::abs(sn), 2.0f / 5.0f), sn);
                if (i == 0) CGPathMoveToPoint(p, nullptr, cx + x * s * 0.5, cy + y * s * 0.5);
                else CGPathAddLineToPoint(p, nullptr, cx + x * s * 0.5, cy + y * s * 0.5);
            }
            CGPathCloseSubpath(p);
            break;
        }
        case IconShape::Diamond: {
            float h = s * 0.36f;
            CGRect sq = CGRectMake(-h, -h, 2 * h, 2 * h);
            CGAffineTransform t = CGAffineTransformMakeTranslation(cx, cy);
            t = CGAffineTransformRotate(t, float(M_PI) / 4.0f);
            CGPathAddRoundedRect(p, &t, sq, h * 0.38f, h * 0.38f);
            break;
        }
    }
    return p;
}

void fillGradient(CGContextRef ctx, CGRect r, unsigned top, unsigned bottom) {
    CGColorRef c0 = cgColor(top), c1 = cgColor(bottom);
    CFArrayRef colors = (__bridge CFArrayRef) @[ (__bridge id)c0, (__bridge id)c1 ];
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGGradientRef g = CGGradientCreateWithColors(cs, colors, nullptr);
    CGContextDrawLinearGradient(ctx, g, CGPointMake(CGRectGetMidX(r), CGRectGetMaxY(r)),
                                CGPointMake(CGRectGetMidX(r), CGRectGetMinY(r)), 0);
    CGGradientRelease(g);
    CGColorSpaceRelease(cs);
    CGColorRelease(c0);
    CGColorRelease(c1);
}

class MacRasterizer final : public Rasterizer {
public:
    Bitmap text(std::string const& utf8, TextStyle const& style, float scale) override {
        @autoreleasepool {
            NSFont* font = style.monospacedDigits
                ? [NSFont monospacedDigitSystemFontOfSize:style.size weight:toNSWeight(style.weight)]
                : [NSFont systemFontOfSize:style.size weight:toNSWeight(style.weight)];
            NSDictionary* attrs = @{ NSFontAttributeName : font,
                                     NSForegroundColorAttributeName : toNSColor(style.color) };
            NSAttributedString* s =
                [[NSAttributedString alloc] initWithString:[NSString stringWithUTF8String:utf8.c_str()]
                                                attributes:attrs];
            NSSize sz = [s size];
            const float px = 2.0f + style.padX, py = 2.0f + style.padY;
            float W = sz.width + px * 2, H = sz.height + py * 2;
            Canvas cv(int(std::ceil(W * scale)), int(std::ceil(H * scale)));
            CGContextScaleCTM(cv.ctx, scale, scale);
            if (style.background.a > 0.0f) {
                CGRect r = CGRectInset(CGRectMake(0, 0, W, H), 1.0, 1.0);
                float rad = std::min(float(r.size.height) * 0.5f, 10.0f);
                CGPathRef path = CGPathCreateWithRoundedRect(r, rad, rad, nullptr);
                CGColorRef bg = CGColorCreateSRGB(style.background.r, style.background.g, style.background.b,
                                                  style.background.a);
                CGContextAddPath(cv.ctx, path);
                CGContextSetFillColorWithColor(cv.ctx, bg);
                CGContextFillPath(cv.ctx);
                CGColorRelease(bg);
                CGPathRelease(path);
            }
            cv.withAppKit([&] { [s drawAtPoint:NSMakePoint(px, py)]; });
            return cv.take();
        }
    }

    Bitmap symbol(std::string const& name, float pointSize, int weight, RGBA color, float scale) override {
        @autoreleasepool {
            if (name == "bluetooth") {
                int side = int(std::ceil((pointSize + 5) * scale));
                Canvas cv(side, side);
                CGContextScaleCTM(cv.ctx, side / 18.0, side / 18.0);
                CGContextSetRGBStrokeColor(cv.ctx, color.r, color.g, color.b, color.a);
                CGContextSetLineWidth(cv.ctx, 1.5);
                CGPoint points[] = { {5,5}, {13,12.5}, {9,16}, {9,2}, {13,5.5}, {5,13} };
                CGContextAddLines(cv.ctx, points, 6);
                CGContextStrokePath(cv.ctx);
                return cv.take();
            }
            NSImage* img = symbolImage(name, pointSize, weight);
            if (!img) return {};
            NSSize sz = img.size;
            const float pad = 2.0f;
            Canvas cv(int(std::ceil((sz.width + pad * 2) * scale)), int(std::ceil((sz.height + pad * 2) * scale)));
            CGColorRef c = CGColorCreateSRGB(color.r, color.g, color.b, color.a);
            drawTintedSymbol(cv, img,
                             CGRectMake(pad * scale, pad * scale, sz.width * scale, sz.height * scale), c);
            CGColorRelease(c);
            return cv.take();
        }
    }

    Bitmap appIcon(AppInfo const& app, int px) override {
        @autoreleasepool {
            if (Bitmap real = installedIcon(app.iconPath, px); !real.empty()) return real;
            Canvas cv(px, px);
            CGContextRef ctx = cv.ctx;
            float s = float(px);
            CGRect body = CGRectInset(CGRectMake(0, 0, s, s), s * 0.03f, s * 0.03f);
            NSImage* sym = symbolImage(app.symbol, s * 0.42f, 600);

            if (app.shape == IconShape::Bare) {
                // The symbol itself is the icon: gradient-filled glyph with a soft drop shadow.
                if (sym) {
                    CGRect r = fitRect(sym.size, CGRectInset(body, s * 0.02f, s * 0.02f));
                    CGColorRef sh = cgColor(0x000000, 0.28f);
                    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -s * 0.02f), s * 0.03f, sh);
                    CGContextBeginTransparencyLayer(ctx, nullptr);
                    cv.withAppKit([&] {
                        [sym drawInRect:NSRectFromCGRect(r) fromRect:NSZeroRect
                              operation:NSCompositingOperationSourceOver fraction:1.0];
                    });
                    CGContextSetBlendMode(ctx, kCGBlendModeSourceIn);
                    fillGradient(ctx, r, app.colorA, app.colorB);
                    CGContextSetBlendMode(ctx, kCGBlendModeNormal);
                    CGContextEndTransparencyLayer(ctx);
                    CGColorRelease(sh);
                }
                return cv.take();
            }

            CGPathRef path = shapePath(app.shape, body);
            // gradient body
            CGContextSaveGState(ctx);
            CGContextAddPath(ctx, path);
            CGContextClip(ctx);
            fillGradient(ctx, body, app.colorA, app.colorB);
            // glossy top sheen
            CGColorRef g0 = cgColor(0xffffff, 0.38f), g1 = cgColor(0xffffff, 0.0f);
            CFArrayRef gc = (__bridge CFArrayRef) @[ (__bridge id)g0, (__bridge id)g1 ];
            CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            CGGradientRef gloss = CGGradientCreateWithColors(cs, gc, nullptr);
            CGContextDrawLinearGradient(ctx, gloss, CGPointMake(0, CGRectGetMaxY(body)),
                                        CGPointMake(0, CGRectGetMidY(body)), 0);
            CGGradientRelease(gloss);
            CGColorSpaceRelease(cs);
            CGColorRelease(g0);
            CGColorRelease(g1);
            CGContextRestoreGState(ctx);

            // hairline rim
            CGColorRef rim = cgColor(0xffffff, 0.45f);
            CGContextAddPath(ctx, path);
            CGContextSetStrokeColorWithColor(ctx, rim);
            CGContextSetLineWidth(ctx, s * 0.012f);
            CGContextStrokePath(ctx);
            CGColorRelease(rim);
            CGPathRelease(path);

            // white glyph with a soft shadow
            if (sym) {
                CGRect r = fitRect(sym.size, CGRectInset(body, body.size.width * 0.24f, body.size.height * 0.24f));
                CGColorRef sh = cgColor(0x000000, 0.25f);
                CGContextSetShadowWithColor(ctx, CGSizeMake(0, -s * 0.012f), s * 0.025f, sh);
                CGColorRef white = cgColor(0xffffff);
                drawTintedSymbol(cv, sym, r, white);
                CGColorRelease(white);
                CGColorRelease(sh);
            }
            return cv.take();
        }
    }

    Bitmap appContent(AppContentSpec const& spec) override { return drawMockApp(spec); }
    Bitmap titleStrip(std::string const& title, int width, int height, float scale, bool dark) override {
        return drawTitleStrip(title, width, height, scale, dark);
    }

    Bitmap image(std::string const& path, int maxPx) override {
        NSImage* img = [[NSImage alloc] initWithContentsOfFile:[NSString stringWithUTF8String:path.c_str()]];
        if (!img) return {};
        NSBitmapImageRep* rep = nil;
        for (NSImageRep* r in img.representations)
            if ([r isKindOfClass:[NSBitmapImageRep class]]) { rep = (NSBitmapImageRep*)r; break; }
        int w = rep ? int(rep.pixelsWide) : int(img.size.width), h = rep ? int(rep.pixelsHigh) : int(img.size.height);
        if (w <= 0 || h <= 0) return {};
        float k = std::min(1.0f, float(maxPx) / float(std::max(w, h)));
        Canvas cv(std::max(1, int(w * k)), std::max(1, int(h * k)));
        cv.withAppKit([&] {
            [img drawInRect:NSMakeRect(0, 0, cv.bmp.width, cv.bmp.height) fromRect:NSZeroRect
                  operation:NSCompositingOperationCopy fraction:1.0];
        });
        return cv.take();
    }

    // The app's own icon, as Finder and the Dock show it.
    Bitmap installedIcon(std::string const& path, int px) {
        if (path.empty()) return {};
        NSImage* img = nil;
        bool bundle = true;
        if (path == "@trash") {
            img = [NSImage imageNamed:NSImageNameTrashEmpty];
        } else {
            NSString* p = [NSString stringWithUTF8String:path.c_str()];
            if (![[NSFileManager defaultManager] fileExistsAtPath:p]) return {};
            NSString* ext = p.pathExtension.lowercaseString;
            if ([ext isEqualToString:@"svg"] || [ext isEqualToString:@"png"]) {
                img = [[NSImage alloc] initWithContentsOfFile:p];   // an icon-theme image
                bundle = false;
            } else {
                img = [[NSWorkspace sharedWorkspace] iconForFile:p];  // an .app bundle's icon
            }
        }
        if (!img) return {};
        Canvas cv(px, px);
        // macOS bundle icons carry ~10% transparent margin; enlarge a little so they fill the
        // cube. Theme icons are drawn edge to edge already.
        float grow = bundle ? px * 0.06f : 0.0f;
        CGRect r = CGRectMake(-grow, -grow, px + 2 * grow, px + 2 * grow);
        cv.withAppKit([&] {
            [img drawInRect:NSRectFromCGRect(r) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
                   fraction:1.0];
        });
        return cv.take();
    }

    bool writePng(std::string const& path, int w, int h, uint8_t const* rgba) override {
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CFDataRef data = CFDataCreate(nullptr, rgba, CFIndex(w) * h * 4);
        CGDataProviderRef prov = CGDataProviderCreateWithCFData(data);
        CGImageRef img = CGImageCreate(w, h, 8, 32, w * 4, cs, CGBitmapInfo(uint32_t(kCGImageAlphaNoneSkipLast) | uint32_t(kCGBitmapByteOrder32Big)),
                                       prov, nullptr, false, kCGRenderingIntentDefault);
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        CGImageDestinationRef dst =
            CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, nullptr);
        bool ok = false;
        if (dst) {
            CGImageDestinationAddImage(dst, img, nullptr);
            ok = CGImageDestinationFinalize(dst);
            CFRelease(dst);
        }
        CGImageRelease(img);
        CGDataProviderRelease(prov);
        CFRelease(data);
        CGColorSpaceRelease(cs);
        return ok;
    }
};

} // namespace

std::unique_ptr<Rasterizer> createMacRasterizer() { return std::make_unique<MacRasterizer>(); }

} // namespace fd
