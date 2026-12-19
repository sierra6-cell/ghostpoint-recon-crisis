// The soft whitish halo of a big blast's pressure wave (BlastHalo.hpp): a disc facing
// the eye at the front of its sphere, as big as the sphere looks from there, blended
// over the world and tested against its depth, so a hill before it hides it.

#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>
#include <glad/gl.h>
#include <Poseidon/Graphics/Core/GLCullState.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>
#include <Poseidon/Graphics/Rendering/Effects/BlastHalo.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>

#include <algorithm>

namespace
{
const char* s_vsHaloGLSL = R"(#version 330 core
uniform mat4 projection;
uniform mat4 view;   // turns only: places are from the eye
uniform vec4 sphere; // its centre from the eye, its radius (m)
uniform float edge;  // how far the disc goes, of its radius
out vec2 at;         // 1 long at the sphere's edge
void main()
{
    at = (vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0) * edge;
    float distance = length(sphere.xyz);
    vec3 ahead = sphere.xyz / distance;
    vec3 side = cross(vec3(0.0, 1.0, 0.0), ahead);
    side = dot(side, side) > 0.0025 ? normalize(side) : vec3(1.0, 0.0, 0.0);
    vec3 up = cross(ahead, side);
    // (its outline is where the eye's lines touch it, brought to its near side)
    float near = distance - sphere.w;
    float across = near * sphere.w / sqrt(distance * distance - sphere.w * sphere.w);
    vec3 place = ahead * near + (side * at.x + up * at.y) * across;
    gl_Position = projection * (view * vec4(place, 1.0));
}
)";

const char* s_psHaloGLSL = R"(#version 330 core
in vec2 at;
uniform vec2 look; // the ring's alpha, its width
out vec4 fragColor;
void main()
{
    float d = length(at);
    float off = (d - 1.0) / look.y;
    // (a soft ring, a trace of it inside: the far and near sides of the shell)
    float shell = exp(-off * off) + 0.12 * (1.0 - smoothstep(0.5, 1.0, d));
    float alpha = look.x * min(shell, 1.0);
    if (alpha < 0.002)
        discard;
    fragColor = vec4(0.93, 0.95, 0.98, alpha);
}
)";

struct HaloGL
{
    void* context = nullptr;
    bool failed = false;
    GLuint program = 0, vao = 0;
    GLint projection = -1, view = -1, sphere = -1, edge = -1, look = -1;
} s_halo;

GLuint CompileHalo(GLenum type, const char* source)
{
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[1024] = "";
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        LOG_ERROR(Graphics, "GL33: blast halo shader: {}", log);
    }
    return shader;
}

bool HaloReady(void* context)
{
    if (s_halo.context != context)
    {
        s_halo = HaloGL{};
        s_halo.context = context;
    }
    if (s_halo.program || s_halo.failed)
    {
        return s_halo.program != 0;
    }
    const GLuint vs = CompileHalo(GL_VERTEX_SHADER, s_vsHaloGLSL), ps = CompileHalo(GL_FRAGMENT_SHADER, s_psHaloGLSL);
    const GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, ps);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(ps);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        LOG_ERROR(Graphics, "GL33: the blast halo's program does not link; none drawn");
        glDeleteProgram(program);
        s_halo.failed = true;
        return false;
    }
    s_halo.program = program;
    s_halo.projection = glGetUniformLocation(program, "projection");
    s_halo.view = glGetUniformLocation(program, "view");
    s_halo.sphere = glGetUniformLocation(program, "sphere");
    s_halo.edge = glGetUniformLocation(program, "edge");
    s_halo.look = glGetUniformLocation(program, "look");
    glGenVertexArrays(1, &s_halo.vao);
    return true;
}
} // namespace

void EngineGL33::DrawBlastHalos(const Poseidon::BlastHalo::Spot* spots, int n)
{
    if (!_glContext || n <= 0 || GetThermal() != 0)
    {
        return; // (air no warmer than the rest: nothing in a thermal sight)
    }
    FlushQueues();
    GLint program = 0, vao = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    if (!HaloReady(_glContext))
    {
        return;
    }
    const GLboolean coverage = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    Poseidon::render::depthstencil::ReadOnly(_hasStencilBuffer);
    Poseidon::render::cull::None();
    glUseProgram(s_halo.program);
    glUniformMatrix4fv(s_halo.projection, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.projection));
    glUniformMatrix4fv(s_halo.view, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.view));
    GL33Bind::Vao(s_halo.vao);
    for (int i = 0; i < n; i++)
    {
        const Poseidon::BlastHalo::Spot& s = spots[i];
        glUniform4f(s_halo.sphere, s.pos[0] - _frameState.cameraPos[0], s.pos[1] - _frameState.cameraPos[1],
                    s.pos[2] - _frameState.cameraPos[2], s.radius);
        glUniform1f(s_halo.edge, 1 + 2.5f * s.width);
        glUniform2f(s_halo.look, s.alpha, s.width);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    glDisable(GL_BLEND);
    if (coverage)
    {
        glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
    glUseProgram(static_cast<GLuint>(program));
    GL33Bind::Vao(static_cast<GLuint>(vao));
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}
