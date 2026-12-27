/// Writes view/models.bin, the only asset of the 3D view.
///   build_models <output file>
#include "others.hpp"

#include <fstream>

using namespace miles::view;
using namespace miles::view::build;

int main(int argc, char** argv) {
    if (argc != 2) { std::fprintf(stderr, "usage: build_models <output file>\n"); return 2; }
    ModelFile file;
    const auto model = [&file](ModelId id) -> Model& { return file.models[static_cast<size_t>(id)]; };
    model(ModelId::OWN)        = ownCar();
    model(ModelId::CAR)        = neutralCar();
    model(ModelId::VAN)        = neutralVan();
    model(ModelId::TRUCK)      = truck();
    model(ModelId::BUS)        = bus();
    model(ModelId::MOTORCYCLE) = motorcycle();
    model(ModelId::BICYCLE)    = bicycle();
    model(ModelId::PERSON)     = person();
    const std::vector<uint8_t> data = writeModels(file);
    std::ofstream out(argv[1], std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    std::printf("%zu bytes\n", data.size());
    return out ? 0 : 1;
}
