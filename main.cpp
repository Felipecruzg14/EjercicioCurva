// ============================================================
//  SISTEMA SOLAR/TRAYECTORIA BEZIER
//  FELIPE CRUZ
// ============================================================

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <iostream>
#include <vector>
#include <string>
#include <cmath>
#include <cstdlib>   // srand, rand
#include <algorithm> // std::min

const float PI = 3.14159265359f;
const int   SPHERE_SEGS = 64;

int winW = 1280, winH = 720;
float fov = 45.0f;

// ============================================================
//  CAMARA INTERACTIVA
// ============================================================
struct Camera {
    float yaw = 0.0f, pitch = 25.0f, distance = 65.0f;
    glm::vec3 target = glm::vec3(0.0f);
    bool  dragging = false;
    float lastX = 0, lastY = 0;
    const float SENSITIVITY = 0.25f;

    glm::mat4 view() const {
        float py = glm::radians(pitch), ya = glm::radians(yaw);
        glm::vec3 eye = target + distance * glm::vec3(cosf(py) * sinf(ya), sinf(py), cosf(py) * cosf(ya));
        return glm::lookAt(eye, target, { 0,1,0 });
    }
    glm::vec3 pos() const {
        float py = glm::radians(pitch), ya = glm::radians(yaw);
        return target + distance * glm::vec3(cosf(py) * sinf(ya), sinf(py), cosf(py) * cosf(ya));
    }
} cam;

void mouse_button_cb(GLFWwindow*, int b, int a, int) { if (b == GLFW_MOUSE_BUTTON_LEFT) cam.dragging = (a == GLFW_PRESS); }
void cursor_pos_cb(GLFWwindow*, double x, double y) {
    if (cam.dragging) { cam.yaw -= ((float)x - cam.lastX) * cam.SENSITIVITY; cam.pitch += ((float)y - cam.lastY) * cam.SENSITIVITY; cam.pitch = glm::clamp(cam.pitch, -89.f, 89.f); }
    cam.lastX = (float)x; cam.lastY = (float)y;
}
void scroll_cb(GLFWwindow*, double, double yo) { cam.distance -= (float)yo * cam.distance * 0.08f; cam.distance = glm::clamp(cam.distance, 1.f, 400.f); }
void framebuffer_size_cb(GLFWwindow*, int w, int h) { winW = w; winH = h; glViewport(0, 0, w, h); }

struct Mesh { GLuint VAO, VBO, EBO; GLsizei indexCount; Mesh() :VAO(0), VBO(0), EBO(0), indexCount(0) {} };
struct OrbitLine { GLuint VAO, VBO; int count; OrbitLine() :VAO(0), VBO(0), count(0) {} };

// ============================================================
//  CURVA DE BEZIER CUBICA
// ============================================================
const glm::vec3 P0(-35.f, 2.f, -20.f);
const glm::vec3 P1(-25.f, 6.f, 40.f);
const glm::vec3 P2(25.f, 6.f, -40.f);
const glm::vec3 P3(35.f, 2.f, 25.f);

glm::vec3 calcularBezier(float t) {
    float u = 1 - t;
    return u * u * u * P0 + 3 * u * u * t * P1 + 3 * u * t * t * P2 + t * t * t * P3;
}
glm::vec3 calcularTangenteBezier(float t) {
    float u = 1 - t;
    glm::vec3 v = 3 * u * u * (P1 - P0) + 6 * u * t * (P2 - P1) + 3 * t * t * (P3 - P2);
    float len = glm::length(v);
    if (len < 1e-6f) return glm::vec3(0, 0, 1);
    return v / len;
}

// ============================================================
//  SHADERS
// ============================================================

const char* VS_PLANET = R"glsl(
#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aTex;
layout(location=2) in vec3 aNorm;
out vec2 vTex; out vec3 vNorm; out vec3 vFragPos;
uniform mat4 uModel, uView, uProj;
uniform mat3 uNormalMat;
void main(){
    vec4 world = uModel * vec4(aPos, 1.0);
    vFragPos = world.xyz;
    vNorm    = normalize(uNormalMat * aNorm);
    vTex     = vec2(aTex.x, 1.0 - aTex.y);
    gl_Position = uProj * uView * world;
})glsl";

const char* FS_PLANET = R"glsl(
#version 330 core
in vec2 vTex; in vec3 vNorm; in vec3 vFragPos;
out vec4 FragColor;
uniform sampler2D uTex;
uniform vec3 uLightPos, uViewPos;
uniform float uAmbient;
void main(){
    vec3 col  = texture(uTex, vTex).rgb;
    vec3 norm = normalize(vNorm);
    vec3 lDir = normalize(uLightPos - vFragPos);
    float diff = max(dot(norm, lDir), 0.0);
    vec3 hDir  = normalize(lDir + normalize(uViewPos - vFragPos));
    float spec = pow(max(dot(norm, hDir), 0.0), 64.0) * 0.3;
    vec3 res   = (uAmbient + (1.0 - uAmbient) * (diff + spec)) * col;
    FragColor  = vec4(res, 1.0);
})glsl";

const char* VS_ORBIT = R"glsl(
#version 330 core
layout(location=0) in vec3 aPos;
uniform mat4 uVP;
void main(){ gl_Position = uVP * vec4(aPos, 1.0); })glsl";

const char* FS_ORBIT = R"glsl(
#version 330 core
out vec4 FragColor;
uniform vec4 uColor;
void main(){ FragColor = uColor; })glsl";

// ---- Shader: Estrellas (puntos GL con parpadeo) ----
const char* VS_STARS = R"glsl(
#version 330 core
layout(location=0) in vec3  aPos;
layout(location=1) in float aBrightness;
out float vBrightness;
uniform mat4  uVP;
uniform float uTime;
void main(){
    vBrightness = aBrightness;
    gl_Position = uVP * vec4(aPos, 1.0);
    // Parpadeo suave: cada estrella tiene ritmo propio basado en su posición
    float twinkle = 0.80 + 0.20 * sin(uTime * 1.8 + aPos.x * 13.7 + aPos.y * 7.3 + aPos.z * 5.1);
    gl_PointSize  = aBrightness * 3.5 * twinkle;
}
)glsl";

const char* FS_STARS = R"glsl(
#version 330 core
in  float vBrightness;
out vec4  FragColor;
void main(){
    // Forma circular suave para cada punto
    vec2  coord = gl_PointCoord - vec2(0.5);
    float dist  = length(coord);
    if (dist > 0.5) discard;

    float alpha = smoothstep(0.5, 0.0, dist) * vBrightness;

    // Tinte sutil: mayoría blancas/azuladas, algunas cálidas
    float tint  = fract(sin(vBrightness * 127.1 + 43.7) * 43758.5);
    vec3  color = mix(vec3(0.82, 0.90, 1.00),   // azul frío
                      vec3(1.00, 0.95, 0.80),    // blanco cálido
                      tint);
    FragColor = vec4(color, alpha);
}
)glsl";

// ============================================================
//  CONSTRUCCIOON DE GEOMETRIAS
// ============================================================
Mesh buildSphere(int segs) {
    std::vector<float> verts; std::vector<unsigned int> idx;
    for (int y = 0; y <= segs; ++y) {
        float yS = (float)y / segs;
        for (int x = 0; x <= segs; ++x) {
            float xS = (float)x / segs;
            float px = cosf(xS * 2 * PI) * sinf(yS * PI), py = cosf(yS * PI), pz = sinf(xS * 2 * PI) * sinf(yS * PI);
            verts.insert(verts.end(), { px,py,pz,xS,yS,px,py,pz });
        }
    }
    for (int y = 0; y < segs; ++y) for (int x = 0; x < segs; ++x) {
        int r = segs + 1;
        idx.push_back((y + 1) * r + x); idx.push_back(y * r + x); idx.push_back(y * r + x + 1);
        idx.push_back((y + 1) * r + x); idx.push_back(y * r + x + 1); idx.push_back((y + 1) * r + x + 1);
    }
    Mesh m; glGenVertexArrays(1, &m.VAO); glGenBuffers(1, &m.VBO); glGenBuffers(1, &m.EBO);
    glBindVertexArray(m.VAO); glBindBuffer(GL_ARRAY_BUFFER, m.VBO);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.EBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);               glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(3 * sizeof(float))); glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(5 * sizeof(float))); glEnableVertexAttribArray(2);
    m.indexCount = (GLsizei)idx.size(); return m;
}

static void pushTri(std::vector<float>& V, std::vector<unsigned int>& I,
    glm::vec3 a, glm::vec3 b, glm::vec3 c,
    glm::vec2 ua, glm::vec2 ub, glm::vec2 uc)
{
    glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
    unsigned int base = (unsigned int)(V.size() / 8);
    auto push = [&](glm::vec3 p, glm::vec2 uv) { V.insert(V.end(), { p.x,p.y,p.z,uv.x,uv.y,n.x,n.y,n.z }); };
    push(a, ua); push(b, ub); push(c, uc);
    I.push_back(base); I.push_back(base + 1); I.push_back(base + 2);
}

static void pushQuad(std::vector<float>& V, std::vector<unsigned int>& I,
    glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d)
{
    glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
    unsigned int base = (unsigned int)(V.size() / 8);
    auto uv = [](glm::vec3 p) { return glm::vec2(p.x * 0.5f + 0.5f, p.y * 0.5f + 0.5f); };
    auto push = [&](glm::vec3 p) { V.insert(V.end(), { p.x,p.y,p.z,uv(p).x,uv(p).y,n.x,n.y,n.z }); };
    push(a); push(b); push(c); push(d);
    I.push_back(base); I.push_back(base + 1); I.push_back(base + 2);
    I.push_back(base); I.push_back(base + 2); I.push_back(base + 3);
}

Mesh buildSpaceship() {
    std::vector<float> V;
    std::vector<unsigned int> I;
    const int SEGS = 20;

    auto fuseRadius = [](float z) -> float {
        float norm = (z + 1.0f) / 2.0f;
        float base = sinf(norm * PI);
        float taper = 0.55f + 0.45f * norm;
        return base * taper * 0.38f;
        };
    const int ZS = 24;
    std::vector<std::vector<glm::vec3>> ring(ZS + 1, std::vector<glm::vec3>(SEGS + 1));
    for (int zi = 0; zi <= ZS; ++zi) {
        float z = -1.0f + 2.0f * (float)zi / ZS;
        float r = fuseRadius(z);
        for (int si = 0; si <= SEGS; ++si) {
            float a = (float)si / SEGS * 2 * PI;
            ring[zi][si] = glm::vec3(r * cosf(a) * 1.0f, r * sinf(a) * 0.6f, z);
        }
    }
    for (int zi = 0; zi < ZS; ++zi)
        for (int si = 0; si < SEGS; ++si) {
            glm::vec3 a = ring[zi][si], b = ring[zi + 1][si], c = ring[zi + 1][si + 1], d = ring[zi][si + 1];
            glm::vec2 ua((float)si / SEGS, (float)zi / ZS), ub((float)si / SEGS, (float)(zi + 1) / ZS);
            glm::vec2 uc((float)(si + 1) / SEGS, (float)(zi + 1) / ZS), ud((float)(si + 1) / SEGS, (float)zi / ZS);
            glm::vec3 n1 = glm::normalize(glm::cross(b - a, c - a));
            glm::vec3 n2 = glm::normalize(glm::cross(c - a, d - a));
            unsigned int base = (unsigned int)(V.size() / 8);
            auto push = [&](glm::vec3 p, glm::vec2 uv, glm::vec3 n) { V.insert(V.end(), { p.x,p.y,p.z,uv.x,uv.y,n.x,n.y,n.z }); };
            push(a, ua, n1); push(b, ub, n1); push(c, uc, n1);
            I.push_back(base); I.push_back(base + 1); I.push_back(base + 2);
            push(a, ua, n2); push(c, uc, n2); push(d, ud, n2);
            base = (unsigned int)(V.size() / 8) - 3;
            I.push_back(base); I.push_back(base + 1); I.push_back(base + 2);
        }

    const int CS = 12;
    for (int yi = 0; yi < CS; ++yi) {
        float phi0 = (float)yi / CS * PI * 0.5f, phi1 = (float)(yi + 1) / CS * PI * 0.5f;
        for (int xi = 0; xi < SEGS; ++xi) {
            float a0 = (float)xi / SEGS * 2 * PI, a1 = (float)(xi + 1) / SEGS * 2 * PI;
            auto dome = [](float phi, float az)->glm::vec3 {
                return glm::vec3(0.18f * cosf(az) * cosf(phi), 0.15f + 0.14f * sinf(phi), 0.55f + 0.22f * cosf(phi)); };
            glm::vec3 p00 = dome(phi0, a0), p01 = dome(phi0, a1), p10 = dome(phi1, a0), p11 = dome(phi1, a1);
            glm::vec3 n = glm::normalize(glm::cross(p01 - p00, p10 - p00));
            unsigned int base = (unsigned int)(V.size() / 8);
            auto push = [&](glm::vec3 p, float u, float v) { V.insert(V.end(), { p.x,p.y,p.z,u,v,n.x,n.y,n.z }); };
            push(p00, (float)xi / SEGS, phi0 / (PI * 0.5f));
            push(p01, (float)(xi + 1) / SEGS, phi0 / (PI * 0.5f));
            push(p11, (float)(xi + 1) / SEGS, phi1 / (PI * 0.5f));
            push(p10, (float)xi / SEGS, phi1 / (PI * 0.5f));
            I.push_back(base); I.push_back(base + 1); I.push_back(base + 2);
            I.push_back(base); I.push_back(base + 2); I.push_back(base + 3);
        }
    }

    const float DIHEDRAL = 0.08f;
    auto buildWing = [&](float side) {
        glm::vec3 rootFront(side * 0.38f, 0.0f, 0.70f);
        glm::vec3 rootBack(side * 0.38f, -0.05f, -0.90f);
        glm::vec3 tip(side * 1.40f, DIHEDRAL, -0.40f);
        glm::vec3 tipFront(side * 1.10f, DIHEDRAL, 0.30f);
        auto pushW = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c) {
            glm::vec3 n2 = glm::normalize(glm::cross(b - a, c - a));
            unsigned int base = (unsigned int)(V.size() / 8);
            auto uv = [&](glm::vec3 p) {return glm::vec2(p.x * side * 0.35f + 0.5f, p.z * 0.25f + 0.5f); };
            auto push = [&](glm::vec3 p) {V.insert(V.end(), { p.x,p.y,p.z,uv(p).x,uv(p).y,n2.x,n2.y,n2.z }); };
            push(a); push(b); push(c);
            I.push_back(base); I.push_back(base + 1); I.push_back(base + 2);
            };
        auto pushWB = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c) {
            glm::vec3 n2 = glm::normalize(glm::cross(c - a, b - a));
            unsigned int base = (unsigned int)(V.size() / 8);
            auto uv = [&](glm::vec3 p) {return glm::vec2(p.x * side * 0.35f + 0.5f, p.z * 0.25f + 0.5f); };
            auto push = [&](glm::vec3 p) {V.insert(V.end(), { p.x,p.y,p.z,uv(p).x,uv(p).y,n2.x,n2.y,n2.z }); };
            push(a); push(b); push(c);
            I.push_back(base); I.push_back(base + 1); I.push_back(base + 2);
            };
        pushW(rootFront, tipFront, tip);
        pushW(rootFront, tip, rootBack);
        pushWB(rootFront, tipFront, tip);
        pushWB(rootFront, tip, rootBack);
        pushQuad(V, I, rootFront, tipFront, tipFront + glm::vec3(0, -0.04f, 0), rootFront + glm::vec3(0, -0.04f, 0));
        pushQuad(V, I, tipFront, tip, tip + glm::vec3(0, -0.04f, 0), tipFront + glm::vec3(0, -0.04f, 0));
        };
    buildWing(1.0f);
    buildWing(-1.0f);

    {
        glm::vec3 b1(0.0f, 0.15f, -0.2f), b2(0.0f, 0.15f, -0.85f);
        glm::vec3 t1(0.0f, 0.45f, -0.1f), t2(0.0f, 0.42f, -0.70f);
        pushTri(V, I, b1, t1, t2, { 0,0 }, { 0.5f,1 }, { 1,1 });
        pushTri(V, I, b1, t2, b2, { 0,0 }, { 1,1 }, { 1,0 });
        pushTri(V, I, b1, t2, t1, { 0,0 }, { 1,1 }, { 0.5f,1 });
        pushTri(V, I, b1, b2, t2, { 0,0 }, { 1,0 }, { 1,1 });
    }

    auto buildNacelle = [&](float xOff) {
        const int NS = 10;
        for (int i = 0; i < NS; ++i) {
            float a0 = (float)i / NS * 2 * PI, a1 = (float)(i + 1) / NS * 2 * PI;
            float r = 0.07f;
            glm::vec3 f0(xOff + r * cosf(a0), r * sinf(a0) - 0.08f, -0.60f);
            glm::vec3 f1(xOff + r * cosf(a1), r * sinf(a1) - 0.08f, -0.60f);
            glm::vec3 b0(xOff + r * cosf(a0) * 0.8f, r * sinf(a0) * 0.8f - 0.08f, -1.05f);
            glm::vec3 b1(xOff + r * cosf(a1) * 0.8f, r * sinf(a1) * 0.8f - 0.08f, -1.05f);
            pushQuad(V, I, f0, f1, b1, b0);
        }
        };
    buildNacelle(0.55f);
    buildNacelle(-0.55f);

    Mesh m;
    glGenVertexArrays(1, &m.VAO); glGenBuffers(1, &m.VBO); glGenBuffers(1, &m.EBO);
    glBindVertexArray(m.VAO);
    glBindBuffer(GL_ARRAY_BUFFER, m.VBO);
    glBufferData(GL_ARRAY_BUFFER, V.size() * sizeof(float), V.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.EBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, I.size() * sizeof(unsigned int), I.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);                   glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(3 * sizeof(float)));    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(5 * sizeof(float)));    glEnableVertexAttribArray(2);
    m.indexCount = (GLsizei)I.size();
    return m;
}

OrbitLine buildOrbitLine(float r, int segs = 256) {
    std::vector<float> pts;
    for (int i = 0; i <= segs; ++i) { float a = (float)i / segs * 2 * PI; pts.push_back(r * cosf(a)); pts.push_back(0.f); pts.push_back(r * sinf(a)); }
    OrbitLine ol; ol.count = segs + 1;
    glGenVertexArrays(1, &ol.VAO); glGenBuffers(1, &ol.VBO);
    glBindVertexArray(ol.VAO); glBindBuffer(GL_ARRAY_BUFFER, ol.VBO);
    glBufferData(GL_ARRAY_BUFFER, pts.size() * sizeof(float), pts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0); glEnableVertexAttribArray(0);
    return ol;
}

OrbitLine buildBezierLine(int res = 200) {
    std::vector<float> pts;
    for (int i = 0; i <= res; ++i) { float t = (float)i / res; glm::vec3 p = calcularBezier(t); pts.push_back(p.x); pts.push_back(p.y); pts.push_back(p.z); }
    OrbitLine ol; ol.count = res + 1;
    glGenVertexArrays(1, &ol.VAO); glGenBuffers(1, &ol.VBO);
    glBindVertexArray(ol.VAO); glBindBuffer(GL_ARRAY_BUFFER, ol.VBO);
    glBufferData(GL_ARRAY_BUFFER, pts.size() * sizeof(float), pts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0); glEnableVertexAttribArray(0);
    return ol;
}

// ============================================================
//  CAMPO DE ESTRELLAS
// ============================================================
struct StarField { GLuint VAO, VBO; int count; };

StarField buildStarField(int numStars = 4000, float radius = 500.f) {
    std::vector<float> data;
    data.reserve(numStars * 4);

    srand(42);
    auto randf = [] { return (float)rand() / (float)RAND_MAX; };

    for (int i = 0; i < numStars; ++i) {
        float x, y, z, len;
        do {
            x = randf() * 2.f - 1.f;
            y = randf() * 2.f - 1.f;
            z = randf() * 2.f - 1.f;
            len = sqrtf(x * x + y * y + z * z);
        } while (len < 0.001f || len > 1.f);
        x /= len; y /= len; z /= len;

        // ESTRELLAS BIRLLANTES + PARPADEO
        float brightness = powf(randf(), 2.0f) * 0.85f + 0.15f;

        data.push_back(x * radius);
        data.push_back(y * radius);
        data.push_back(z * radius);
        data.push_back(brightness);
    }

    StarField sf; sf.count = numStars;
    glGenVertexArrays(1, &sf.VAO); glGenBuffers(1, &sf.VBO);
    glBindVertexArray(sf.VAO);
    glBindBuffer(GL_ARRAY_BUFFER, sf.VBO);
    glBufferData(GL_ARRAY_BUFFER, data.size() * sizeof(float), data.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    return sf;
}

GLuint loadTexture(const char* path) {
    GLuint id; glGenTextures(1, &id); int w, h, ch;
    stbi_set_flip_vertically_on_load(true);
    unsigned char* data = stbi_load(path, &w, &h, &ch, 0);
    if (data) {
        GLenum fmt = (ch == 4) ? GL_RGBA : GL_RGB;
        glBindTexture(GL_TEXTURE_2D, id);
        glTexImage2D(GL_TEXTURE_2D, 0, fmt, w, h, 0, fmt, GL_UNSIGNED_BYTE, data);
        glGenerateMipmap(GL_TEXTURE_2D);
        stbi_image_free(data);
    }
    else {
        std::cerr << "ERROR textura: " << path << std::endl;
        unsigned char px[4] = { 255,0,255,255 };
        glBindTexture(GL_TEXTURE_2D, id);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    return id;
}

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0; glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        glGetShaderInfoLog(s, len, nullptr, &log[0]);
        std::cerr << "Shader compile error (type=" << type << "):\n" << log << std::endl;
    }
    return s;
}
GLuint buildProgram(const char* vs, const char* fs) {
    GLuint p = glCreateProgram();
    GLuint sv = compileShader(GL_VERTEX_SHADER, vs);
    GLuint sf = compileShader(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, sv); glAttachShader(p, sf);
    glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0; glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        glGetProgramInfoLog(p, len, nullptr, &log[0]);
        std::cerr << "Program link error:\n" << log << std::endl;
    }
    glDetachShader(p, sv); glDetachShader(p, sf);
    glDeleteShader(sv); glDeleteShader(sf);
    return p;
}

// ============================================================
//  DEFINICIÓN DE PLANETAS
// ============================================================
struct PlanetDef { std::string name, texFile; float radius, orbitRadius, orbitSpeed, selfRotSpeed, axialTilt; };
const std::vector<PlanetDef> PLANETS = {
    {"Tierra","tierra.jpg",1.00f,16.0f,1.000f,0.500f,23.4f},
    {"Marte", "marte.jpg", 0.58f,24.0f,0.750f,0.450f,25.2f}
};

// ============================================================
//  MAIN
// ============================================================
int main() {
    if (!glfwInit()) return -1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);

    GLFWwindow* win = glfwCreateWindow(winW, winH, "Sistema Solar y Bezier - UMNG", nullptr, nullptr);
    if (!win) { glfwTerminate(); return -1; }
    glfwMakeContextCurrent(win);

    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) { std::cerr << "Fallo GLEW\n"; return -1; }
    while (glGetError() != GL_NO_ERROR) {}

    glfwSetMouseButtonCallback(win, mouse_button_cb);
    glfwSetCursorPosCallback(win, cursor_pos_cb);
    glfwSetScrollCallback(win, scroll_cb);
    glfwSetFramebufferSizeCallback(win, framebuffer_size_cb);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_PROGRAM_POINT_SIZE); // necesario para gl_PointSize en VS_STARS

    // ---- Shaders ----
    GLuint progPlanet = buildProgram(VS_PLANET, FS_PLANET);
    GLuint progOrbit = buildProgram(VS_ORBIT, FS_ORBIT);
    GLuint progStars = buildProgram(VS_STARS, FS_STARS);

    // Verificar que los programas hayan linkado correctamente
    auto checkProgram = [](GLuint p, const char* name)->bool{
        if (p == 0) { std::cerr << "Program " << name << " is 0\n"; return false; }
        GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            GLint len = 0; glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
            std::string log(len > 0 ? len : 1, '\0');
            glGetProgramInfoLog(p, len, nullptr, &log[0]);
            std::cerr << "Program link error (" << name << "):\n" << log << std::endl;
            return false;
        }
        return true;
    };
    if (!checkProgram(progPlanet, "progPlanet") || !checkProgram(progOrbit, "progOrbit") || !checkProgram(progStars, "progStars")) {
        std::cerr << "Error: uno o varios programas no linkaron correctamente. Saliendo con código 3.\n";
        glfwTerminate();
        return 3;
    }

    // Uniforms estrellas
    GLint sVP = glGetUniformLocation(progStars, "uVP");
    GLint sTime = glGetUniformLocation(progStars, "uTime");

    // ---- Geometria ----
    Mesh sphere = buildSphere(SPHERE_SEGS);
    Mesh shipMesh = buildSpaceship();
    StarField stars = buildStarField(4000, 500.f);

    std::vector<OrbitLine> orbits;
    for (auto& p : PLANETS) orbits.push_back(buildOrbitLine(p.orbitRadius));
    OrbitLine bezierLine = buildBezierLine(200);

    // ---- Texturas ----
    GLuint texSun = loadTexture("sol.jpg");
    if (texSun == 0) std::cerr << "ERROR: no se pudo cargar textura del sol\n";
    GLuint texMoon = loadTexture("luna.jpg");
    if (texMoon == 0) std::cerr << "ERROR: no se pudo cargar textura de la luna\n";
    GLuint texShip = loadTexture("8918.jpg");
    if (texShip == 0) std::cerr << "ERROR: no se pudo cargar textura de la nave\n";
    std::vector<GLuint> texPlanets;
    for (auto& p : PLANETS) {
        GLuint t = loadTexture(p.texFile.c_str());
        if (t == 0) std::cerr << "ERROR: no se pudo cargar textura de planeta: " << p.texFile << "\n";
        texPlanets.push_back(t);
    }

    // ---- Estado de animación ----
    std::vector<float> orbitAngle(PLANETS.size(), 0.f), selfRot(PLANETS.size(), 0.f);
    float moonAngle = 0.f, tNave = 0.f;
    const float velocidadNave = 0.07f;
    double prevTime = glfwGetTime();

    // ============================================================
    //  CICLO DE RENDERIZADO
    // ============================================================
    while (!glfwWindowShouldClose(win)) {
        double now = glfwGetTime();
        float dt = std::min((float)(now - prevTime), 0.05f); // cap dt
        prevTime = now;

        for (int i = 0; i < (int)PLANETS.size(); ++i) {
            orbitAngle[i] += PLANETS[i].orbitSpeed * dt * 0.4f;
            selfRot[i] += PLANETS[i].selfRotSpeed * dt;
        }
        moonAngle += 1.8f * dt * 0.4f;
        tNave += velocidadNave * dt;
        if (tNave > 1.f) tNave = 0.f;

        glClearColor(0.0f, 0.0f, 0.01f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glm::mat4 view = cam.view();
        glm::mat4 proj = glm::perspective(glm::radians(fov), (float)winW / winH, 0.1f, 1000.f);
        glm::mat4 VP = proj * view;

        // ============================================================
        //  1. FONDO DE ESTRELLAS
        //     Sin escritura en depth buffer y sin traslación de cámara,
        //     para que parezcan infinitamente lejanas.
        // ============================================================
        glDepthMask(GL_FALSE);
        glUseProgram(progStars);

        // Solo rotación, sin traslación: las estrellas no se "acercan" nunca
        glm::mat4 viewNoTranslation = glm::mat4(glm::mat3(view));
        glm::mat4 VP_stars = proj * viewNoTranslation;

        glUniformMatrix4fv(sVP, 1, GL_FALSE, glm::value_ptr(VP_stars));
        glUniform1f(sTime, (float)now);

        glBindVertexArray(stars.VAO);
        glDrawArrays(GL_POINTS, 0, stars.count);

        glDepthMask(GL_TRUE);
        // ============================================================

        // ---- 2. ORBITAS Y CURVA BEZIER----
        glUseProgram(progOrbit);
        glUniformMatrix4fv(glGetUniformLocation(progOrbit, "uVP"), 1, GL_FALSE, glm::value_ptr(VP));

        glUniform4f(glGetUniformLocation(progOrbit, "uColor"), 1, 1, 1, 0.08f);
        for (auto& ol : orbits) { glBindVertexArray(ol.VAO); glDrawArrays(GL_LINE_STRIP, 0, ol.count); }

        glUniform4f(glGetUniformLocation(progOrbit, "uColor"), 0, 1, 0.3f, 1);
        glBindVertexArray(bezierLine.VAO);
        glDrawArrays(GL_LINE_STRIP, 0, bezierLine.count);

        // ---- 3. PLANETAS, SOL, LUNA, NAVE
        glUseProgram(progPlanet);
        glUniformMatrix4fv(glGetUniformLocation(progPlanet, "uView"), 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(glGetUniformLocation(progPlanet, "uProj"), 1, GL_FALSE, glm::value_ptr(proj));
        glUniform3fv(glGetUniformLocation(progPlanet, "uLightPos"), 1, glm::value_ptr(glm::vec3(0)));
        glUniform3fv(glGetUniformLocation(progPlanet, "uViewPos"), 1, glm::value_ptr(cam.pos()));

        // Sol
        glm::mat4 mSun = glm::scale(glm::rotate(glm::mat4(1), float(now) * 0.12f, { 0,1,0 }), glm::vec3(4.2f));
        glUniformMatrix4fv(glGetUniformLocation(progPlanet, "uModel"), 1, GL_FALSE, glm::value_ptr(mSun));
        glUniformMatrix3fv(glGetUniformLocation(progPlanet, "uNormalMat"), 1, GL_FALSE, glm::value_ptr(glm::mat3(1)));
        glUniform1f(glGetUniformLocation(progPlanet, "uAmbient"), 1.0f);
        glBindTexture(GL_TEXTURE_2D, texSun);
        glBindVertexArray(sphere.VAO);
        glDrawElements(GL_TRIANGLES, sphere.indexCount, GL_UNSIGNED_INT, 0);

        // Planetas
        glUniform1f(glGetUniformLocation(progPlanet, "uAmbient"), 0.05f);
        glm::vec3 planetPos[2];
        for (int i = 0; i < 2; ++i) {
            planetPos[i] = { PLANETS[i].orbitRadius * cosf(orbitAngle[i]), 0, PLANETS[i].orbitRadius * sinf(orbitAngle[i]) };
            glm::mat4 mP = glm::scale(
                glm::rotate(
                    glm::rotate(
                        glm::translate(glm::mat4(1), planetPos[i]),
                        glm::radians(PLANETS[i].axialTilt), { 0,0,1 }),
                    selfRot[i], { 0,1,0 }),
                glm::vec3(PLANETS[i].radius));
            glUniformMatrix4fv(glGetUniformLocation(progPlanet, "uModel"), 1, GL_FALSE, glm::value_ptr(mP));
            glUniformMatrix3fv(glGetUniformLocation(progPlanet, "uNormalMat"), 1, GL_FALSE,
                glm::value_ptr(glm::transpose(glm::inverse(glm::mat3(mP)))));
            glBindTexture(GL_TEXTURE_2D, texPlanets[i]);
            glDrawElements(GL_TRIANGLES, sphere.indexCount, GL_UNSIGNED_INT, 0);
        }

        // Luna
        glm::vec3 moonP = planetPos[0] + glm::vec3(2.2f * cosf(moonAngle), 0, 2.2f * sinf(moonAngle));
        glm::mat4 mM = glm::scale(glm::translate(glm::mat4(1), moonP), glm::vec3(0.24f));
        glUniformMatrix4fv(glGetUniformLocation(progPlanet, "uModel"), 1, GL_FALSE, glm::value_ptr(mM));
        glUniformMatrix3fv(glGetUniformLocation(progPlanet, "uNormalMat"), 1, GL_FALSE, glm::value_ptr(glm::mat3(1)));
        glBindTexture(GL_TEXTURE_2D, texMoon);
        glDrawElements(GL_TRIANGLES, sphere.indexCount, GL_UNSIGNED_INT, 0);

        // NANE SOBRE LA CURVA DE BEZIER
        glm::vec3 posNave = calcularBezier(tNave);
        glm::vec3 dirNave = calcularTangenteBezier(tNave);

        glm::vec3 forward = dirNave;
        glm::vec3 worldUp = glm::vec3(0, 1, 0);
        if (fabsf(glm::dot(forward, worldUp)) > 0.99f) worldUp = { 1,0,0 };
        glm::vec3 right = glm::normalize(glm::cross(worldUp, forward));
        glm::vec3 up = glm::cross(forward, right);

        glm::mat4 rotShip(1);
        rotShip[0] = glm::vec4(right, 0);
        rotShip[1] = glm::vec4(up, 0);
        rotShip[2] = glm::vec4(forward, 0);

        glm::mat4 mShip = glm::translate(glm::mat4(1), posNave)
            * rotShip
            * glm::scale(glm::mat4(1), glm::vec3(1.6f));

        glUniformMatrix4fv(glGetUniformLocation(progPlanet, "uModel"), 1, GL_FALSE, glm::value_ptr(mShip));
        glUniformMatrix3fv(glGetUniformLocation(progPlanet, "uNormalMat"), 1, GL_FALSE,
            glm::value_ptr(glm::transpose(glm::inverse(glm::mat3(mShip)))));
        glUniform1f(glGetUniformLocation(progPlanet, "uAmbient"), 0.15f);
        glBindTexture(GL_TEXTURE_2D, texShip);
        glBindVertexArray(shipMesh.VAO);
        glDrawElements(GL_TRIANGLES, shipMesh.indexCount, GL_UNSIGNED_INT, 0);

        glfwSwapBuffers(win);
        glfwPollEvents();
    }

    // ---- LIMPIEZA ---
    glDeleteVertexArrays(1, &sphere.VAO);   glDeleteBuffers(1, &sphere.VBO);   glDeleteBuffers(1, &sphere.EBO);
    glDeleteVertexArrays(1, &shipMesh.VAO); glDeleteBuffers(1, &shipMesh.VBO); glDeleteBuffers(1, &shipMesh.EBO);
    glDeleteVertexArrays(1, &stars.VAO);    glDeleteBuffers(1, &stars.VBO);
    for (auto& ol : orbits) { glDeleteVertexArrays(1, &ol.VAO); glDeleteBuffers(1, &ol.VBO); }
    glDeleteVertexArrays(1, &bezierLine.VAO); glDeleteBuffers(1, &bezierLine.VBO);
    glDeleteTextures(1, &texSun);
    glDeleteTextures(1, &texMoon);
    glDeleteTextures(1, &texShip);
    for (auto t : texPlanets) glDeleteTextures(1, &t);
    glDeleteProgram(progPlanet); glDeleteProgram(progOrbit); glDeleteProgram(progStars);

    glfwTerminate();
    return 0;
}