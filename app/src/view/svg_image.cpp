//
// Created by fang on 2022/9/17.
//

#include "view/svg_image.hpp"
#include "utils/misc.hpp"
#include <borealis/core/cache_helper.hpp>
#include <fstream>
#include <sstream>

/// Replace the color the bundled icons are drawn with
static std::string tintIcon(std::string svg, const NVGcolor& tint) {
    const std::string from = "white";
    const std::string to = misc::colorHex(tint);
    for (size_t pos = 0; (pos = svg.find(from, pos)) != std::string::npos; pos += to.size()) svg.replace(pos, from.size(), to);
    return svg;
}

SVGImage::SVGImage() {
    // Attribute order matters: `color` must be declared before `svg` in XML
    this->registerColorXMLAttribute("color", [this](const NVGcolor value) { this->setTintColor(value); });

    this->registerFilePathXMLAttribute("svg", [this](const std::string& value) { this->setImageFromSVGFile(value); });

    // Let the texture cache handle texture deletion
    this->setFreeTexture(false);

    // Refresh the texture when the window size changes
    subscription = brls::Application::getWindowSizeChangedEvent()->subscribe([this]() {
        if (!filePath.empty()) {
            // Window resizing may happen during layout; redrawing here would re-enter invalidate() and crash, so defer to the next frame
            brls::sync([this]() {
                if (filePath.empty()) return;
                brls::Visibility v = getVisibility();
                this->setVisibility(brls::Visibility::VISIBLE);
                setImageFromSVGFile(filePath);
                this->setVisibility(v);
            });
        }
    });
}

/// Textures are keyed by resource path + color, so each tint keeps its own cache entry
static std::string tintCacheKey(const std::string& key, const NVGcolor& tint) {
    return key + misc::colorHex(tint);
}

void SVGImage::setTintColor(NVGcolor color) {
    brls::Image::setTintColor(color);
    if (filePath.empty()) return;
#ifdef USE_LIBROMFS
    if (filePath.rfind("@res/", 0) == 0) return this->setImageFromSVGRes(filePath.substr(5));
#endif
    this->setImageFromSVGFile(filePath);
}

void SVGImage::setImageFromSVGRes(const std::string& value) {
#ifdef USE_LIBROMFS
    filePath = "@res/" + value;
    auto cacheKey = tintCacheKey(filePath, this->tintColor);
    if (checkCache(cacheKey) > 0) return;
    auto& image = romfs::get(value);
    this->loadSVG(cacheKey, std::string((const char*)image.data(), image.size()));
#else
    this->setImageFromSVGFile(std::string(BRLS_RESOURCES) + value);
#endif
}

void SVGImage::setImageFromSVGFile(const std::string& value) {
    filePath = value;
#ifdef USE_LIBROMFS
    if (value.rfind("@res/", 0) == 0) return this->setImageFromSVGRes(value.substr(5));
#endif
    // Textures are keyed by resource path + color, so each tint keeps its own cache entry
    auto cacheKey = tintCacheKey(value, this->tintColor);
    if (checkCache(cacheKey) > 0) return;

    std::ifstream in(value, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    this->loadSVG(cacheKey, ss.str());
}

void SVGImage::setImageFromSVGString(const std::string& value) {
    // Content varies per call, so it cannot be cached under a fixed key; regenerate the texture
    this->document = lunasvg::Document::loadFromData(tintIcon(value, this->tintColor));
    if (this->document) {
        this->updateBitmap();
    } else {
        brls::Logger::error("setImageFromSVGString: cannot load svg image: {}", value);
    }
}

void SVGImage::updateBitmap() {
    if (!this->document) return;

    float width = this->getWidth() * brls::Application::windowScale;
    float height = this->getHeight() * brls::Application::windowScale;
    auto bitmap = this->document->renderToBitmap(width, height);
    bitmap.convertToRGBA();
    NVGcontext* vg = brls::Application::getNVGContext();
    int tex = nvgCreateImageRGBA(vg, bitmap.width(), bitmap.height(), 0, bitmap.data());
    if (tex <= 0) {
        brls::Logger::error("svg: {} update bitmap with texture 0.", filePath);
        return;
    }
    this->innerSetImage(tex);
}

void SVGImage::rotate(float value) { this->angle = value; }

SVGImage::~SVGImage() { brls::Application::getWindowSizeChangedEvent()->unsubscribe(subscription); }

brls::View* SVGImage::create() { return new SVGImage(); }

void SVGImage::draw(
    NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) {
    if (this->texture == 0) return;

    nvgSave(vg);
    float cx = width / 2, cy = height / 2;
    nvgTranslate(vg, x + cx, y + cy);
    nvgRotate(vg, this->angle);

    this->paint.xform[4] = -cx;
    this->paint.xform[5] = -cy;

    nvgBeginPath(vg);
    nvgRoundedRect(vg, -cx, -cy, width, height, getCornerRadius());
    nvgFillPaint(vg, a(this->paint));
    nvgFill(vg);

    nvgRestore(vg);
}

void SVGImage::loadSVG(const std::string& value, std::string svg) {
    this->document = lunasvg::Document::loadFromData(tintIcon(std::move(svg), this->tintColor));
    if (!this->document) {
        brls::Logger::error("cannot load svg image: {}", value);
        return;
    }
    this->updateBitmap();

    size_t tex = this->getTexture();
    if (tex > 0) {
        brls::Logger::verbose("cache svg: {} {}", value, tex);
        brls::TextureCache::instance().addCache(value, tex);
    } else {
        brls::Logger::error("svg got zero tex: {} {}", value, tex);
    }
}
