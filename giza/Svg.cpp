#include "Svg.h"
#include "ColorMapOptions.h"
#include "Giza.h"
#include "WebpOptions.h"
#include <cairo/cairo-pdf.h>
#include <cairo/cairo-ps.h>
#include <librsvg/rsvg.h>
#include <macgyver/Exception.h>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace
{

// Note: In RHEL6 fontconfig, pango, cairo combination was not thread safe
// The problem was fixed in RHEL7.

// ----------------------------------------------------------------------
/*!
 * \brief Create an RsvgHandle from an in-memory SVG string
 *
 * Large SVG inputs need RSVG_HANDLE_FLAG_UNLIMITED, since libxml2 rejects
 * documents over its 10/20 MB safety limits. The flag also lifts libxml2's
 * other safety limits, so it is used only for inputs that need it, and XML
 * entity declarations, which the generated SVGs never contain, are not
 * accepted at all.
 */
// ----------------------------------------------------------------------

// Owners of the cairo and rsvg objects, so that they are released also when an exception
// is thrown, for example when the request is cancelled

struct SurfaceDeleter
{
  void operator()(cairo_surface_t *theSurface) const { cairo_surface_destroy(theSurface); }
};

struct ContextDeleter
{
  void operator()(cairo_t *theContext) const { cairo_destroy(theContext); }
};

struct RsvgDeleter
{
  void operator()(RsvgHandle *theHandle) const { g_object_unref(theHandle); }
};

using SurfacePtr = std::unique_ptr<cairo_surface_t, SurfaceDeleter>;
using ContextPtr = std::unique_ptr<cairo_t, ContextDeleter>;
using RsvgPtr = std::unique_ptr<RsvgHandle, RsvgDeleter>;

RsvgPtr make_rsvg_handle(const std::string &svg)
{
  if (svg.find("<!ENTITY") != std::string::npos)
    throw Fmi::Exception(BCP, "SVG input with XML entity declarations is not supported");

  // libxml2's default limit for a single text node is 10 MB
  const std::size_t default_limit = 10 * 1000 * 1000;
  const auto flags = (svg.size() >= default_limit ? RSVG_HANDLE_FLAG_UNLIMITED : RSVG_HANDLE_FLAGS_NONE);

  const auto *indata = reinterpret_cast<const guint8 *>(svg.c_str());
  GInputStream *stream = g_memory_input_stream_new_from_data(indata, svg.size(), nullptr);
  RsvgPtr handle(rsvg_handle_new_from_stream_sync(stream, nullptr, flags, nullptr, nullptr));
  g_object_unref(stream);

  if (!handle)
    throw Fmi::Exception(BCP, "Failed to get rsvg handle on the SVG data");

  return handle;
}

// The SVG rendered on an ARGB image. The context is destroyed before the image.
struct ArgbImage
{
  SurfacePtr image;
  ContextPtr cr;
};

ArgbImage render_argb(const std::string &svg)
{
  auto handle = make_rsvg_handle(svg);

  RsvgDimensionData dimensions;
  rsvg_handle_get_dimensions(handle.get(), &dimensions);

  ArgbImage result;
  result.image.reset(
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, dimensions.width, dimensions.height));
  result.cr.reset(cairo_create(result.image.get()));
  rsvg_handle_render_cairo(handle.get(), result.cr.get());
  return result;
}

// ----------------------------------------------------------------------
/*!
 * \brief Data holder for generating raw image data
 */
// ----------------------------------------------------------------------

// Cairo callback for writing image chunks. No exception may pass through cairo.

cairo_status_t stream_to_buffer(void *closure, const unsigned char *data, unsigned int length)
{
  try
  {
    auto *buffer = reinterpret_cast<std::string *>(closure);
    buffer->append(reinterpret_cast<const char *>(data), length);
    return CAIRO_STATUS_SUCCESS;
  }
  catch (...)
  {
    return CAIRO_STATUS_NO_MEMORY;
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PDF/PS memory buffer
 */
// ----------------------------------------------------------------------

std::string svg_to_pdf_or_ps(const std::string &svg, bool ispdf)
{
  try
  {
    auto handle = make_rsvg_handle(svg);

    RsvgDimensionData dimensions;
    rsvg_handle_get_dimensions(handle.get(), &dimensions);

    // The surface writes the buffer when it is finished, which happens when both the
    // context and the surface are gone
    std::string buffer;
    {
      SurfacePtr image;
      if (ispdf)
        image.reset(cairo_pdf_surface_create_for_stream(
            stream_to_buffer, &buffer, dimensions.width, dimensions.height));
      else
      {
        image.reset(cairo_ps_surface_create_for_stream(
            stream_to_buffer, &buffer, dimensions.width, dimensions.height));
        // we always produce eps only
        cairo_ps_surface_set_eps(image.get(), 1);
      }

      ContextPtr cr(cairo_create(image.get()));
      rsvg_handle_render_cairo(handle.get(), cr.get());
    }

    return buffer;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}
}  // namespace

// ----------------------------------------------------------------------

namespace Giza
{
namespace Svg
{
// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PNG in memory
 */
// ----------------------------------------------------------------------

std::string towebp(const std::string &svg)
{
  try
  {
    ColorMapOptions options;
    return towebp(svg, options);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to WEBP in memory
 */
// ----------------------------------------------------------------------

std::string towebp(const std::string &svg, const ColorMapOptions &options)
{
  try
  {
    return towebp(svg, options, WebpOptions());
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to WEBP in memory with explicit encoder options
 */
// ----------------------------------------------------------------------

std::string towebp(const std::string &svg,
                   const ColorMapOptions &options,
                   const WebpOptions &webpOptions)
{
  try
  {
    const auto rendered = render_argb(svg);
    return Giza::towebp(rendered.image.get(), options, webpOptions);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Render SVG frames and convert to an animated WEBP in memory
 */
// ----------------------------------------------------------------------

std::string towebpanim(const std::vector<std::string> &svgs,
                       const std::vector<int> &durations,
                       int loop_count,
                       const ColorMapOptions &options,
                       const WebpOptions &webpOptions)
{
  try
  {
    std::vector<ArgbImage> rendered;
    rendered.reserve(svgs.size());
    std::vector<cairo_surface_t *> frames;
    frames.reserve(svgs.size());

    for (const auto &svg : svgs)
    {
      rendered.push_back(render_argb(svg));
      frames.push_back(rendered.back().image.get());
    }

    return Giza::towebpanim(frames, durations, loop_count, options, webpOptions);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PNG in memory
 */
// ----------------------------------------------------------------------

std::string topng(const std::string &svg)
{
  try
  {
    ColorMapOptions options;
    return topng(svg, options);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PNG in memory
 */
// ----------------------------------------------------------------------

std::string topng(const std::string &svg, const ColorMapOptions &options)
{
  try
  {
    const auto rendered = render_argb(svg);
    return Giza::topng(rendered.image.get(), options);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PNG in memory
 */
// ----------------------------------------------------------------------

uint *toargb(const std::string &svg)
{
  try
  {
    ColorMapOptions options;
    return toargb(svg, options);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PNG in memory
 */
// ----------------------------------------------------------------------

uint *toargb(const std::string &svg, const ColorMapOptions &options)
{
  try
  {
    const auto rendered = render_argb(svg);
    return Giza::toargb(rendered.image.get(), options);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PDF in memory
 */
// ----------------------------------------------------------------------

std::string topdf(const std::string &svg)
{
  try
  {
    return svg_to_pdf_or_ps(svg, true);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}
// ----------------------------------------------------------------------
/*!
 * \brief Convert SVG to PS in memory
 */
// ----------------------------------------------------------------------

std::string tops(const std::string &svg)
{
  try
  {
    return svg_to_pdf_or_ps(svg, false);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}
}  // namespace Svg
}  // namespace Giza
