#ifndef ADAS_RENDER_GL_UTIL_HPP
#define ADAS_RENDER_GL_UTIL_HPP

/**
 * @file GlUtil.hpp
 * @brief Small RAII wrappers around the OpenGL objects both renderers need.
 */

#include <GL/glew.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <unordered_map>
#include <utility>

namespace adas::render {

/// Linked GLSL program with cached uniform locations.
class Shader {
public:
    Shader() = default;
    ~Shader() { if (id_) glDeleteProgram(id_); }
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    /// Compiles and links; logs the driver's message and returns false on error.
    bool build(const char* name, const char* vertex_src, const char* fragment_src);
    void use() const { glUseProgram(id_); }
    GLuint id() const { return id_; }

    void set(const char* n, int v)              { glUniform1i(loc(n), v); }
    void set(const char* n, float v)            { glUniform1f(loc(n), v); }
    void set(const char* n, const glm::vec2& v) { glUniform2fv(loc(n), 1, glm::value_ptr(v)); }
    void set(const char* n, const glm::vec3& v) { glUniform3fv(loc(n), 1, glm::value_ptr(v)); }
    void set(const char* n, const glm::vec4& v) { glUniform4fv(loc(n), 1, glm::value_ptr(v)); }
    void set(const char* n, const glm::mat3& m) { glUniformMatrix3fv(loc(n), 1, GL_FALSE, glm::value_ptr(m)); }
    void set(const char* n, const glm::mat4& m) { glUniformMatrix4fv(loc(n), 1, GL_FALSE, glm::value_ptr(m)); }

private:
    GLint loc(const char* n);
    GLuint id_ = 0;
    std::unordered_map<std::string, GLint> locations_;
};

/// Loads an image file into a mip-mapped 2D texture. Returns 0 (and logs) on failure.
GLuint loadTexture(const std::string& path, bool nearest = false);

/**
 * Absolute path of a file below assets/, independent of the working directory.
 * Search order: $ADAS_ASSETS, <exe>/assets, <exe>/../assets, ./assets, source tree.
 */
std::string assetPath(const std::string& relative);

} // namespace adas::render

#endif // ADAS_RENDER_GL_UTIL_HPP
