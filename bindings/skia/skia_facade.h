#ifndef OSKEL_BINDINGS_SKIA_FACADE_H
#define OSKEL_BINDINGS_SKIA_FACADE_H

// The only hand-written C++ in the Skia bridge. Everything else is generated
// from skia.oskelbind. Keep this header free of state: the generator owns the
// thunks and the Oskel classes.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkFontScanner.h"
#include "include/core/SkColor.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkMilestone.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkRRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradient.h"

#if defined(_WIN32)
// The DirectWrite font manager needs COM on the calling thread, and `ole32` is
// where `CoInitializeEx` lives.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include "include/ports/SkTypeface_win.h"
#elif defined(__APPLE__)
#include "include/ports/SkFontMgr_mac_ct.h"
#else
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#endif

namespace skia_bridge {

// The platform font manager. A missing manager is not fatal: every caller
// falls back to `SkTypeface::MakeEmpty()`, so a frame still paints.
inline sk_sp<SkFontMgr> fontManager() {
  static const sk_sp<SkFontMgr> manager = [] {
#if defined(_WIN32)
    // The shim is loaded into a host that never initializes COM, and
    // `DWriteCreateFactory` refuses a thread that has not: the manager comes
    // back null, `SkTypeface::MakeEmpty()` takes over and every measurement
    // reads 0 while drawing still works. Initializing the apartment here makes
    // the manager real; an already-initialized thread keeps its own model.
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    sk_sp<SkFontMgr> created = SkFontMgr_New_DirectWrite();
    if (created == nullptr) {
      // The vcpkg port can be built without the DirectWrite manager (its
      // `core` feature drops the port's defaults). GDI is compiled on every
      // Windows target and reads the same installed faces, so text keeps a
      // non-zero advance instead of falling back to an empty typeface.
      created = SkFontMgr_New_GDI();
    }
    return created;
#elif defined(__APPLE__)
    return SkFontMgr_New_CoreText(nullptr);
#else
    return SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType());
#endif
  }();
  return manager;
}

// Modern Skia leaves a default-constructed `SkFont` without a typeface, so a
// drawString call would render nothing. The platform font manager supplies the
// default family once; every Font and measureText call shares it.
inline sk_sp<SkTypeface> defaultTypeface() {
  static const sk_sp<SkTypeface> typeface = [] {
    sk_sp<SkFontMgr> manager = fontManager();
    if (manager == nullptr) {
      return SkTypeface::MakeEmpty();
    }
#if defined(_WIN32)
    // DirectWrite's `onMatchFamily` returns null for a null family name, so
    // `matchFamilyStyle(nullptr, ...)` never reaches the default family the
    // way fontconfig and CoreText do. Try the Windows UI face first, then the
    // compatibility face every installation carries.
    const char* families[] = {"Segoe UI", "Arial"};
    for (const char* family : families) {
      sk_sp<SkTypeface> match = manager->matchFamilyStyle(family, SkFontStyle());
      if (match != nullptr) {
        return match;
      }
    }
    return SkTypeface::MakeEmpty();
#else
    sk_sp<SkTypeface> match = manager->matchFamilyStyle(nullptr, SkFontStyle());
    return match != nullptr ? match : SkTypeface::MakeEmpty();
#endif
  }();
  return typeface;
}

struct Font {
  SkFont font;

  Font() { font.setTypeface(defaultTypeface()); }
  void setSize(float size) { font.setSize(size); }
  bool setStyle(const char* family, const char* file, int weight);

  bool setFamily(const char* family) {
    if (family == nullptr || family[0] == '\0') {
      font.setTypeface(defaultTypeface());
      return false;
    }
    sk_sp<SkFontMgr> manager = fontManager();
    sk_sp<SkTypeface> match =
        manager != nullptr ? manager->matchFamilyStyle(family, SkFontStyle()) : nullptr;
    if (match == nullptr) {
      font.setTypeface(defaultTypeface());
      return false;
    }
    font.setTypeface(match);
    return true;
  }

  bool setFile(const char* path) {
    if (path == nullptr || path[0] == '\0') {
      font.setTypeface(defaultTypeface());
      return false;
    }
    sk_sp<SkFontMgr> manager = fontManager();
    sk_sp<SkTypeface> typeface = manager != nullptr ? manager->makeFromFile(path) : nullptr;
    if (typeface == nullptr) {
      font.setTypeface(defaultTypeface());
      return false;
    }
    font.setTypeface(typeface);
    return true;
  }
};

inline sk_sp<SkSurface> makeRaster(int width, int height) {
#if SK_MILESTONE >= 115
  return SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
#else
  return SkSurface::MakeRasterN32Premul(width, height);
#endif
}

inline void drawText(SkCanvas* canvas, const char* text, float x, float y,
                     const Font& font, const SkPaint& paint) {
  if (canvas == nullptr || text == nullptr) {
    return;
  }
  canvas->drawString(text, x, y, font.font, paint);
}

// A rectangle with one radius applied to the corners `corners` selects: bit 0
// top-left, bit 1 top-right, bit 2 bottom-right, bit 3 bottom-left. A clear bit
// squares that corner, which is how a tab, an accordion header or a drawer's
// inner edge gets its shape.
inline SkRRect roundedRect(const SkRect& rect, float radius, int corners) {
  const float limit = std::min(rect.width(), rect.height()) / 2.0f;
  const float r = std::max(0.0f, std::min(radius, limit));
  SkVector radii[4];
  for (int i = 0; i < 4; ++i) {
    const bool on = (corners & (1 << i)) != 0;
    radii[i].set(on ? r : 0.0f, on ? r : 0.0f);
  }
  SkRRect rrect;
  rrect.setRectRadii(rect, radii);
  return rrect;
}

inline SkRRect roundedRect(float x, float y, float w, float h, float radius, int corners) {
  return roundedRect(SkRect::MakeXYWH(x, y, w, h), radius, corners);
}

inline void fillRoundRectStyled(SkCanvas* canvas, float x, float y, float w, float h, float radius,
                                int corners, const SkPaint& paint) {
  if (canvas == nullptr || w <= 0.0f || h <= 0.0f) {
    return;
  }
  canvas->drawRRect(roundedRect(x, y, w, h, radius, corners), paint);
}

// A two-stop linear fill over `rect`. `vertical` runs top to bottom;
// otherwise left to right.
inline void fillGradientRect(SkCanvas* canvas, const SkRect& rect, float radius, int corners,
                             uint32_t from, uint32_t to, bool vertical) {
  if (canvas == nullptr || rect.width() <= 0.0f || rect.height() <= 0.0f) {
    return;
  }
  const SkPoint points[2] = {
      SkPoint::Make(rect.fLeft, rect.fTop),
      vertical ? SkPoint::Make(rect.fLeft, rect.fBottom) : SkPoint::Make(rect.fRight, rect.fTop),
  };
  // The pinned Skia has no `SkGradientShader`: a two-stop fill is the modern
  // `SkShaders::LinearGradient` over a `SkGradient` description. The interpolation
  // is premul, which is what the legacy `MakeLinear` did.
  const SkColor4f colors[2] = {SkColor4f::FromColor(from), SkColor4f::FromColor(to)};
  SkGradient::Interpolation interpolation;
  interpolation.fInPremul = SkGradient::Interpolation::InPremul::kYes;
  const SkGradient gradient(SkGradient::Colors(SkSpan<const SkColor4f>(colors), SkTileMode::kClamp),
                            interpolation);
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setShader(SkShaders::LinearGradient(points, gradient));
  canvas->drawRRect(roundedRect(rect, radius, corners), paint);
}

// A blurred copy of `rect`, offset `dy` down. The blur is a normal-style mask
// filter; `blur` is the visual radius, so the sigma is half of it.
inline void drawShadow(SkCanvas* canvas, const SkRect& rect, float radius, int corners, float blur,
                       float dy, uint32_t color) {
  if (canvas == nullptr || rect.width() <= 0.0f || rect.height() <= 0.0f) {
    return;
  }
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setColor(color);
  paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, std::max(0.1f, blur / 2.0f)));
  canvas->save();
  canvas->translate(0.0f, dy);
  canvas->drawRRect(roundedRect(rect, radius, corners), paint);
  canvas->restore();
}

inline void clipRoundRect(SkCanvas* canvas, float x, float y, float w, float h, float radius,
                          int corners) {
  if (canvas == nullptr) {
    return;
  }
  canvas->clipRRect(roundedRect(x, y, w, h, radius, corners), true);
}

// Draws `text` one code point at a time, advancing by the glyph's own width
// plus `spacing`. A zero spacing is the single `drawString` call.
inline void drawTextSpaced(SkCanvas* canvas, const char* text, float x, float y, float spacing,
                           const Font& font, const SkPaint& paint) {
  if (canvas == nullptr || text == nullptr) {
    return;
  }
  if (spacing == 0.0f) {
    canvas->drawString(text, x, y, font.font, paint);
    return;
  }
  float cursor = x;
  for (const char* p = text; *p != '\0';) {
    const unsigned char lead = static_cast<unsigned char>(*p);
    int length = 1;
    if (lead >= 0xF0) {
      length = 4;
    } else if (lead >= 0xE0) {
      length = 3;
    } else if (lead >= 0xC0) {
      length = 2;
    }
    char glyph[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < length && p[i] != '\0'; ++i) {
      glyph[i] = p[i];
    }
    canvas->drawString(glyph, cursor, y, font.font, paint);
    cursor += font.font.measureText(glyph, std::strlen(glyph), SkTextEncoding::kUTF8) + spacing;
    p += std::strlen(glyph);
  }
}

// The typeface for a family or file at a weight. A missing family or file
// falls back to the default face, so a layout never fails on a host without
// the font.
inline sk_sp<SkTypeface> matchTypeface(const char* family, const char* file, int weight) {
  sk_sp<SkFontMgr> manager = fontManager();
  if (file != nullptr && file[0] != '\0') {
    sk_sp<SkTypeface> typeface = manager != nullptr ? manager->makeFromFile(file) : nullptr;
    if (typeface != nullptr) {
      return typeface;
    }
  }
  const SkFontStyle style(std::max(100, std::min(900, weight)), SkFontStyle::kNormal_Width,
                          SkFontStyle::kUpright_Slant);
  if (manager == nullptr) {
    return defaultTypeface();
  }
  if (family != nullptr && family[0] != '\0') {
    sk_sp<SkTypeface> match = manager->matchFamilyStyle(family, style);
    if (match != nullptr) {
      return match;
    }
  }
  sk_sp<SkTypeface> match = manager->matchFamilyStyle(nullptr, style);
  return match != nullptr ? match : defaultTypeface();
}

inline float measureTextStyled(const char* text, float size, int weight, const char* family,
                               const char* file) {
  if (text == nullptr) {
    return 0.0f;
  }
  Font font;
  font.font.setTypeface(matchTypeface(family, file, weight));
  font.setSize(size);
  return font.font.measureText(text, std::strlen(text), SkTextEncoding::kUTF8);
}

inline bool Font::setStyle(const char* family, const char* file, int weight) {
  font.setTypeface(matchTypeface(family, file, weight));
  return true;
}

inline void drawTextStyled(SkCanvas* canvas, const char* text, float x, float y, const Font& font,
                           float spacing, const SkPaint& paint) {
  if (canvas == nullptr || text == nullptr) {
    return;
  }
  drawTextSpaced(canvas, text, x, y, spacing, font, paint);
}

inline sk_sp<SkImage> loadImage(const char* path) {
  if (path == nullptr || path[0] == '\0') {
    return nullptr;
  }
  sk_sp<SkData> data = SkData::MakeFromFileName(path);
  if (data == nullptr) {
    return nullptr;
  }
  return SkImages::DeferredFromEncodedData(data);
}

inline void setStroke(SkPaint* paint, float width) {
  paint->setStyle(SkPaint::kStroke_Style);
  paint->setStrokeWidth(width);
  paint->setStrokeCap(SkPaint::kRound_Cap);
  paint->setStrokeJoin(SkPaint::kRound_Join);
}

inline void drawLine(SkCanvas* canvas, float x1, float y1, float x2, float y2,
                     const SkPaint& paint) {
  canvas->drawLine(x1, y1, x2, y2, paint);
}

inline void drawImage(SkCanvas* canvas, SkImage* image, float x, float y, float w, float h,
                      const SkPaint& paint) {
  if (canvas == nullptr || image == nullptr || w <= 0.0f || h <= 0.0f) {
    return;
  }
  canvas->drawImageRect(image, SkRect::MakeXYWH(x, y, w, h), SkSamplingOptions(), &paint);
}

inline float measureTextFamily(const char* text, float size, const char* family, const char* file) {
  if (text == nullptr) {
    return 0.0f;
  }
  Font font;
  if (file != nullptr && file[0] != '\0') {
    font.setFile(file);
  } else if (family != nullptr && family[0] != '\0') {
    font.setFamily(family);
  }
  font.setSize(size);
  return font.font.measureText(text, std::strlen(text), SkTextEncoding::kUTF8);
}

inline float measureText(const char* text, float size) {
  return measureTextFamily(text, size, nullptr, nullptr);
}

inline uint32_t readPixel(SkImage* image, int x, int y) {
  if (image == nullptr) {
    return 0;
  }
  uint32_t pixel = 0;
  const SkImageInfo info =
      SkImageInfo::Make(1, 1, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
  if (!image->readPixels(info, &pixel, sizeof(pixel), x, y)) {
    return 0;
  }
  return pixel;
}

inline bool readPixels(SkImage* image, void* dst, int rowBytes) {
  if (image == nullptr || dst == nullptr || rowBytes <= 0) {
    return false;
  }
  const SkImageInfo info = SkImageInfo::Make(
      image->width(), image->height(), kBGRA_8888_SkColorType,
      kUnpremul_SkAlphaType);
  return image->readPixels(info, dst, static_cast<size_t>(rowBytes), 0, 0);
}

inline bool readPixelsRect(SkImage* image, void* dst, int rowBytes, int x,
                           int y, int w, int h) {
  if (image == nullptr || dst == nullptr || w <= 0 || h <= 0 ||
      rowBytes < w * 4 || x < 0 || y < 0 || x + w > image->width() ||
      y + h > image->height()) {
    return false;
  }
  const SkImageInfo info =
      SkImageInfo::Make(w, h, kBGRA_8888_SkColorType, kUnpremul_SkAlphaType);
  return image->readPixels(info, dst, static_cast<size_t>(rowBytes), x, y);
}

}  // namespace skia_bridge

#endif  // OSKEL_BINDINGS_SKIA_FACADE_H
