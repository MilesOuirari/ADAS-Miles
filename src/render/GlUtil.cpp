#include "render/GlUtil.hpp"
#include "core/Logger.hpp"
#include "stb/stb_image.h"

#include <cstdlib>
#include <filesystem>
#include <vector>

namespace adas::render {

namespace {

const Logger& logger() {
    static const Logger log("Render");
    return log;
}

GLuint compile(GLenum type, const char* name, const char* src) {
    const GLuint id = glCreateShader(type);
    glShaderSource(id, 1, &src, nullptr);
    glCompileShader(id);
    GLint ok = GL_FALSE;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char info[2048] = {};
        glGetShaderInfoLog(id, sizeof(info), nullptr, info);
        logger().error(std::string("Shader '") + name + "' (" +
                       (type == GL_VERTEX_SHADER ? "vertex" : "fragment") + "): " + info);
        glDeleteShader(id);
        return 0;
    }
    return id;
}

std::filesystem::path findAssetRoot() {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
    if (const char* env = std::getenv("ADAS_ASSETS")) candidates.emplace_back(env);

    std::error_code ec;
    const fs::path exe = fs::read_symlink("/proc/self/exe", ec);   // empty on non-Linux
    if (!ec) {
        candidates.push_back(exe.parent_path() / "assets");
        candidates.push_back(exe.parent_path().parent_path() / "assets");
    }
    candidates.emplace_back("assets");
#ifdef ADAS_SOURCE_ASSETS
    candidates.emplace_back(ADAS_SOURCE_ASSETS);
#endif
    for (const auto& c : candidates) {
        if (fs::is_directory(c / "models", ec)) return fs::absolute(c, ec);
    }
    logger().error("assets/ directory not found — set ADAS_ASSETS to its path");
    return "assets";
}

} // namespace

bool Shader::build(const char* name, const char* vertex_src, const char* fragment_src) {
    const GLuint vs = compile(GL_VERTEX_SHADER, name, vertex_src);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, name, fragment_src);
    if (!vs || !fs) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return false;
    }
    if (id_) glDeleteProgram(id_);
    locations_.clear();
    id_ = glCreateProgram();
    glAttachShader(id_, vs);
    glAttachShader(id_, fs);
    glLinkProgram(id_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = GL_FALSE;
    glGetProgramiv(id_, GL_LINK_STATUS, &ok);
    if (!ok) {
        char info[2048] = {};
        glGetProgramInfoLog(id_, sizeof(info), nullptr, info);
        logger().error(std::string("Linking shader '") + name + "': " + info);
        return false;
    }
    return true;
}

GLint Shader::loc(const char* n) {
    const auto it = locations_.find(n);
    if (it != locations_.end()) return it->second;
    return locations_.emplace(n, glGetUniformLocation(id_, n)).first->second;
}

GLuint loadTexture(const std::string& path, bool nearest) {
    int w = 0, h = 0, channels = 0;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (!data) {
        logger().error("Cannot load texture " + path);
        return 0;
    }
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nearest ? GL_NEAREST : GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
    stbi_image_free(data);
    return id;
}

std::string assetPath(const std::string& relative) {
    static const std::filesystem::path root = findAssetRoot();
    return (root / relative).string();
}

} // namespace adas::render
