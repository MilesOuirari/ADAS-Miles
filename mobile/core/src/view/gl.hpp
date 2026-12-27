#ifndef MILES_VIEW_GL_HPP
#define MILES_VIEW_GL_HPP

/**
 * @file gl.hpp
 * @brief Owners of OpenGL objects. forget() drops the names without a GL call,
 *        for the time after the context was lost.
 */

#include "math.hpp"
#include "models.hpp"

#include <GLES3/gl3.h>
#include <string>
#include <utility>

namespace miles::view {

/// One GL name; `Free` deletes it.
template <void (*Free)(GLuint)>
class Name {
public:
    Name() = default;
    ~Name() { reset(); }
    Name(const Name&) = delete;
    Name& operator=(const Name&) = delete;
    Name(Name&& o) noexcept : id_(std::exchange(o.id_, 0)) {}
    Name& operator=(Name&& o) noexcept { std::swap(id_, o.id_); return *this; }
    void   reset(GLuint id = 0) { if (id_) Free(id_); id_ = id; }
    void   forget() { id_ = 0; }
    GLuint id() const { return id_; }
    explicit operator bool() const { return id_ != 0; }
private:
    GLuint id_ = 0;
};
inline void freeBuffer(GLuint n)       { glDeleteBuffers(1, &n); }
inline void freeVertexArray(GLuint n)  { glDeleteVertexArrays(1, &n); }
inline void freeTexture(GLuint n)      { glDeleteTextures(1, &n); }
inline void freeFramebuffer(GLuint n)  { glDeleteFramebuffers(1, &n); }
inline void freeRenderbuffer(GLuint n) { glDeleteRenderbuffers(1, &n); }
inline void freeProgram(GLuint n)      { glDeleteProgram(n); }

using Buffer       = Name<freeBuffer>;
using VertexArray  = Name<freeVertexArray>;
using Texture      = Name<freeTexture>;
using Framebuffer  = Name<freeFramebuffer>;
using Renderbuffer = Name<freeRenderbuffer>;
using ProgramName  = Name<freeProgram>;

class Program {
public:
    /// False after logging the compiler's message.
    bool build(const char* name, const std::string& vertex, const std::string& fragment);
    void use() const { glUseProgram(id_.id()); }
    GLint at(const char* uniform) const { return glGetUniformLocation(id_.id(), uniform); }
    void forget() { id_.forget(); }
    void release() { id_.reset(); }
private:
    ProgramName id_;
};

/// Vertices, indices and the array object of one level of detail.
class Mesh {
public:
    void upload(const Lod& lod);
    void draw() const;
    void forget() { array_.forget(); vertices_.forget(); indices_.forget(); }
    GLsizei triangles() const { return count_ / 3; }
private:
    VertexArray array_;
    Buffer      vertices_, indices_;
    GLsizei     count_ = 0;
};

/// Float attributes that are written again for every image.
class Stream {
public:
    /// `parts`: components of each attribute in order. `divisor` 1 = one element per instance.
    void create(std::initializer_list<int> parts, GLuint divisor);
    void fill(const float* data, size_t floats);
    void bind() const { glBindVertexArray(array_.id()); }
    void forget() { array_.forget(); buffer_.forget(); }
private:
    VertexArray array_;
    Buffer      buffer_;
};

/**
 * Picture with four samples per pixel for windows that have none. Resolved into
 * a texture and copied, because a direct copy requires the window to have
 * exactly the same colour format.
 */
class SmoothTarget {
public:
    bool begin(int width, int height);        ///< False: draw into the window directly
    void end(GLuint window, const Program& copy, const VertexArray& empty);
    void forget();
    void release();
private:
    Framebuffer  samples_, resolved_;
    Renderbuffer color_, depth_;
    Texture      picture_;
    int          width_ = 0, height_ = 0;
    bool         refused_ = false;
};

} // namespace miles::view

#endif // MILES_VIEW_GL_HPP
