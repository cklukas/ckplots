// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <functional>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

#include <cworks/cancel_token.hpp>

#include "scene.hpp"

namespace cplot {

/// The fonts an SVG document carries (SvgRenderer::Options::embed_fonts):
/// the faces its text is set in, as `@font-face` rules, and the family list
/// each text element names. Finding, subsetting and encoding font files is
/// the host's part, supplied through set_svg_font_embedder.
class SvgFontEmbedding {
public:
    virtual ~SvgFontEmbedding() = default;
    /// True when the scene's text needs no face at all.
    virtual bool empty() const = 0;
    /// The `font-family` value of a text element.
    virtual std::string family_of(const TextItem& text) const = 0;
    /// The `<style>` element with the `@font-face` rules, written into the
    /// document's `<defs>`.
    virtual void write_style(std::ostream& out) const = 0;
};

/// Builds the font embedding for the text under `root`; family names take
/// `id_prefix` so several documents can share one page.
using SvgFontEmbedder =
    std::function<std::unique_ptr<SvgFontEmbedding>(const Group& root, const std::string& id_prefix)>;

/// Encodes a pixel picture as PNG bytes for a `data:image/png` URI. JPEG
/// pictures need no encoder: they are written as they are.
using SvgPixelEncoder =
    std::function<std::string(const RasterImage& image, const cworks::CancelToken* cancellation)>;

/// Install the process-wide font embedder and PNG encoder every SvgRenderer
/// uses. Without them, a document that asks for embedded fonts or holds a
/// pixel picture is refused with cplot::Error (Unsupported). Install them at
/// start-up, before rendering from other threads.
void set_svg_font_embedder(SvgFontEmbedder embedder);
void set_svg_pixel_encoder(SvgPixelEncoder encoder);
SvgFontEmbedder svg_font_embedder();
SvgPixelEncoder svg_pixel_encoder();

/// Whether following `href` would run a script, or open a document written
/// into the address itself, in the page that shows the picture: an address
/// with the scheme `javascript:`, `vbscript:` or `data:`, however it is
/// spelled — in any case, and with the white space and control characters a
/// browser skips. Diagram and chart text often comes from someone other than
/// the owner of the page, so these links are never written by default.
bool is_script_link(std::string_view href);

/// Renders a Scene into a deterministic, standalone SVG document.
/// No timestamps, no random IDs — identical scenes yield identical bytes.
class SvgRenderer {
public:
    struct Options {
        /// Prefix for every generated element id (e.g. `clipPath` ids). Empty
        /// keeps the historical bare ids; the ids of the title and the
        /// description then carry a checksum of the picture, so that two
        /// different pictures never share one. Set a unique
        /// prefix when several SVGs are inlined into one HTML document so their
        /// document-global ids cannot collide.
        std::string id_prefix{};
        /// Polled between scene items and while an embedded picture is
        /// encoded; a request throws the structured Cancelled error and no
        /// document is returned. Borrowed for each render call.
        const cworks::CancelToken* cancellation = nullptr;
        /// Carry the fonts the text is set in inside the document, so it
        /// looks the same wherever it is opened: every face the scene's
        /// text uses, reduced to the characters it sets, as an `@font-face`
        /// rule in the document's `<defs>`, and each text element naming
        /// those faces first (their family names take `id_prefix` too).
        /// A face whose licence forbids embedding or subsetting is refused
        /// with cplot::Error naming it. Off, text names its font family
        /// and the viewer's fonts set it.
        bool embed_fonts = false;
        /// Write links that is_script_link() names. Off, such a region gets
        /// no anchor and the rest of the picture is unchanged. Turn it on
        /// only for scenes whose text the host wrote itself.
        bool allow_script_links = false;
    };

    SvgRenderer() = default;
    explicit SvgRenderer(Options options) : options_(std::move(options)) {}

    std::string render(const Scene& scene) const;

private:
    Options options_;
};

} // namespace cplot
