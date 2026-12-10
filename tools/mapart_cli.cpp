// mapart_cli picture output.mcstructure preview.png [width-in-maps height-in-maps [flat|staircase]]
#include "mapart.hpp"
#include <fstream>
#include <iostream>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "plutovg-stb-image-write.h"
#pragma GCC diagnostic pop

int main(int argc, char **argv) {
  using namespace bematica;
  mapart::Options options;
  if ((argc != 4 && argc != 6 && argc != 7) ||
      (argc >= 6 && (std::string_view(argv[4]).size() != 1 || argv[4][0] < '1' || argv[4][0] > '4' ||
                     std::string_view(argv[5]).size() != 1 || argv[5][0] < '1' || argv[5][0] > '4')) ||
      (argc == 7 && std::string_view(argv[6]) != "flat" && std::string_view(argv[6]) != "staircase")) {
    std::cerr << "Usage: mapart_cli picture output.mcstructure preview.png [mapsX mapsZ [flat|staircase]]\n";
    return 2;
  }
  if (argc >= 6) {
    options.mapsX = argv[4][0] - '0';
    options.mapsZ = argv[5][0] - '0';
  }
  options.staircase = argc == 7 && std::string_view(argv[6]) == "staircase";
  Image image;
  mapart::Result r;
  std::string error;
  if (!mapart::readPicture(argv[1], image, error) || !mapart::generate(image, options, r, error)) {
    std::cerr << error << '\n';
    return 1;
  }
  auto bytes = saveMcstructure(r.structure);
  std::ofstream out(argv[2], std::ios::binary);
  out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  out.close();
  if (!out || !stbi_write_png(argv[3], r.preview.w, r.preview.h, 4, r.preview.rgba.data(), r.preview.w * 4)) {
    std::cerr << "Could not write map art outputs\n";
    return 1;
  }
  std::cout << r.preview.w << " x " << r.preview.h << " pixels, " << r.structure.size[1] << " layers, "
            << r.materials.size() << " materials\n";
}
