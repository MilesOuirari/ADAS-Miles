#include "gl.hpp"

#include "miles/log.hpp"

#include <cstddef>

namespace miles::view {
namespace {

GLuint compile(GLenum type, const char* name, const std::string& source) {
    const GLuint s = glCreateShader(type);
    const char* text = source.c_str();
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok) return s;
    char message[1024] = "";
    glGetShaderInfoLog(s, sizeof message, nullptr, message);
    logError("Shader %s (%s): %s", name, type == GL_VERTEX_SHADER ? "vertex" : "fragment", message);
    glDeleteShader(s);
    return 0;
}

const void* offset(size_t n) { return reinterpret_cast<const void*>(n); }

} // namespace

bool Program::build(const char* name, const std::string& vertex, const std::string& fragment) {
    const GLuint v = compile(GL_VERTEX_SHADER, name, vertex);
    const GLuint f = v ? compile(GL_FRAGMENT_SHADER, name, fragment) : 0;
    GLint ok = 0;
    if (v && f) {
        const GLuint p = glCreateProgram();
        id_.reset(p);
        glAttachShader(p, v);
        glAttachShader(p, f);
        glLinkProgram(p);
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char message[1024] = "";
            glGetProgramInfoLog(p, sizeof message, nullptr, message);
            logError("Program %s: %s", name, message);
        }
        glDetachShader(p, v);
        glDetachShader(p, f);
    }
    if (v) glDeleteShader(v);
    if (f) glDeleteShader(f);
    if (!ok) { id_.reset(); return false; }
    const GLuint block = glGetUniformBlockIndex(id_.id(), "Frame");
    if (block != GL_INVALID_INDEX) glUniformBlockBinding(id_.id(), block, 0);
    return true;
}

void Mesh::upload(const Lod& lod) {
    GLuint n = 0;
    glGenVertexArrays(1, &n);
    array_.reset(n);
    glGenBuffers(1, &n);
    vertices_.reset(n);
    glGenBuffers(1, &n);
    indices_.reset(n);
    count_ = static_cast<GLsizei>(lod.indices.size());
    glBindVertexArray(array_.id());
    glBindBuffer(GL_ARRAY_BUFFER, vertices_.id());
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lod.vertices.size() * sizeof(Vertex)), lod.vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices_.id());
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(lod.indices.size() * sizeof(uint16_t)), lod.indices.data(), GL_STATIC_DRAW);
    constexpr GLsizei stride = sizeof(Vertex);
    glVertexAttribPointer(0, 3, GL_SHORT, GL_FALSE, stride, offset(offsetof(Vertex, pos)));
    glVertexAttribIPointer(1, 2, GL_UNSIGNED_BYTE, stride, offset(offsetof(Vertex, bone)));
    glVertexAttribPointer(2, 4, GL_INT_2_10_10_10_REV, GL_TRUE, stride, offset(offsetof(Vertex, normal)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, offset(offsetof(Vertex, color)));
    for (GLuint a = 0; a < 4; ++a) glEnableVertexAttribArray(a);
    glBindVertexArray(0);
}

void Mesh::draw() const {
    glBindVertexArray(array_.id());
    glDrawElements(GL_TRIANGLES, count_, GL_UNSIGNED_SHORT, nullptr);
}

void Stream::create(std::initializer_list<int> parts, GLuint divisor) {
    GLuint n = 0;
    glGenVertexArrays(1, &n);
    array_.reset(n);
    glGenBuffers(1, &n);
    buffer_.reset(n);
    glBindVertexArray(array_.id());
    glBindBuffer(GL_ARRAY_BUFFER, buffer_.id());
    size_t stride = 0, at = 0;
    for (const int p : parts) stride += static_cast<size_t>(p) * sizeof(float);
    GLuint slot = 0;
    for (const int p : parts) {
        glEnableVertexAttribArray(slot);
        glVertexAttribPointer(slot, p, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(stride), offset(at));
        glVertexAttribDivisor(slot++, divisor);
        at += static_cast<size_t>(p) * sizeof(float);
    }
    glBindVertexArray(0);
}

void Stream::fill(const float* data, size_t floats) {
    glBindBuffer(GL_ARRAY_BUFFER, buffer_.id());
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(floats * sizeof(float)), data, GL_STREAM_DRAW);
}

// ─── Own picture with several samples per pixel ────────────────────────────

bool SmoothTarget::begin(int width, int height) {
    if (refused_) return false;
    if (width != width_ || height != height_ || !samples_) {
        width_ = width;
        height_ = height;
        GLuint n = 0;
        glGenRenderbuffers(1, &n);
        color_.reset(n);
        glBindRenderbuffer(GL_RENDERBUFFER, n);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, width, height);
        glGenRenderbuffers(1, &n);
        depth_.reset(n);
        glBindRenderbuffer(GL_RENDERBUFFER, n);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH_COMPONENT24, width, height);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glGenTextures(1, &n);
        picture_.reset(n);
        glBindTexture(GL_TEXTURE_2D, n);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glGenFramebuffers(1, &n);
        resolved_.reset(n);
        glBindFramebuffer(GL_FRAMEBUFFER, n);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, picture_.id(), 0);
        bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glGenFramebuffers(1, &n);
        samples_.reset(n);
        glBindFramebuffer(GL_FRAMEBUFFER, n);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_.id());
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_.id());
        ok = ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (!ok) {
            logError("No multisampled picture of %d x %d", width, height);
            release();
            refused_ = true;
            return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, samples_.id());
    return true;
}

void SmoothTarget::end(GLuint window, const Program& copy, const VertexArray& empty) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, samples_.id());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolved_.id());
    glBlitFramebuffer(0, 0, width_, height_, 0, 0, width_, height_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    // Tells tile based chips that the samples need not be written to memory.
    const GLenum unused[] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT};
    glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 2, unused);
    glBindFramebuffer(GL_FRAMEBUFFER, window);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, picture_.id());
    copy.use();
    glBindVertexArray(empty.id());
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void SmoothTarget::forget() {
    samples_.forget(); resolved_.forget(); color_.forget(); depth_.forget(); picture_.forget();
    width_ = height_ = 0;
    refused_ = false;
}
void SmoothTarget::release() {
    samples_.reset(); resolved_.reset(); color_.reset(); depth_.reset(); picture_.reset();
    width_ = height_ = 0;
}

} // namespace miles::view
