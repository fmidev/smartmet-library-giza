#include "ColorMapper.h"
#include "ColorTypes.h"
#include "Palette.h"
#include <regression/tframe.h>
#include <cairo.h>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

using namespace std;

std::string hexcolor(Giza::Color color)
{
  std::ostringstream out;
  out << '#' << std::hex << std::setfill('0') << std::setw(8) << color;
  return out.str();
}

namespace Tests
{
// ----------------------------------------------------------------------

void palette()
{
  // We expect this to produce 135 colours
  std::string infile = "input/quantize1.png";
  auto* image = cairo_image_surface_create_from_png(infile.c_str());
  Giza::ColorMapper mapper;
  mapper.reduce(image);

  // Actual test begins

  Giza::Palette palette(mapper.palette());

  cairo_surface_destroy(image);

  if (palette.size() < 135 || palette.size() > 136)
    TEST_FAILED(
        ("Expected to built a palette of size 135 or 136. Got " + std::to_string(palette.size()))
            .c_str());

#if 0
	for(std::size_t i=0; i<palette.size(); i++)
	  std::cout << i << " : " << hexcolor(palette.color(i)) << std::endl;
#endif

  // The palette is ordered by descending use count, so index 0 is the most used
  // color. This ordering is deterministic.
  if (palette.color(0) != 0xfff5b400)
    TEST_FAILED("Color 0 should be the most used color #fff5b400, not " +
                hexcolor(palette.color(0)));

  TEST_PASSED();
}

// Test driver
class tests : public tframe::tests
{
  // Overridden message separator
  virtual const char* error_message_prefix() const { return "\n\t"; }
  // Main test suite
  void test() { TEST(palette); }
};  // class tests

}  // namespace Tests

int main(void)
{
  cout << endl << "Palette tester" << endl << "==============" << endl;
  Tests::tests t;
  return t.run();
}
