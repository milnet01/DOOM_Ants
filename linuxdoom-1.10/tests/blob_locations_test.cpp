// blob_locations_test.cpp — blob.vert declares three of the level mesh's vertex attributes
// itself rather than including formulas/mesh_vertex.glsl, whose other attributes it would
// leave unread. A location that moves there and not here feeds the blob stage the wrong data
// with no error, so this holds each of blob.vert's inputs to its twin.
#include "scrape_util.h"

#include <map>

// name -> "location type" for every "layout(location = N) in TYPE name;" in the file.
static std::map<std::string, std::string> vertex_inputs(const char* path)
{
    const std::string src = scrape_read_stripped(path);
    const std::regex decl("layout\\(location\\s*=\\s*(\\d+)\\)\\s*in\\s+(\\w+)\\s+(\\w+)\\s*;");
    std::map<std::string, std::string> in;
    for (std::sregex_iterator it(src.begin(), src.end(), decl), end; it != end; ++it)
        in[(*it)[3].str()] = (*it)[1].str() + " " + (*it)[2].str();
    return in;
}

int main()
{
    const auto mesh = vertex_inputs(DOOM_TESTS_ROOT "/shaders/formulas/mesh_vertex.glsl");
    const auto blob = vertex_inputs(DOOM_TESTS_ROOT "/shaders/blob.vert");

    check(!mesh.empty(), "mesh_vertex.glsl declares vertex inputs");
    check(!blob.empty(), "blob.vert declares vertex inputs");
    for (const auto& [name, at] : blob)
    {
        const auto twin = mesh.find(name);
        const std::string what = "blob.vert's " + name + " has mesh_vertex.glsl's location and type";
        check(twin != mesh.end() && twin->second == at, what.c_str());
    }

    return check_summary("blob_locations_test");
}
